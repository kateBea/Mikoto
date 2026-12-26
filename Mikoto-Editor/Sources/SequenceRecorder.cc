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

#include <Animation/AnimationWorld.hh>
#include <Application/SequenceKeys.hh>
#include <Application/SequenceRecorder.hh>
#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Sequencer/SequenceRun.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::sequencer;

    // How far a curve may pass from what was recorded: too little to see.
    static constexpr f64 kPositionTolerance{ 0.002 };
    static constexpr f64 kAngleTolerance{ 0.1 };
    static constexpr f64 kScaleTolerance{ 0.001 };
    static constexpr f64 kPropertyTolerance{ 0.01 };

    // What a camera does besides moving.
    static constexpr cstr kLensProperties[]{ "Camera.FieldOfView", "Camera.FocusDistance" };

    static auto FindAnimator( scene::World &world, const u64 actor ) -> const animation::Animator * {
        const auto *animated{ FindAnimated( world, actor ) };
        return animated ? world.GetAnimation().Find( animated->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) : nullptr;
    }

    auto SequenceRecorder::Start( scene::World &world, const eastl::span<const u64> actors ) -> void {
        mTracks.clear();
        mSeconds = 0.0;
        mRecording = true;

        for ( const auto id: actors ) {
            const auto *actor{ world.FindByID( id ) };

            if ( !actor ) {
                continue;
            }

            auto &track{ mTracks.push_back() };
            track.mActor = id;
            track.mDegrees = actor->GetComponent<scene::TransformComponent>().GetRotation();

            if ( const auto *animator{ FindAnimator( world, id ) } ) {
                track.mPoses = eastl::make_unique<asset::AnimationRecording>( animator->GetModel() );
            }

            if ( actor->HasComponent<scene::CameraComponent>() ) {
                for ( const auto *name: kLensProperties ) {
                    track.mProperties.push_back( { .mProperty = scripting::api::FindAnimatableProperty( name ) } );
                }
            }
        }

        Update( world );
    }

    auto SequenceRecorder::Update( scene::World &world ) -> void {
        if ( !mRecording ) {
            return;
        }

        if ( !mTracks.empty() && !mTracks.front().mKeys.front().empty() ) {
            mSeconds += static_cast<f64>( world.GetTime().mDelta );
        }

        const auto time{ ToTicks( mSeconds ) };
        const scripting::ScriptContext::Scope scope{ world };

        for ( auto &track: mTracks ) {
            auto *actor{ world.FindByID( track.mActor ) };

            if ( !actor ) {
                continue;
            }

            const auto &transform{ actor->GetComponent<scene::TransformComponent>() };
            track.mDegrees = UnrollAngles( transform.GetRotation(), track.mDegrees );

            for ( glm::length_t axis{}; axis < 3; ++axis ) {
                const auto place{ static_cast<usize>( axis ) };
                track.mKeys[kPositionChannel + place].push_back( { .mTime = time, .mValue = transform.GetTranslation()[axis] } );
                track.mKeys[kRotationChannel + place].push_back( { .mTime = time, .mValue = static_cast<f64>( track.mDegrees[axis] ) } );
                track.mKeys[kScaleChannel + place].push_back( { .mTime = time, .mValue = static_cast<f64>( transform.GetScale()[axis] ) } );
            }

            if ( const auto *animator{ track.mPoses ? FindAnimator( world, track.mActor ) : nullptr } ) {
                track.mPoses->Add( static_cast<f32>( mSeconds ), animator->GetJointModelMatrices() );
            }

            for ( auto &property: track.mProperties ) {
                if ( float4 value{}; property.mProperty && scripting::api::TryRead( *property.mProperty, *actor, value ) ) {
                    property.mKeys.push_back( { .mTime = time, .mValue = static_cast<f64>( value.x ) } );
                }
            }
        }
    }

    auto SequenceRecorder::FinishProperties( Track &recorded, SequenceDocument &document, const SequenceID binding, const TickRange &range ) const -> void {
        for ( auto &[property, keys]: recorded.mProperties ) {
            // What stood still needs no track.
            const auto moves{ [&]( const CurveKey &key ) { return glm::abs( key.mValue - keys.front().mValue ) > kPropertyTolerance; } };

            if ( !eastl::any_of( keys.begin(), keys.end(), moves ) ) {
                continue;
            }

            auto *track{ document.FindTrack( SequenceTrackType::eProperty, binding, property->mName ) };

            if ( !track ) {
                track = &document.AddTrack( SequenceTrackType::eProperty, binding, property->mName );
            }

            auto &curve{ document.AddSection( *track, range ).mCurves.front() };
            curve.SetKeys( eastl::move( keys ) );
            curve.Move( range.mStart );
            curve.Simplify( kPropertyTolerance );
            ArrangeSections( *track );
        }
    }

    auto SequenceRecorder::FinishPoses( const Track &recorded, SequenceDocument &document, const SequenceID binding, const TickRange &range, const filesystem::Path &file ) const -> void {
        if ( !recorded.mPoses || recorded.mPoses->GetPoseCount() < 2 ) {
            return;
        }

        // Beside the sequence, by the actor's name; a second take doesn't write over the first.
        const auto actor{ document.FindBinding( binding )->mName };
        const auto folder{ file.GetDirectory() };
        const auto stem{ string::Format( "{} {}", eastl::string{ file.GetStem() }, actor ) };
        auto name{ stem };
        filesystem::Path path{};

        for ( u32 take{ 2 };; ++take ) {
            path = filesystem::Path{ string::Format( "{}/{}.mktanim", folder.GetPath(), name ) };

            if ( !path.Exists() ) {
                break;
            }

            name = string::Format( "{} {}", stem, take );
        }

        recorded.mPoses->Build( name )->Save( path );
        auto *track{ document.FindTrack( SequenceTrackType::eAnimation, binding ) };

        if ( !track ) {
            track = &document.AddTrack( SequenceTrackType::eAnimation, binding );
        }

        auto &section{ document.AddSection( *track, range ) };
        section.mName = name;
        section.mPath = path;
        ArrangeSections( *track );
    }

    auto SequenceRecorder::Finish( SequenceDocument &document, const scene::World &scene, const Tick time, const filesystem::Path &file ) -> void {
        mRecording = false;
        eastl::string error{};
        const auto end{ time + eastl::max( ToTicks( mSeconds ), document.mFrameLength ) };

        for ( auto &recorded: mTracks ) {
            const auto *actor{ scene.FindByID( recorded.mActor ) };

            // One the game made on the way isn't there any more.
            if ( !actor || recorded.mKeys.front().empty() ) {
                continue;
            }

            const auto binding{ BindActor( document, *actor ) };
            auto *track{ document.FindTrack( SequenceTrackType::eTransform, binding ) };

            if ( !track ) {
                track = &document.AddTrack( SequenceTrackType::eTransform, binding );
            }

            auto &section{ document.AddSection( *track, { time, end } ) };

            for ( usize channel{}; channel < kTransformChannels; ++channel ) {
                auto &curve{ section.mCurves[channel] };
                curve.SetKeys( eastl::move( recorded.mKeys[channel] ) );
                curve.Move( time );
                curve.Simplify( channel < kRotationChannel ? kPositionTolerance : channel < kScaleChannel ? kAngleTolerance : kScaleTolerance );
            }

            ArrangeSections( *track );
            FinishProperties( recorded, document, binding, { time, end } );

            try {
                FinishPoses( recorded, document, binding, { time, end }, file );
            } catch ( const std::exception &exception ) {
                error = exception.what();
            }
        }

        document.mRange.mEnd = eastl::max( document.mRange.mEnd, end );
        mTracks.clear();

        if ( !error.empty() ) {
            MKT_THROW_RUNTIME_ERROR( error.c_str() );
        }
    }

    auto SequenceRecorder::IsRecording() const -> bool {
        return mRecording;
    }

}// namespace mikoto::editor
