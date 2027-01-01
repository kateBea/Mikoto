//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.


#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>

#include <Application/SequenceKeys.hh>
#include <Core/String.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Systems/MorphSystem.hh>
#include <Scene/World.hh>
#include <Scripting/Api/ScriptContext.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::sequencer;

    static constexpr f32 kTurn{ 360.0f };
    static constexpr f32 kHalfTurn{ 180.0f };

    auto TransformParts::IsAny() const -> bool {
        return mPosition || mRotation || mScale;
    }

    auto BindActor( SequenceDocument &document, const scene::Actor &actor ) -> SequenceID {
        const auto &tag{ actor.GetComponent<scene::TagComponent>() };
        const auto id{ static_cast<u64>( tag.GetGuid() ) };

        for ( const auto &binding: document.mBindings ) {
            if ( !binding.IsSpawned() && binding.mActor == id ) {
                return binding.mID;
            }
        }

        // Scripts find a binding by its name, so no two have the same.
        auto name{ tag.GetTag() };

        for ( u32 number{ 2 }; document.FindBinding( name ); ++number ) {
            name = tag.GetTag() + ' ' + string::Format( "{}", number );
        }

        auto &binding{ document.AddBinding( name ) };
        binding.mActor = id;
        return binding.mID;
    }

    auto EnsureSection( SequenceDocument &document, SequenceTrack &track, const Tick time ) -> SequenceSection & {
        SequenceSection *nearest{};
        Tick distance{};

        for ( auto &section: track.mSections ) {
            const auto away{ time < section.mRange.mStart ? section.mRange.mStart - time : eastl::max<Tick>( time - section.mRange.mEnd, 0 ) };

            if ( !nearest || away < distance ) {
                nearest = &section;
                distance = away;
            }
        }

        if ( !nearest ) {
            return document.AddSection( track, { eastl::min( document.mRange.mStart, time ), eastl::max( document.mRange.mEnd, time ) } );
        }

        nearest->mRange.mStart = eastl::min( nearest->mRange.mStart, time );
        nearest->mRange.mEnd = eastl::max( nearest->mRange.mEnd, time );
        return *nearest;
    }

    auto UnrollAngles( const float3 &degrees, const float3 &reference ) -> float3 {
        const auto unroll{ [&reference]( float3 angles ) {
            for ( glm::length_t axis{}; axis < 3; ++axis ) {
                angles[axis] += glm::round( ( reference[axis] - angles[axis] ) / kTurn ) * kTurn;
            }

            return angles;
        } };

        // The same rotation has two sets of angles: turned about, pitched over the top, and rolled back.
        const auto first{ unroll( degrees ) };
        const auto second{ unroll( { kHalfTurn - degrees.x, degrees.y + kHalfTurn, degrees.z + kHalfTurn } ) };

        return glm::distance( first, reference ) <= glm::distance( second, reference ) ? first : second;
    }

    auto KeyTransform( SequenceDocument &document, const SequenceID binding, const scene::Actor &actor, const Tick time, const TransformParts &parts ) -> void {
        auto *track{ document.FindTrack( SequenceTrackType::eTransform, binding ) };

        if ( !track ) {
            track = &document.AddTrack( SequenceTrackType::eTransform, binding );
        }

        auto &section{ EnsureSection( document, *track, time ) };
        const auto &transform{ actor.GetComponent<scene::TransformComponent>() };

        const auto key{ [&]( const usize first, const auto &value ) {
            for ( glm::length_t axis{}; axis < 3; ++axis ) {
                section.mCurves[first + static_cast<usize>( axis )].SetValue( time, static_cast<f64>( value[axis] ) );
            }
        } };

        if ( parts.mPosition ) {
            key( kPositionChannel, transform.GetTranslation() );
        }

        if ( parts.mRotation ) {
            const auto degrees{ transform.GetRotation() };
            float3 reference{};

            for ( glm::length_t axis{}; axis < 3; ++axis ) {
                reference[axis] = static_cast<f32>( section.Evaluate( kRotationChannel + static_cast<usize>( axis ), static_cast<f64>( time ), degrees[axis] ) );
            }

            key( kRotationChannel, UnrollAngles( degrees, reference ) );
        }

        if ( parts.mScale ) {
            key( kScaleChannel, transform.GetScale() );
        }
    }

    auto KeyProperty( SequenceDocument &document, const SequenceID binding, scene::World &world, scene::Actor &actor, const scripting::api::AnimatableProperty &property, const Tick time ) -> bool {
        const scripting::ScriptContext::Scope scope{ world };
        float4 value{};

        if ( !scripting::api::TryRead( property, actor, value ) ) {
            return false;
        }

        auto *track{ document.FindTrack( SequenceTrackType::eProperty, binding, property.mName ) };

        if ( !track ) {
            track = &document.AddTrack( SequenceTrackType::eProperty, binding, property.mName );
        }

        auto &section{ EnsureSection( document, *track, time ) };

        for ( u32 channel{}; channel < property.mChannels && channel < section.mCurves.size(); ++channel ) {
            auto &curve{ section.mCurves[channel] };
            const auto number{ static_cast<f64>( value[static_cast<glm::length_t>( channel )] ) };

            // What has nothing in between steps from key to key.
            if ( !property.IsContinuous() && !curve.FindKey( time ) ) {
                curve.SetKey( { .mTime = time, .mValue = number, .mInterpolation = CurveInterpolation::eConstant } );
            }
            else {
                curve.SetValue( time, number );
            }
        }

        return true;
    }

    auto KeyMorph( SequenceDocument &document, const SequenceID binding, const scene::World &world, const scene::Actor &morphed, const eastl::string_view target, const Tick time ) -> void {
        const auto *weight{ morphed.GetComponent<scene::MorphTargetsComponent>().FindWeight( target ) };
        const auto value{ weight ? *weight : scene::MorphSystem::GetModelWeight( world, morphed, target ) };
        auto *track{ document.FindTrack( SequenceTrackType::eMorph, binding, target ) };

        if ( !track ) {
            track = &document.AddTrack( SequenceTrackType::eMorph, binding, target );
        }

        EnsureSection( document, *track, time ).mCurves.front().SetValue( time, static_cast<f64>( value ) );
    }

    auto KeySection( const SequenceTrack &track, SequenceSection &section, const Tick time ) -> void {
        const auto channels{ track.GetChannels() };

        for ( usize channel{}; channel < channels.size() && channel < section.mCurves.size(); ++channel ) {
            section.mCurves[channel].SetValue( time, section.Evaluate( channel, static_cast<f64>( time ), channels[channel].mDefault ) );
        }
    }

    auto ArrangeSections( SequenceTrack &track ) -> void {
        auto &sections{ track.mSections };
        eastl::sort( sections.begin(), sections.end(), []( const SequenceSection &left, const SequenceSection &right ) {
            return left.mRange.mStart < right.mRange.mStart;
        } );

        if ( track.mType != SequenceTrackType::eAnimation && track.mType != SequenceTrackType::eCamera ) {
            return;
        }

        for ( usize index{ 1 }; index < sections.size(); ++index ) {
            const auto overlap{ sections[index - 1].mRange.mEnd - sections[index].mRange.mStart };

            if ( overlap > 0 ) {
                sections[index].mEaseIn = eastl::min( overlap, sections[index].mRange.GetLength() );
            }
        }
    }

}// namespace mikoto::editor
