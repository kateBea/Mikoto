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


#include <cmath>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Animation/AnimationWorld.hh>
#include <Assets/AssetRegistryService.hh>
#include <Audio/AudioService.hh>
#include <Core/Profiler.hh>
#include <Logging/Logger.hh>
#include <Math/Math.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Sequencer/SequenceRun.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::sequencer {

    using namespace mikoto::core;

    // Sequences inside sequences; one that holds itself stops here.
    static constexpr u32 kMaxDepth{ 8 };

    static auto ToDegrees( const quat &rotation ) -> float3 {
        return math::EntityRotationDegrees( glm::mat4_cast( rotation ) );
    }

    static auto ToRotation( const float3 &degrees ) -> quat {
        return glm::normalize( glm::quat_cast( math::EntityRotationMatrix( degrees ) ) );
    }

    static auto Mix( const SequenceTransform &from, const SequenceTransform &to, const f32 weight ) -> SequenceTransform {
        return {
            .mPosition = glm::mix( from.mPosition, to.mPosition, static_cast<f64>( weight ) ),
            .mRotation = glm::slerp( from.mRotation, to.mRotation, weight ),
            .mScale = glm::mix( from.mScale, to.mScale, weight ),
        };
    }

    static auto HasKeys( const SequenceSection &section, const usize first, const usize count ) -> bool {
        const auto last{ eastl::min( first + count, section.mCurves.size() ) };

        for ( auto channel{ first }; channel < last; ++channel ) {
            if ( !section.mCurves[channel].IsEmpty() ) {
                return true;
            }
        }

        return false;
    }

    template<typename Vector>
    static auto EvaluateVector( const SequenceSection &section, const usize first, const f64 time, Vector value ) -> Vector {
        for ( glm::length_t axis{}; axis < Vector::length(); ++axis ) {
            value[axis] = static_cast<typename Vector::value_type>( section.Evaluate( first + static_cast<usize>( axis ), time, static_cast<f64>( value[axis] ) ) );
        }

        return value;
    }

    // The way between the two keys around @p time as one turn, not three.
    static auto EvaluateShortestTurn( const SequenceSection &section, const f64 time, const float3 &fallback ) -> quat {
        eastl::optional<CurveKey> from{};
        eastl::optional<CurveKey> to{};

        for ( usize axis{}; axis < 3; ++axis ) {
            for ( const auto &key: section.mCurves[kRotationChannel + axis].GetKeys() ) {
                if ( static_cast<f64>( key.mTime ) <= time && ( !from || key.mTime > from->mTime ) ) {
                    from = key;
                }

                if ( static_cast<f64>( key.mTime ) > time && ( !to || key.mTime < to->mTime ) ) {
                    to = key;
                }
            }
        }

        const auto at{ [&]( const f64 moment ) { return ToRotation( EvaluateVector( section, kRotationChannel, moment, fallback ) ); } };

        if ( !from || !to || from->mInterpolation == CurveInterpolation::eConstant ) {
            return at( from ? static_cast<f64>( from->mTime ) : time );
        }

        auto share{ ( time - static_cast<f64>( from->mTime ) ) / static_cast<f64>( to->mTime - from->mTime ) };

        if ( from->mInterpolation == CurveInterpolation::eCubic ) {
            share = glm::smoothstep( 0.0, 1.0, share );
        }

        return glm::slerp( at( static_cast<f64>( from->mTime ) ), at( static_cast<f64>( to->mTime ) ), static_cast<f32>( share ) );
    }

    auto PlaceInRange( const f64 time, const TickRange &range, const bool loops ) -> f64 {
        const auto start{ static_cast<f64>( range.mStart ) };
        const auto end{ static_cast<f64>( range.mEnd ) };

        if ( !loops ) {
            return glm::clamp( time, start, end );
        }

        const auto length{ end - start };
        const auto passed{ std::fmod( time - start, length ) };
        return start + ( passed < 0.0 ? passed + length : passed );
    }

    auto FindAnimated( scene::World &world, const u64 id ) -> scene::Actor * {
        auto *actor{ id != 0 ? world.FindByID( id ) : nullptr };

        if ( !actor || actor->HasComponent<scene::AnimatorComponent>() ) {
            return actor;
        }

        for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
            if ( auto *found{ FindAnimated( world, child ) } ) {
                return found;
            }
        }

        return nullptr;
    }

    auto FindMorphed( scene::World &world, const u64 id ) -> scene::Actor * {
        auto *actor{ id != 0 ? world.FindByID( id ) : nullptr };

        if ( !actor || actor->HasComponent<scene::MorphTargetsComponent>() ) {
            return actor;
        }

        for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
            if ( auto *found{ FindMorphed( world, child ) } ) {
                return found;
            }
        }

        return nullptr;
    }

    auto GetHolderPose( scene::World &world, const scene::Actor &holder, const eastl::string_view joint ) -> SequenceTransform {
        auto place{ holder.GetComponent<scene::TransformComponent>().GetWorldTransform() };

        if ( const auto *animated{ joint.empty() ? nullptr : FindAnimated( world, static_cast<u64>( holder.GetComponent<scene::TagComponent>().GetGuid() ) ) } ) {
            const auto *animator{ world.GetAnimation().Find( animated->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) };
            const auto index{ animator ? animator->FindJoint( joint ) : -1 };

            if ( index >= 0 ) {
                place = animated->GetComponent<scene::TransformComponent>().GetWorldTransform() * animator->GetJointModelMatrices()[static_cast<usize>( index )];
            }
        }

        const float3 scale{ glm::length( float3{ place[0] } ), glm::length( float3{ place[1] } ), glm::length( float3{ place[2] } ) };
        const float3x3 basis{ float3{ place[0] } / scale.x, float3{ place[1] } / scale.y, float3{ place[2] } / scale.z };

        return {
            .mPosition = world.GetOrigin() + double3{ float3{ place[3] } },
            .mRotation = glm::normalize( glm::quat_cast( basis ) ),
            .mScale = scale,
        };
    }

    // ---------------------------------------------------------------- Who takes part

    SequenceRun::SequenceRun( scene::World &world, filesystem::Path path, const u32 depth )
        : mWorld{ world },
          mPath{ eastl::move( path ) },
          mDepth{ depth } {
        FollowDocument();
    }

    SequenceRun::~SequenceRun() {
        Silence();
        mInner.clear();
        RemoveSpawned();
    }

    auto SequenceRun::FollowDocument() -> void {
        const auto revision{ SequenceDocument::GetRevision() };

        if ( mDocument && mRevision == revision ) {
            return;
        }

        const auto before{ mDocument };
        mDocument = SequenceDocument::Load( mPath );
        mRevision = SequenceDocument::GetRevision();

        if ( mDocument && ( !before || before->mBindings != mDocument->mBindings ) ) {
            RemoveSpawned();
            SetRoles( eastl::vector<scene::SequenceRole>{ mRoles } );
            SpawnActors();
        }
    }

    auto SequenceRun::SetRoles( const eastl::vector<scene::SequenceRole> &roles ) -> void {
        mRoles = roles;

        if ( !mDocument ) {
            return;
        }

        for ( const auto &binding: mDocument->mBindings ) {
            if ( binding.IsSpawned() ) {
                continue;
            }

            const auto role{ eastl::find_if( roles.begin(), roles.end(), [&binding]( const scene::SequenceRole &candidate ) { return candidate.mName == binding.mName; } ) };
            mActors[binding.mID] = role != roles.end() && role->mActor != 0 ? role->mActor : binding.mActor;
        }

        for ( auto &[section, run]: mInner ) {
            run->SetRoles( roles );
        }
    }

    auto SequenceRun::SpawnActors() -> void {
        const scripting::ScriptContext::Scope scope{ mWorld };

        for ( const auto &binding: mDocument->mBindings ) {
            if ( !binding.IsSpawned() ) {
                continue;
            }

            try {
                auto *actor{ scripting::api::Actor::InstantiatePrefab( binding.mPrefab.GetC_Str(), {}, quat{ 1.0f, 0.0f, 0.0f, 0.0f }, nullptr ) };
                mWorld.GetRegistry().emplace_or_replace<scene::TemporaryComponent>( actor->Get() );
                const auto id{ static_cast<u64>( actor->GetComponent<scene::TagComponent>().GetGuid() ) };
                mActors[binding.mID] = id;
                mSpawned.push_back( id );
            } catch ( const std::exception &exception ) {
                MKT_CORE_LOGGER_WARN( "The sequence '{}' could not make '{}': {}", mPath.GetC_Str(), binding.mName.c_str(), exception.what() );
            }
        }
    }

    auto SequenceRun::RemoveSpawned() -> void {
        for ( const auto id: mSpawned ) {
            // In Play a system may be going through the actors right now.
            if ( mWorld.IsPlaying() ) {
                mWorld.RemoveActor( id );
            }
            else {
                ( void )mWorld.RemoveActorNow( id );
            }
        }

        mSpawned.clear();
    }

    auto SequenceRun::GetDocument() const -> const SequenceDocument * {
        return mDocument.get();
    }

    auto SequenceRun::GetActor( const SequenceID binding ) const -> u64 {
        const auto found{ mActors.find( binding ) };
        return found != mActors.end() ? found->second : 0;
    }

    auto SequenceRun::FindActor( const SequenceID binding ) const -> scene::Actor * {
        const auto id{ GetActor( binding ) };
        return id != 0 ? mWorld.FindByID( id ) : nullptr;
    }

    // ---------------------------------------------------------------- A frame

    template<typename Callback>
    auto SequenceRun::ForEachSection( const SequenceTrack &track, const f64 time, const Callback &callback ) const -> void {
        const SequenceSection *kept{};

        for ( const auto &section: track.mSections ) {
            const auto end{ static_cast<f64>( section.mRange.mEnd ) };

            if ( time < static_cast<f64>( section.mRange.mStart ) ) {
                continue;
            }

            // The sequence's last picture shows what lasts until its end.
            if ( time < end || ( time == end && section.mRange.mEnd == mDocument->mRange.mEnd ) ) {
                if ( kept ) {
                    callback( *kept, static_cast<f64>( kept->mRange.mEnd ), 1.0f );
                    kept = nullptr;
                }

                callback( section, time, time < end ? section.GetWeight( time ) : 1.0f );
            }
            else if ( section.mKeeps && ( !kept || kept->mRange.mEnd <= section.mRange.mEnd ) ) {
                kept = &section;
            }
        }

        if ( kept ) {
            callback( *kept, static_cast<f64>( kept->mRange.mEnd ), 1.0f );
        }
    }

    auto SequenceRun::Evaluate( SequenceFrame &frame, const f64 time ) -> void {
        MKT_BEGIN_PROFILER();
        FollowDocument();

        if ( !mDocument ) {
            return;
        }

        // Clips that carry their actor along start from where its transform puts it.
        for ( const auto &track: mDocument->mTracks ) {
            if ( track.mType == SequenceTrackType::eTransform && !track.mMuted ) {
                EvaluateTransform( frame, track, time );
            }
        }

        for ( const auto &track: mDocument->mTracks ) {
            if ( track.mMuted ) {
                continue;
            }

            switch ( track.mType ) {
                case SequenceTrackType::eProperty: EvaluateProperty( frame, track, time ); break;
                case SequenceTrackType::eActive: EvaluateActive( frame, track, time ); break;
                case SequenceTrackType::eAnimation: EvaluateAnimation( frame, track, time ); break;
                case SequenceTrackType::eGoal: EvaluateGoal( frame, track, time ); break;
                case SequenceTrackType::eMorph: EvaluateMorph( frame, track, time ); break;
                case SequenceTrackType::ePlay: EvaluatePlay( frame, track, time ); break;
                case SequenceTrackType::eAudio: EvaluateAudio( frame, track, time ); break;
                case SequenceTrackType::eEvent: EvaluateEvents( frame, track ); break;
                case SequenceTrackType::eCamera: EvaluateCamera( frame, track, time ); break;
                case SequenceTrackType::eFade:
                case SequenceTrackType::eSubtitle: EvaluateScreen( frame, track, time ); break;
                case SequenceTrackType::eSlowMotion: EvaluateSlowMotion( frame, track, time ); break;
                case SequenceTrackType::eSequence: EvaluateSequence( frame, track, time ); break;
                case SequenceTrackType::eAttach: {
                    // Taken here, so it comes back later; EvaluateAttached places it.
                    if ( const auto *actor{ FindActor( track.mBinding ) } ) {
                        ForEachSection( track, time, [&]( const SequenceSection &section, f64, f32 ) {
                            ( void )frame.mValues.TakeTransform( *actor, section.mKeeps );
                        } );
                    }

                    break;
                }
                default: break;
            }
        }
    }

    auto SequenceRun::EvaluateTransform( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        const auto *actor{ FindActor( track.mBinding ) };

        if ( !actor ) {
            return;
        }

        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            auto &value{ *frame.mValues.TakeTransform( *actor, section.mKeeps ) };
            auto target{ value };
            target.mPosition = EvaluateVector( section, kPositionChannel, moment, value.mPosition );
            target.mScale = EvaluateVector( section, kScaleChannel, moment, value.mScale );

            if ( HasKeys( section, kRotationChannel, 3 ) ) {
                const auto degrees{ ToDegrees( value.mRotation ) };
                target.mRotation = track.mShortestTurn ? EvaluateShortestTurn( section, moment, degrees )
                                                       : ToRotation( EvaluateVector( section, kRotationChannel, moment, degrees ) );
            }

            value = weight < 1.0f ? Mix( value, target, weight ) : target;
        } );
    }

    auto SequenceRun::EvaluateProperty( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        auto *actor{ FindActor( track.mBinding ) };
        const auto *property{ scripting::api::FindAnimatableProperty( track.mProperty ) };

        if ( !actor || !property ) {
            return;
        }

        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            if ( auto *value{ frame.mValues.TakeProperty( *actor, *property, section.mKeeps ) } ) {
                const auto target{ EvaluateVector( section, 0, moment, *value ) };
                // A switch has nothing between off and on.
                *value = property->IsContinuous() ? glm::mix( *value, target, weight ) : target;
            }
        } );
    }

    auto SequenceRun::EvaluateActive( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        const auto *actor{ track.mSections.empty() ? nullptr : FindActor( track.mBinding ) };

        if ( !actor ) {
            return;
        }

        auto &active{ *frame.mValues.TakeActive( *actor, track.mSections.back().mKeeps ) };
        active = false;
        ForEachSection( track, time, [&active]( const SequenceSection &, f64, f32 ) { active = true; } );
    }

    auto SequenceRun::GetClip( const SequenceSection &section ) -> core::Ref<asset::Animation> {
        auto &file{ mClips[section.mID] };

        if ( file.mPath != section.mPath.GetPath() ) {
            // One that can't be loaded stays empty, so it isn't tried again every frame.
            file = { .mPath = eastl::string{ section.mPath.GetPath() }, .mClip = asset::AssetRegistryService::Get()->LoadNow<asset::Animation>( section.mPath ).Get() };
        }

        return file.mClip;
    }

    auto SequenceRun::EvaluateAnimation( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        const auto *animated{ FindAnimated( mWorld, GetActor( track.mBinding ) ) };
        auto *animator{ animated ? mWorld.GetAnimation().Find( animated->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) : nullptr };

        if ( !animator ) {
            return;
        }

        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            frame.mValues.AddClip( *animated, {
                .mClip = section.mName,
                .mAsset = section.mPath.IsEmpty() ? core::Ref<asset::Animation>{} : GetClip( section ),
                .mSeconds = static_cast<f32>( ToSeconds( section.GetInnerTime( moment ) ) ),
                .mWeight = weight * static_cast<f32>( section.Evaluate( 0, moment, 1.0 ) ),
                .mLoops = section.mLoops,
            } );
        } );

        // Each clip goes on from where the one before it brought the character.
        animation::RootStep way{};
        const SequenceSection *last{};

        for ( const auto &section: track.mSections ) {
            if ( !section.mRootMotion || time < static_cast<f64>( section.mRange.mStart ) ) {
                continue;
            }

            const auto until{ glm::min( time, static_cast<f64>( section.mRange.mEnd ) ) };
            const auto before{ animator->GetRootStep( section.mName, static_cast<f32>( ToSeconds( static_cast<f64>( section.mOffset ) ) ), section.mLoops ) };
            const auto after{ animator->GetRootStep( section.mName, static_cast<f32>( ToSeconds( section.GetInnerTime( until ) ) ), section.mLoops ) };
            const auto turn{ glm::angleAxis( way.mTurn - before.mTurn, float3{ 0.0f, 1.0f, 0.0f } ) };
            way.mMove += turn * ( after.mMove - before.mMove );
            way.mTurn += after.mTurn - before.mTurn;
            last = &section;
        }

        if ( const auto *actor{ last ? FindActor( track.mBinding ) : nullptr } ) {
            auto &value{ *frame.mValues.TakeTransform( *actor, last->mKeeps ) };
            value.mPosition += double3{ value.mRotation * ( value.mScale * way.mMove ) };
            value.mRotation = value.mRotation * glm::angleAxis( way.mTurn, float3{ 0.0f, 1.0f, 0.0f } );
        }
    }

    auto SequenceRun::EvaluateGoal( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        const auto *animated{ FindAnimated( mWorld, GetActor( track.mBinding ) ) };

        if ( !animated ) {
            return;
        }

        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            if ( const auto target{ GetActor( section.mTarget ) }; target != 0 ) {
                frame.mValues.SetGoal( *animated, {
                    .mName = section.mName,
                    .mActor = target,
                    .mWeight = weight * static_cast<f32>( section.Evaluate( 0, moment, 1.0 ) ),
                } );
            }
        } );
    }

    auto SequenceRun::EvaluateMorph( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        const auto *morphed{ FindMorphed( mWorld, GetActor( track.mBinding ) ) };

        if ( !morphed ) {
            return;
        }

        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            auto &value{ *frame.mValues.TakeMorph( *morphed, track.mProperty, section.mKeeps ) };
            value = glm::mix( value, static_cast<f32>( section.Evaluate( 0, moment, static_cast<f64>( value ) ) ), weight );
        } );
    }

    auto SequenceRun::EvaluateEvents( SequenceFrame &frame, const SequenceTrack &track ) const -> void {
        for ( const auto &passed: frame.mPassed ) {
            for ( const auto &event: track.mEvents ) {
                // The very last moment counts too: nothing comes after it.
                if ( passed.Contains( event.mTime ) || ( event.mTime == passed.mEnd && passed.mEnd == mDocument->mRange.mEnd ) ) {
                    frame.mMessages.push_back( { .mName = event.mName, .mActor = GetActor( track.mBinding ) } );
                }
            }
        }
    }

    // ---------------------------------------------------------------- What runs by itself

    static auto Start( scene::World &world, scene::Actor &actor, const f32 strength, const f64 seconds ) -> void {
        namespace api = scripting::api;
        const scripting::ScriptContext::Scope scope{ world };

        if ( api::ParticleSystem::Exists( actor ) ) {
            api::ParticleSystem::Restart( actor );
        }

        if ( api::VideoPlayer::Exists( actor ) ) {
            api::VideoPlayer::SetTime( actor, seconds );
            api::VideoPlayer::Play( actor );
        }

        if ( api::AudioSource::Exists( actor ) ) {
            api::AudioSource::Play( actor );
        }

        if ( actor.HasComponent<scene::CameraShakeSourceComponent>() ) {
            const auto &source{ actor.GetComponent<scene::CameraShakeSourceComponent>() };
            world.GetCameraShakes().Play( source.mShake, source.mScale * strength, static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) );
        }
    }

    static auto End( scene::World &world, const u64 id ) -> void {
        namespace api = scripting::api;
        auto *actor{ world.FindByID( id ) };

        if ( !actor ) {
            return;
        }

        const scripting::ScriptContext::Scope scope{ world };

        if ( api::ParticleSystem::Exists( *actor ) ) {
            api::ParticleSystem::Stop( *actor, false );
        }

        if ( api::VideoPlayer::Exists( *actor ) ) {
            api::VideoPlayer::Pause( *actor );
        }

        if ( api::AudioSource::Exists( *actor ) ) {
            api::AudioSource::Stop( *actor );
        }

        world.GetCameraShakes().Stop( id, false );
    }

    auto SequenceRun::EvaluatePlay( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        // Only in the game: what it starts is not among the values that come back.
        const auto runs{ frame.mRuns && mWorld.IsPlaying() };

        for ( const auto &section: track.mSections ) {
            const auto inside{ runs && time >= static_cast<f64>( section.mRange.mStart ) && time < static_cast<f64>( section.mRange.mEnd ) };
            const auto started{ mStarted.find( section.mID ) };

            if ( !inside && started != mStarted.end() ) {
                End( mWorld, started->second );
                mStarted.erase( started );
            }
            else if ( inside && started == mStarted.end() ) {
                if ( auto *actor{ FindActor( track.mBinding ) } ) {
                    Start( mWorld, *actor, static_cast<f32>( section.Evaluate( 0, time, 1.0 ) ), ToSeconds( section.GetInnerTime( time ) ) );
                    mStarted.emplace( section.mID, GetActor( track.mBinding ) );
                }
            }
        }
    }

    auto SequenceRun::EvaluateAudio( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        // Opening a file takes a moment, so it happens before its sound is due.
        static constexpr f64 kEarly{ static_cast<f64>( kTicksPerSecond ) };
        auto *service{ audio::AudioService::GetPtr() };
        auto *device{ service ? service->GetDevice() : nullptr };

        for ( const auto &section: track.mSections ) {
            const auto start{ static_cast<f64>( section.mRange.mStart ) };
            const auto wanted{ device && frame.mRuns && time >= start - kEarly && time < static_cast<f64>( section.mRange.mEnd ) };
            auto voice{ mVoices.find( section.mID ) };

            if ( !wanted ) {
                if ( voice != mVoices.end() ) {
                    if ( voice->second ) {
                        voice->second->Stop();
                    }

                    mVoices.erase( voice );
                }

                continue;
            }

            if ( voice == mVoices.end() ) {
                // One that can't be opened stays as an empty voice, so it isn't tried again every frame.
                voice = mVoices.emplace( section.mID, section.mPath.IsEmpty() ? audio::AudioSourceHandle{} : device->CreateSource( section.mPath ) ).first;
            }

            auto &source{ voice->second };

            if ( !source || time < start ) {
                continue;
            }

            const auto volume{ mWorld.HasFocus() ? static_cast<f32>( glm::max( section.Evaluate( 0, time, 1.0 ), 0.0 ) ) : 0.0f };
            source->SetVolume( section.GetWeight( time ) * volume );
            source->SetPitch( section.mSpeed * static_cast<f32>( section.Evaluate( 1, time, 1.0 ) ) );

            // An actor's sound comes from it, where there are ears in the world.
            const auto *actor{ mWorld.IsPlaying() ? FindActor( track.mBinding ) : nullptr };

            if ( source->IsSpatialized() != ( actor != nullptr ) ) {
                source->SetSpatialization( actor != nullptr );
            }

            if ( actor ) {
                source->SetPosition( float3{ actor->GetComponent<scene::TransformComponent>().GetWorldTransform()[3] } );
            }

            if ( !source->IsPlaying() && !source->HasFinished() ) {
                source->SetLooping( section.mLoops );
                source->Play();
                ( void )source->Seek( static_cast<f32>( ToSeconds( section.GetInnerTime( time ) ) ) );
            }
        }
    }

    auto SequenceRun::Silence() -> void {
        for ( auto &[section, voice]: mVoices ) {
            if ( voice ) {
                voice->Stop();
            }
        }

        for ( const auto &[section, actor]: mStarted ) {
            End( mWorld, actor );
        }

        for ( const auto &[section, run]: mInner ) {
            run->Silence();
        }

        mVoices.clear();
        mStarted.clear();
    }

    // ---------------------------------------------------------------- The picture

    auto SequenceRun::EvaluateCamera( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) const -> void {
        const auto &sections{ track.mSections };

        for ( usize index{}; index < sections.size(); ++index ) {
            const auto &section{ sections[index] };
            const auto end{ static_cast<f64>( section.mRange.mEnd ) };

            if ( time < static_cast<f64>( section.mRange.mStart ) || time > end || ( time == end && section.mRange.mEnd != mDocument->mRange.mEnd ) ) {
                continue;
            }

            // Where cameras lie end to end, the easing leads from one to the next; alone it leads from and
            // to the game's own.
            const auto *before{ index > 0 && sections[index - 1].mRange.mEnd >= section.mRange.mStart ? &sections[index - 1] : nullptr };
            const auto followed{ index + 1 < sections.size() && sections[index + 1].mRange.mStart <= section.mRange.mEnd };
            const auto camera{ GetActor( section.mTarget ) };
            auto leaving{ section };
            leaving.mEaseIn = 0;
            auto coming{ section };
            coming.mEaseOut = 0;
            const auto left{ followed ? 1.0f : leaving.GetWeight( time ) };

            if ( left < 1.0f ) {
                frame.mCut = scene::CameraCut{ .mFrom = camera, .mTo = 0, .mWeight = 1.0f - left };
            }
            else {
                frame.mCut = scene::CameraCut{ .mFrom = before ? GetActor( before->mTarget ) : 0, .mTo = camera, .mWeight = coming.GetWeight( time ) };
            }
        }
    }

    auto SequenceRun::EvaluateScreen( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) const -> void {
        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            if ( track.mType == SequenceTrackType::eSubtitle ) {
                if ( !frame.mSubtitle.empty() && !section.mName.empty() ) {
                    frame.mSubtitle += '\n';
                }

                frame.mSubtitle += section.mName;
                frame.mSubtitleOpacity = glm::max( frame.mSubtitleOpacity, weight );
                return;
            }

            const auto cover{ glm::clamp( section.mColor.a * weight * static_cast<f32>( section.Evaluate( 0, moment, 1.0 ) ), 0.0f, 1.0f ) };
            const auto whole{ cover + frame.mFade.a * ( 1.0f - cover ) };

            if ( whole > 0.0f ) {
                frame.mFade = { glm::mix( float3{ frame.mFade }, float3{ section.mColor }, cover / whole ), whole };
            }
        } );
    }

    auto SequenceRun::EvaluateSlowMotion( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) const -> void {
        if ( !mWorld.IsPlaying() ) {
            return;
        }

        ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
            // The sequence itself slows down too, and must get out of it again.
            static constexpr f64 kSlowest{ 0.01 };
            auto &scale{ *frame.mValues.TakeTimeDilation() };
            scale = glm::mix( scale, static_cast<f32>( glm::max( section.Evaluate( 0, moment, 1.0 ), kSlowest ) ), weight );
        } );
    }

    // ---------------------------------------------------------------- Sequences inside

    auto SequenceRun::EvaluateSequence( SequenceFrame &frame, const SequenceTrack &track, const f64 time ) -> void {
        for ( const auto &section: track.mSections ) {
            const auto start{ static_cast<f64>( section.mRange.mStart ) };
            const auto end{ static_cast<f64>( section.mRange.mEnd ) };
            const auto inside{ time >= start && ( time < end || ( time == end && section.mRange.mEnd == mDocument->mRange.mEnd ) ) };

            if ( ( !inside && !( section.mKeeps && time >= end ) ) || section.mPath.IsEmpty() || mDepth + 1 >= kMaxDepth ) {
                mInner.erase( section.mID );
                continue;
            }

            auto &inner{ mInner[section.mID] };

            if ( !inner ) {
                inner = eastl::make_unique<SequenceRun>( mWorld, section.mPath, mDepth + 1 );
                inner->SetRoles( mRoles );
            }

            const auto *document{ inner->GetDocument() };

            if ( !document ) {
                continue;
            }

            // Its own time starts at its own start.
            const auto place{ [&]( const f64 moment ) {
                return PlaceInRange( static_cast<f64>( document->mRange.mStart ) + section.GetInnerTime( moment ), document->mRange, section.mLoops );
            } };
            auto passed{ eastl::move( frame.mPassed ) };
            frame.mPassed.clear();

            for ( const auto &span: passed ) {
                const auto from{ glm::max( static_cast<f64>( span.mStart ), start ) };
                const auto to{ glm::min( static_cast<f64>( span.mEnd ), end ) };

                if ( from >= to ) {
                    continue;
                }

                const TickRange within{ static_cast<Tick>( place( from ) ), static_cast<Tick>( place( to ) ) };

                if ( within.mStart <= within.mEnd ) {
                    frame.mPassed.push_back( within );
                }
                else {
                    frame.mPassed.push_back( { within.mStart, document->mRange.mEnd } );
                    frame.mPassed.push_back( { document->mRange.mStart, within.mEnd } );
                }
            }

            inner->Evaluate( frame, place( glm::min( time, end ) ) );
            frame.mPassed = eastl::move( passed );
        }
    }

    // ---------------------------------------------------------------- Holding on

    auto SequenceRun::EvaluateAttached( SequenceValues &values, const f64 time ) -> void {
        if ( !mDocument ) {
            return;
        }

        for ( const auto &track: mDocument->mTracks ) {
            auto *actor{ track.mType == SequenceTrackType::eAttach && !track.mMuted ? FindActor( track.mBinding ) : nullptr };

            if ( !actor ) {
                continue;
            }

            ForEachSection( track, time, [&]( const SequenceSection &section, const f64 moment, const f32 weight ) {
                const auto *holder{ FindActor( section.mTarget ) };

                if ( !holder || holder == actor ) {
                    return;
                }

                const auto held{ GetHolderPose( mWorld, *holder, section.mName ) };
                const auto now{ GetHolderPose( mWorld, *actor, {} ) };
                const auto offset{ EvaluateVector( section, kPositionChannel, moment, float3{} ) };
                const auto degrees{ EvaluateVector( section, kRotationChannel, moment, float3{} ) };
                const SequenceTransform place{
                    .mPosition = held.mPosition + double3{ held.mRotation * offset },
                    .mRotation = held.mRotation * ToRotation( degrees ),
                    .mScale = now.mScale,
                };
                const auto [position, rotation, scale]{ weight < 1.0f ? Mix( now, place, weight ) : place };

                mWorld.SetActorWorldPose( actor->Get(), position, rotation, scale );
            } );
        }

        for ( const auto &[section, run]: mInner ) {
            run->EvaluateAttached( values, time );
        }
    }

}// namespace mikoto::sequencer
