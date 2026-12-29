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

#include <ankerl/unordered_dense.h>

#include <EASTL/fixed_vector.h>
#include <EASTL/unique_ptr.h>

#include <entt/entt.hpp>

#include <Audio/AudioService.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Components/TextureCapture.hh>
#include <Scene/Systems/ProbeVolumeSystem.hh>
#include <Scene/Systems/ReflectionProbeSystem.hh>
#include <Scene/Systems/SmokeSystem.hh>
#include <Scene/Systems/WeatherSystem.hh>
#include <Particles/Particles.hh>

#include <Scene/Systems/CameraShakeSystem.hh>
#include <Scene/Systems/AnimatorSystem.hh>
#include <Scene/Systems/SpringArmSystem.hh>
#include <Scene/Systems/SceneSystems.hh>
#include <Scene/Systems/DestructibleSystem.hh>
#include <Scene/Systems/TextMeshSystem.hh>
#include <Scene/World.hh>
#include <Sequencer/SequencePlayerSystem.hh>

#include <MediaPlayer/Video/VideoWorldSystem.hh>

namespace mikoto::scene {

    // Registry names; the owning module's prefix keeps them unique.
    static constexpr eastl::string_view kPartitionSystemName{ "Scene.Partition" };
    static constexpr eastl::string_view kAnimationSystemName{ "Scene.Animation" };
    static constexpr eastl::string_view kWindSystemName{ "Scene.Wind" };
    static constexpr eastl::string_view kAudioSystemName{ "Scene.Audio" };
    static constexpr eastl::string_view kWaterSystemName{ "Scene.Water" };
    static constexpr eastl::string_view kGroomSystemName{ "Scene.Grooms" };
    static constexpr eastl::string_view kCaptureSystemName{ "Scene.Captures" };
    static constexpr eastl::string_view kReflectionProbeSystemName{ "Scene.ReflectionProbes" };
    static constexpr eastl::string_view kProbeVolumeSystemName{ "Scene.ProbeVolumes" };
    static constexpr eastl::string_view kSmokeSystemName{ "Scene.Smoke" };
    static constexpr eastl::string_view kWeatherSystemName{ "Scene.Weather" };
    static constexpr eastl::string_view kAnimatorSystemName{ "Scene.Animators" };
    static constexpr eastl::string_view kSpringArmSystemName{ "Scene.SpringArms" };
    static constexpr eastl::string_view kCameraShakeSystemName{ "Scene.CameraShakes" };
    static constexpr eastl::string_view kTextMeshSystemName{ "Scene.TextMeshes" };
    static constexpr eastl::string_view kDestructibleSystemName{ "Scene.Destructibles" };

    // Captures resolved without a heap allocation in the common case.
    static constexpr core::usize kInlineCaptureViews{ 4 };

    // =================================================
    // WorldPartitionSystem
    // =================================================

    auto WorldPartitionSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eScripts;
    }

    auto WorldPartitionSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &partition{ frame.mWorld.GetPartition() };

        if ( frame.mState == WorldState::ePlaying && partition.IsBuilt() ) {
            partition.Update( frame.mWorld, WorldPartition::GetSources( frame.mWorld ) );
        }
    }

    auto WorldPartitionSystem::OnClear( World &world ) -> void {
        world.GetPartition().Clear();
    }

    auto WorldPartitionSystem::OnStateChanged( World &world, WorldState previous, WorldState next ) -> void {
        auto &partition{ world.GetPartition() };

        if ( next == WorldState::ePlaying && previous != WorldState::ePlaying && world.GetPartitionSettings().mEnabled ) {
            partition.Build( world, WorldPartition::GetSources( world ) );
        }
        else if ( next == WorldState::eIdle ) {
            partition.Clear();
        }
    }

    // =================================================
    // AnimationWorldSystem
    // =================================================

    auto AnimationWorldSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    auto AnimationWorldSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        // Sprite animations and placed decals' flipbooks step during Play only, in scaled time; so do
        // spawned decals' lifetimes. Their sheets and assets follow the components in every state.
        auto &registry{ frame.mWorld.GetRegistry() };
        const auto step{ frame.mState == WorldState::ePlaying ? frame.mTime.mDelta : 0.0f };

        for ( auto [handle, sprite, tag]: registry.view<SpriteRendererComponent, TagComponent>().each() ) {
            registry.get_or_emplace<SpriteSheetSlot>( handle ).Follow( sprite.mSource );

            // A sprite that just appeared, loaded or spawned, starts at its default animation.
            if ( !registry.all_of<SpritePlayback>( handle ) ) {
                registry.emplace<SpritePlayback>( handle ).Reset( sprite );
            }

            registry.get<SpritePlayback>( handle ).Advance( tag.IsActive() ? step : 0.0f );
        }

        for ( auto [handle, tilemap]: registry.view<TilemapComponent>().each() ) {
            registry.get_or_emplace<TilemapSheetSlot>( handle ).Follow( tilemap.mSource );
        }

        for ( auto [handle, decal, tag]: registry.view<DecalComponent, TagComponent>().each() ) {
            auto &playback{ registry.get_or_emplace<DecalPlayback>( handle ) };
            playback.Follow( decal );
            playback.mTime += tag.IsActive() ? step : 0.0f;
        }

        if ( FindDecalPool( frame.mWorld ) ) {
            GetDecalPool( frame.mWorld ).Advance( step );
        }
    }

    auto AnimationWorldSystem::OnStateChanged( World &world, WorldState previous, WorldState next ) -> void {
        auto &registry{ world.GetRegistry() };

        if ( previous == next ) {
            return;
        }

        // Every sprite starts Play, and leaves it, at its default animation's start.
        for ( auto [handle, sprite]: registry.view<SpriteRendererComponent>().each() ) {
            registry.get_or_emplace<SpritePlayback>( handle ).Reset( sprite );
        }

        // Decals spawned during Play do not outlive it, and placed ones' flipbooks start over.
        if ( FindDecalPool( world ) ) {
            GetDecalPool( world ).Clear();
        }

        for ( auto [handle, playback]: registry.view<DecalPlayback>().each() ) {
            playback.mTime = 0.0f;
        }
    }

    // =================================================
    // WindSystem
    // =================================================

    auto WindSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    auto WindSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &wind{ frame.mWorld.GetWind() };
        wind.SetAreas( CollectWindAreas( frame.mWorld.GetRegistry() ) );

        // Wind time follows simulation time, which holds still while the world is idle.
        const bool running{ frame.mState != WorldState::eIdle };
        wind.Advance( static_cast<core::f32>( frame.mTime.mSimulationTime ), running ? frame.mTime.mDelta : 0.0f );
    }

    auto WindSystem::OnClear( World &world ) -> void {
        world.GetWind().Clear();
    }

    // =================================================
    // AudioSystem
    // =================================================

    auto AudioSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eSimulation;
    }

    auto AudioSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto *service{ audio::AudioService::GetPtr() };

        if ( !service ) {
            return;
        }

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };
        auto *device{ service->GetDevice() };
        const auto delta{ frame.mTime.mDelta };

        const auto mixerOf{ [&]( core::u64 ownerID ) {
            auto *owner{ world.FindByID( ownerID ) };
            return owner && owner->HasComponent<AudioMixerComponent>() ? owner->GetOrEmplace<AudioMixerBuses>().GetMixer( device ) : nullptr;
        } };

        auto mixers{ registry.view<AudioMixerComponent, TagComponent>() };
        auto groups{ registry.view<AudioMixerGroupComponent, TagComponent>() };

        // Mixer volumes, then every group's settings, then group routing, so a route
        // never targets a group that has not been updated this frame.
        for ( auto [handle, component, tag]: mixers.each() ) {
            if ( auto *mixer{ registry.get_or_emplace<AudioMixerBuses>( handle ).GetMixer( device ) } ) {
                mixer->SetVolume( component.GetVolume(), component.IsMuted() || !tag.IsActive() );
                mixer->BeginUpdate();
            }
        }

        for ( auto [handle, group, tag]: groups.each() ) {
            if ( auto *mixer{ mixerOf( group.mMixerID ) } ) {
                // A failed bus allocation falls back to the device when sources are routed below.
                ( void )mixer->UpdateGroup( tag.GetGuid(), group.mVolume, group.mMuted || !tag.IsActive() );
            }
        }

        for ( auto [handle, group, tag]: groups.each() ) {
            if ( auto *mixer{ mixerOf( group.mMixerID ) } ) {
                if ( !mixer->RouteGroup( tag.GetGuid(), group.mOutputID ) ) {
                    mixer->RouteGroup( tag.GetGuid(), 0 );
                }
            }
        }

        for ( auto [handle, component, tag]: mixers.each() ) {
            if ( auto *mixer{ registry.get_or_emplace<AudioMixerBuses>( handle ).GetMixer( device ) } ) {
                mixer->EndUpdate();
            }
        }

        // Sounds go on, unheard, and are where they should be when the focus returns.
        const bool isHeard{ world.HasFocus() };

        if ( !isHeard ) {
            registry.clear<AudioListenerSlot>();

            if ( !mMuted && device && device->IsInitialized() ) {
                mMuted = eastl::make_shared<audio::AudioMixer>( device );
                mMuted->Initialize();
                mMuted->SetVolume( 0.0f, true );
            }
        }

        for ( auto [entity, transform, listenerComponent, tag]: registry.view<TransformComponent, AudioListenerComponent, TagComponent>().each() ) {
            if ( !isHeard ) {
                break;
            }

            const auto pose{ listenerComponent.GetListeningPose( transform.GetWorldTransform(), world.GetOrigin() ) };
            auto *listener{ registry.get_or_emplace<AudioListenerSlot>( entity, pose.mPosition ).GetListener() };

            if ( !listener ) {
                continue;
            }

            const bool active{ listenerComponent.IsEnabled() && tag.IsActive() };

            // Movement gives a listener its velocity; one with a pose of its own brings it along.
            if ( listenerComponent.FollowsTransform() ) {
                listener->UpdatePosition( pose.mPosition, active ? delta : 0.0f );
            }
            else {
                listener->SetPosition( pose.mPosition );
                listener->SetVelocity( pose.mVelocity );
            }

            listener->SetOrientation( pose.mForward.x, pose.mForward.y, pose.mForward.z, pose.mUp.x, pose.mUp.y, pose.mUp.z );
            listener->SetEnabled( active );
        }

        // Soloed itself, or a group or mixer it goes through is.
        const auto isInSolo{ [&]( const core::u64 sourceID, core::u64 outputID ) {
            if ( !service->HasSolo() || service->IsSoloed( sourceID ) ) {
                return true;
            }

            // Groups can't form a loop, but a file might say so.
            for ( core::usize depth{}; outputID != 0 && depth <= groups.size_hint(); ++depth ) {
                if ( service->IsSoloed( outputID ) ) {
                    return true;
                }

                const auto *output{ world.FindByID( outputID ) };

                if ( !output || !output->HasComponent<AudioMixerGroupComponent>() ) {
                    return false;
                }

                const auto &group{ output->GetComponent<AudioMixerGroupComponent>() };
                outputID = group.mOutputID != 0 ? group.mOutputID : group.mMixerID;
            }

            return false;
        } };

        for ( auto [entity, transform, sourceComponent, tag]: registry.view<TransformComponent, AudioSourceComponent, TagComponent>().each() ) {
            auto &voice{ registry.get_or_emplace<AudioVoice>( entity ) };
            auto source{ voice.Follow( sourceComponent ) };

            if ( source.IsEmpty() ) {
                continue;
            }

            // A source routes to a mixer group, which names its mixer, or to a mixer directly.
            auto *output{ world.FindByID( sourceComponent.mOutputID ) };
            core::u64 groupID{};

            if ( output && output->HasComponent<AudioMixerGroupComponent>() ) {
                groupID = output->GetComponent<TagComponent>().GetGuid();
                output = world.FindByID( output->GetComponent<AudioMixerGroupComponent>().mMixerID );
            }

            auto *mixer{ output && output->HasComponent<AudioMixerComponent>() ? output->GetOrEmplace<AudioMixerBuses>().GetMixer( device ) : nullptr };

            if ( !isHeard ) {
                mixer = mMuted.get();
                groupID = 0;
            }

            source->SetSilenced( !isInSolo( tag.GetGuid(), sourceComponent.mOutputID ) );

            if ( !source->SetOutput( mixer, mixer ? groupID : 0 ) ) {
                source->SetOutput( nullptr );
            }

            const bool active{ tag.IsActive() };
            source->UpdatePosition( core::float3{ transform.GetWorldTransform()[3] }, active ? delta : 0.0f );

            if ( !active ) {
                source->Stop();
            }

            // Last, when it is in its place and goes to its output.
            voice.SetRunning( active && sourceComponent.mPlaysOnStart && frame.mState != WorldState::eIdle );
        }
    }

    // =================================================
    // WaterSystem
    // =================================================

    auto WaterSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eSimulation;
    }

    auto WaterSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        for ( auto [entity, water, tag]: frame.mWorld.GetRegistry().view<WaterSimulationComponent, TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                water.Update( frame.mTime.mDelta );
            }
        }

        UpdateRivers( frame.mWorld );
        UpdateDryAreas( frame.mWorld );
    }

    // =================================================
    // GroomSystem
    // =================================================

    auto GroomSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eSimulation;
    }

    auto GroomSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();
        auto &registry{ frame.mWorld.GetRegistry() };

        for ( auto [entity, groom, tag]: registry.view<GroomComponent, TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                registry.get_or_emplace<GroomStrands>( entity ).Follow( groom, registry.try_get<MeshComponent>( entity ) );
            }
        }
    }

    // =================================================
    // CaptureSystem
    // =================================================

    auto CaptureSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::ePublish;
    }

    auto CaptureSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };
        auto captures{ registry.view<TextureRenderComponent, TagComponent>() };

        if ( captures.begin() == captures.end() ) {
            return;
        }

        struct CaptureView {
            entt::entity mEntity{};
            const TextureRenderComponent *mComponent{};
            const CameraComponent *mCamera{};
            core::float4x4 mCameraWorld{};
        };

        eastl::fixed_vector<CaptureView, kInlineCaptureViews> views{};

        for ( auto [entity, component, tag]: captures.each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            auto *cameraEntity{ component.GetCameraEntityID() ? world.FindByID( component.GetCameraEntityID() ) : nullptr };

            // Without its camera an actor shows its own material again.
            if ( !cameraEntity || !cameraEntity->HasComponent<CameraComponent>() || !cameraEntity->GetComponent<CameraComponent>().HasCamera() ) {
                registry.remove<TextureCapture>( entity );
                continue;
            }

            if ( !cameraEntity->GetComponent<TagComponent>().IsActive() ) {
                continue;
            }

            const auto &camera{ cameraEntity->GetComponent<CameraComponent>() };
            registry.get_or_emplace<TextureCapture>( entity );

            views.push_back( CaptureView{
                .mEntity = entity,
                .mComponent = &component,
                .mCamera = &camera,
                .mCameraWorld = cameraEntity->GetComponent<TransformComponent>().GetWorldTransform(),
            } );
        }

        // Every screen exists before the first view renders, so all of them show the same ones.
        for ( const auto &view: views ) {
            registry.get<TextureCapture>( view.mEntity ).Update( world, *view.mComponent, *view.mCamera, view.mCameraWorld, frame.mTime.mDelta );
        }
    }

    // =================================================
    // Registration
    // =================================================

    auto RegisterSceneSystems() -> void {
        WorldSystemRegistry::Register( kPartitionSystemName, [] { return eastl::make_unique<WorldPartitionSystem>(); } );
        WorldSystemRegistry::Register( kAnimationSystemName, [] { return eastl::make_unique<AnimationWorldSystem>(); } );
        WorldSystemRegistry::Register( kWindSystemName, [] { return eastl::make_unique<WindSystem>(); } );
        // Before the animators, which the clips and goals of a sequence reach in the same frame.
        sequencer::SequencePlayerSystem::Register();
        particles::RegisterParticles();
        WorldSystemRegistry::Register( kAudioSystemName, [] { return eastl::make_unique<AudioSystem>(); } );
        WorldSystemRegistry::Register( kWaterSystemName, [] { return eastl::make_unique<WaterSystem>(); } );
        WorldSystemRegistry::Register( kGroomSystemName, [] { return eastl::make_unique<GroomSystem>(); } );
        WorldSystemRegistry::Register( kCaptureSystemName, [] { return eastl::make_unique<CaptureSystem>(); } );
        WorldSystemRegistry::Register( kReflectionProbeSystemName, [] { return eastl::make_unique<ReflectionProbeSystem>(); } );
        WorldSystemRegistry::Register( kProbeVolumeSystemName, [] { return eastl::make_unique<ProbeVolumeSystem>(); } );
        WorldSystemRegistry::Register( kSmokeSystemName, [] { return eastl::make_unique<SmokeSystem>(); } );
        WorldSystemRegistry::Register( kWeatherSystemName, [] { return eastl::make_unique<WeatherSystem>(); } );
        WorldSystemRegistry::Register( kAnimatorSystemName, [] { return eastl::make_unique<AnimatorSystem>(); } );
        WorldSystemRegistry::Register( kSpringArmSystemName, [] { return eastl::make_unique<SpringArmSystem>(); } );
        // After the spring arms: shakes fade with the distance from the camera they placed.
        WorldSystemRegistry::Register( kCameraShakeSystemName, [] { return eastl::make_unique<CameraShakeSystem>(); } );
        WorldSystemRegistry::Register( kTextMeshSystemName, [] { return eastl::make_unique<TextMeshSystem>(); } );
        WorldSystemRegistry::Register( kDestructibleSystemName, [] { return eastl::make_unique<DestructibleSystem>(); } );
        mediaplayer::VideoWorldSystem::Register();
    }

    auto UnregisterSceneSystems() -> void {
        for ( const auto name: { kPartitionSystemName, kAnimationSystemName, kAnimatorSystemName, kWindSystemName, kAudioSystemName, kWaterSystemName, kGroomSystemName, kCaptureSystemName, kReflectionProbeSystemName, kProbeVolumeSystemName, kSmokeSystemName, kWeatherSystemName, kSpringArmSystemName, kCameraShakeSystemName, kTextMeshSystemName, kDestructibleSystemName } ) {
            WorldSystemRegistry::Unregister( name );
        }

        sequencer::SequencePlayerSystem::Unregister();
        particles::UnregisterParticles();
        mediaplayer::VideoWorldSystem::Unregister();
    }
}// namespace mikoto::scene
