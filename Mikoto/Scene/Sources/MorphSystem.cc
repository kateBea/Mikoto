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
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Animation/AnimationWorld.hh>

#include <Audio/AudioSource.hh>
#include <Audio/Waveform.hh>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Graphics/Core/MeshRenderData.hh>

#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Systems/MorphSystem.hh>
#include <Scene/World.hh>

#include <Threading/TaskService.hh>

namespace mikoto::scene {

    using namespace core;

    // Short enough for single syllables.
    static constexpr f32 kOpeningsPerSecond{ 50.0f };

    // The quiet parts of a voice open the mouth a little further than they are loud.
    static constexpr f32 kOpeningPower{ 0.6f };

    // Lids fall faster than they rise.
    static constexpr f32 kClosingShare{ 0.35f };

    // The next blink comes after this much to as much more of the interval.
    static constexpr f32 kShortestWait{ 0.4f };
    static constexpr f32 kWaitRange{ 1.2f };

    static auto GetTargets( const entt::registry &registry, const entt::entity entity ) -> const graphics::MorphTargets * {
        const auto *mesh{ registry.try_get<MeshComponent>( entity ) };
        const auto *node{ mesh != nullptr && mesh->HasMesh() ? mesh->GetMesh() : nullptr };
        return node != nullptr && node->GetRenderData() ? node->GetRenderData()->GetMorphTargets() : nullptr;
    }

    // Calls @p visit with every mesh that has morph targets, at the actor and below. Another component of the kind speaks
    // for its own.
    template<typename Visitor>
    static auto VisitMeshes( const World &world, const Actor &actor, const Visitor &visit, const bool isFirst = true ) -> void {
        if ( !isFirst && actor.HasComponent<MorphTargetsComponent>() ) {
            return;
        }

        if ( const auto *targets{ GetTargets( world.GetRegistry(), actor.Get() ) } ) {
            visit( actor.Get(), *targets );
        }

        for ( const auto child: actor.GetComponent<RelationComponent>().GetChildren() ) {
            if ( const auto *below{ world.FindByID( child ) } ) {
                VisitMeshes( world, *below, visit, false );
            }
        }
    }

    static auto GetLarger( const f32 first, const f32 second ) -> f32 {
        return glm::abs( second ) > glm::abs( first ) ? second : first;
    }

    // Nothing to do with security: eyes of two characters just shouldn't blink together.
    static auto GetRandom( u32 &state ) -> f32 {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<f32>( state ) / 4294967296.0f;
    }

    static auto ReadSpeech( const filesystem::Path &path ) -> eastl::vector<f32> {
        // Once for its length, and once in pieces of the same time.
        const auto whole{ audio::ReadWaveform( path, 1 ) };
        const auto pieces{ static_cast<u32>( glm::ceil( whole.mSeconds * kOpeningsPerSecond ) ) };
        const auto waveform{ audio::ReadWaveform( path, glm::max( pieces, 1u ) ) };
        eastl::vector<f32> openings{};

        for ( const auto &range: waveform.mRanges ) {
            const auto loudness{ waveform.mPeak > 0.0f ? ( range.y - range.x ) / ( 2.0f * waveform.mPeak ) : 0.0f };
            openings.push_back( glm::pow( glm::clamp( loudness, 0.0f, 1.0f ), kOpeningPower ) );
        }

        return openings;
    }

    auto MorphSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    auto MorphSystem::GetNames( const World &world, const Actor &actor ) -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> names{};
        ankerl::unordered_dense::set<eastl::string> known{};

        VisitMeshes( world, actor, [&]( entt::entity, const graphics::MorphTargets &targets ) {
            for ( const auto &name: targets.GetNames() ) {
                if ( known.insert( name ).second ) {
                    names.push_back( name );
                }
            }
        } );

        return names;
    }

    auto MorphSystem::GetModelWeight( const World &world, const Actor &actor, const eastl::string_view name ) -> f32 {
        f32 weight{};

        VisitMeshes( world, actor, [&]( entt::entity, const graphics::MorphTargets &targets ) {
            if ( const auto target{ targets.Find( name ) }; target >= 0 ) {
                weight = GetLarger( weight, targets.GetWeights()[static_cast<usize>( target )] );
            }
        } );

        return weight;
    }

    auto MorphSystem::OnClear( World & ) -> void {
        mFaces.clear();
        mShown.clear();
        mShownBefore.clear();
    }

    auto MorphSystem::OnStateChanged( World &, const WorldState, const WorldState next ) -> void {
        // Every start of the game blinks anew, and after it the eyes are open.
        if ( next == WorldState::eIdle ) {
            mFaces.clear();
        }
    }

    auto MorphSystem::FollowMeshes( const World &world, const Actor &actor, Face &face ) -> void {
        // A mesh may also arrive later than its actor does.
        static constexpr u64 kFramesBetween{ 30 };

        if ( face.mHierarchy == world.GetHierarchyRevision() && mFrame % kFramesBetween != 0 ) {
            return;
        }

        face.mHierarchy = world.GetHierarchyRevision();
        face.mMeshes.clear();
        VisitMeshes( world, actor, [&face]( const entt::entity mesh, const graphics::MorphTargets & ) { face.mMeshes.push_back( mesh ); } );

        const bool isBlinking{ actor.HasComponent<BlinkComponent>() };
        const bool isSpeaking{ actor.HasComponent<LipSyncComponent>() };

        if ( isBlinking || isSpeaking ) {
            const auto names{ GetNames( world, actor ) };
            face.mBlinkTargets = FindBlinkTargets( { names.data(), names.size() } );
            face.mMouthTargets = FindMouthTargets( { names.data(), names.size() } );
        }
    }

    auto MorphSystem::MoveEyes( const BlinkComponent &component, Blink &blink, const f32 seconds ) const -> f32 {
        const auto wait{ [&] { return component.mInterval * ( kShortestWait + kWaitRange * GetRandom( blink.mRandom ) ); } };

        if ( blink.mTime < 0.0f ) {
            blink.mWait -= seconds;

            if ( blink.mWait > 0.0f ) {
                return 0.0f;
            }

            blink.mTime = 0.0f;
        }
        else {
            blink.mTime += seconds;
        }

        const auto share{ blink.mTime / component.mDuration };

        if ( share >= 1.0f ) {
            blink.mTime = -1.0f;
            blink.mWait = wait();
            return 0.0f;
        }

        const auto closed{ share < kClosingShare ? share / kClosingShare : 1.0f - ( share - kClosingShare ) / ( 1.0f - kClosingShare ) };
        return component.mAmount * glm::smoothstep( 0.0f, 1.0f, closed );
    }

    auto MorphSystem::GetSpeech( const eastl::string &path ) -> const Speech & {
        auto &speech{ mSpeeches[path] };

        if ( speech == nullptr ) {
            speech = eastl::make_shared<Speech>();

            auto read{ [speech, path] {
                try {
                    speech->mOpenings = ReadSpeech( filesystem::Path{ path } );
                    speech->mPerSecond = kOpeningsPerSecond;
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_WARN( "No mouth can follow '{}': {}", path, error.what() );
                }

                speech->mIsReady.store( true, std::memory_order_release );
            } };

            if ( auto *tasks{ threading::TaskService::GetPtr() } ) {
                tasks->ExecuteWorkerTask( eastl::move( read ) );
            }
            else {
                read();
            }
        }

        return *speech;
    }

    auto MorphSystem::MoveMouth( const World &world, const Actor &actor, const LipSyncComponent &component, Face &face, const f32 seconds ) -> f32 {
        // Its own voice, the one it was told of, or the first below it.
        const auto find{ [&]( auto &&self, const Actor &candidate ) -> const AudioVoice * {
            if ( const auto *voice{ world.GetRegistry().try_get<AudioVoice>( candidate.Get() ) } ) {
                return voice;
            }

            for ( const auto child: candidate.GetComponent<RelationComponent>().GetChildren() ) {
                const auto *below{ world.FindByID( child ) };

                if ( const auto *voice{ below != nullptr ? self( self, *below ) : nullptr } ) {
                    return voice;
                }
            }

            return nullptr;
        } };

        const auto *speaker{ component.mSource != 0 ? world.FindByID( component.mSource ) : &actor };
        const auto *voice{ speaker != nullptr ? find( find, *speaker ) : nullptr };
        const auto source{ voice != nullptr ? voice->GetSource() : audio::AudioSourceHandle{} };
        f32 opening{};

        if ( source && source->IsPlaying() ) {
            const auto &speech{ GetSpeech( eastl::string{ source->GetPath().GetC_Str() } ) };

            if ( speech.mIsReady.load( std::memory_order_acquire ) && !speech.mOpenings.empty() ) {
                const auto place{ static_cast<usize>( glm::max( source->GetCurrentProgress(), 0.0f ) * speech.mPerSecond ) };
                opening = speech.mOpenings[eastl::min( place, speech.mOpenings.size() - 1 )];
            }
        }

        // The same way for any frame rate.
        const auto share{ component.mSmoothing > 0.0f ? 1.0f - glm::exp( -seconds / component.mSmoothing ) : 1.0f };
        face.mMouth += ( opening - face.mMouth ) * share;
        return glm::clamp( face.mMouth * component.mAmount, 0.0f, 1.0f );
    }

    auto MorphSystem::Show( World &world, const Actor &actor, const Face &face, const eastl::span<const Request> requests ) -> void {
        auto &registry{ world.GetRegistry() };
        const auto &component{ actor.GetComponent<MorphTargetsComponent>() };
        u64 animatorID{ actor.HasComponent<AnimatorComponent>() ? actor.GetComponent<AnimatorComponent>().GetAnimatorID() : 0 };

        for ( const auto mesh: face.mMeshes ) {
            const auto *skin{ animatorID == 0 && registry.valid( mesh ) ? registry.try_get<SkinnedMeshRenderer>( mesh ) : nullptr };
            animatorID = skin != nullptr ? skin->GetAnimatorID() : animatorID;
        }

        const auto *animator{ world.GetAnimation().Find( animatorID ) };
        eastl::vector<f32> weights{};
        eastl::vector<ubyte> isSet{};

        for ( const auto mesh: face.mMeshes ) {
            const auto *targets{ registry.valid( mesh ) ? GetTargets( registry, mesh ) : nullptr };

            if ( targets == nullptr ) {
                continue;
            }

            const auto defaults{ targets->GetWeights() };
            weights.assign( defaults.begin(), defaults.end() );
            isSet.assign( weights.size(), ubyte{} );

            for ( const auto &weight: component.GetWeights() ) {
                if ( const auto target{ targets->Find( weight.mName ) }; target >= 0 ) {
                    weights[static_cast<usize>( target )] = weight.mValue;
                    isSet[static_cast<usize>( target )] = 1;
                }
            }

            if ( animator != nullptr ) {
                for ( const auto &[name, value]: animator->GetOutput().mCurves ) {
                    if ( const auto target{ targets->Find( name ) }; target >= 0 ) {
                        auto &weight{ weights[static_cast<usize>( target )] };
                        weight = isSet[static_cast<usize>( target )] != 0 ? GetLarger( weight, value ) : value;
                    }
                }
            }

            for ( const auto &request: requests ) {
                for ( const auto &name: request.mTargets ) {
                    if ( const auto target{ targets->Find( name ) }; target >= 0 ) {
                        auto &weight{ weights[static_cast<usize>( target )] };
                        weight = GetLarger( weight, request.mValue );
                    }
                }
            }

            mShown.push_back( mesh );
            auto *shown{ registry.try_get<MorphedMeshComponent>( mesh ) };

            if ( shown != nullptr && shown->mRevision != 0 && shown->mWeights == weights ) {
                continue;
            }

            f32 reach{};

            for ( usize target{}; target < weights.size(); ++target ) {
                reach += glm::abs( weights[target] ) * targets->GetReaches()[target];
            }

            registry.emplace_or_replace<MorphedMeshComponent>( mesh, MorphedMeshComponent{
                .mWeights = weights,
                .mReach = reach,
                .mRevision = ( shown != nullptr ? shown->mRevision : 0 ) + 1,
            } );
        }
    }

    // Meshes that nobody speaks for any more go back to their own shape.
    auto MorphSystem::ForgetMeshes( World &world ) -> void {
        auto &registry{ world.GetRegistry() };
        eastl::sort( mShown.begin(), mShown.end() );

        for ( const auto mesh: mShownBefore ) {
            if ( registry.valid( mesh ) && !eastl::binary_search( mShown.begin(), mShown.end(), mesh ) ) {
                registry.remove<MorphedMeshComponent>( mesh );
            }
        }

        eastl::swap( mShown, mShownBefore );
        mShown.clear();
    }

    auto MorphSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        const bool isPlaying{ frame.mState == WorldState::ePlaying };
        const auto seconds{ frame.mTime.mDelta };
        ++mFrame;

        for ( const auto [entity, component, tag]: world.GetRegistry().view<MorphTargetsComponent, TagComponent>().each() ) {
            const auto *actor{ tag.IsActive() ? world.FindByID( tag.GetGuid() ) : nullptr };

            if ( actor == nullptr ) {
                continue;
            }

            auto &face{ mFaces[entity] };

            if ( face.mLastSeen == 0 ) {
                // Eyes open at the start, and the first blink somewhere within an interval.
                face.mBlink.mRandom = static_cast<u32>( tag.GetGuid() ) * 2654435769u | 1u;
                ( void )GetRandom( face.mBlink.mRandom );
                face.mBlink.mWait = actor->HasComponent<BlinkComponent>() ? actor->GetComponent<BlinkComponent>().mInterval * GetRandom( face.mBlink.mRandom ) : 0.0f;
            }

            face.mLastSeen = mFrame;
            FollowMeshes( world, *actor, face );

            eastl::fixed_vector<Request, 2> requests{};

            if ( isPlaying && actor->HasComponent<BlinkComponent>() ) {
                const auto &blink{ actor->GetComponent<BlinkComponent>() };
                requests.push_back( {
                    .mTargets = blink.mTargets.empty() ? face.mBlinkTargets : blink.mTargets,
                    .mValue = MoveEyes( blink, face.mBlink, seconds ),
                } );
            }

            if ( isPlaying && actor->HasComponent<LipSyncComponent>() ) {
                const auto &mouth{ actor->GetComponent<LipSyncComponent>() };
                requests.push_back( {
                    .mTargets = mouth.mTargets.empty() ? face.mMouthTargets : mouth.mTargets,
                    .mValue = MoveMouth( world, *actor, mouth, face, seconds ),
                } );
            }

            Show( world, *actor, face, { requests.data(), requests.size() } );
        }

        ForgetMeshes( world );
        std::erase_if( mFaces, [this]( const auto &face ) { return face.second.mLastSeen != mFrame; } );
    }
}// namespace mikoto::scene
