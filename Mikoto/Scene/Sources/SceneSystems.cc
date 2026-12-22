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
#include <Scene/Systems/ReflectionProbeSystem.hh>
#include <Scene/Systems/CameraShakeSystem.hh>
#include <Scene/Systems/SpringArmSystem.hh>
#include <Scene/Systems/SceneSystems.hh>
#include <Scene/World.hh>

#include <MediaPlayer/Video/VideoWorldSystem.hh>

namespace mikoto::scene {

    // Registry names; the owning module's prefix keeps them unique.
    static constexpr eastl::string_view kPartitionSystemName{ "Scene.Partition" };
    static constexpr eastl::string_view kAnimationSystemName{ "Scene.Animation" };
    static constexpr eastl::string_view kWindSystemName{ "Scene.Wind" };
    static constexpr eastl::string_view kParticleSystemName{ "Scene.Particles" };
    static constexpr eastl::string_view kAudioSystemName{ "Scene.Audio" };
    static constexpr eastl::string_view kWaterSystemName{ "Scene.Water" };
    static constexpr eastl::string_view kCaptureSystemName{ "Scene.Captures" };
    static constexpr eastl::string_view kReflectionProbeSystemName{ "Scene.ReflectionProbes" };
    static constexpr eastl::string_view kSpringArmSystemName{ "Scene.SpringArms" };
    static constexpr eastl::string_view kCameraShakeSystemName{ "Scene.CameraShakes" };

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

        UpdateKeyframes( frame );
        frame.mWorld.GetAnimation().Update( frame.mTime.mDelta );

        // Sprite animations step during Play only, in scaled time; so do spawned decals' lifetimes.
        if ( frame.mState == WorldState::ePlaying ) {
            for ( auto [handle, sprite, tag]: frame.mWorld.GetRegistry().view<SpriteRendererComponent, TagComponent>().each() ) {
                if ( tag.IsActive() ) {
                    sprite.Advance( frame.mTime.mDelta );
                }
            }

            if ( FindDecalPool( frame.mWorld ) ) {
                GetDecalPool( frame.mWorld ).Advance( frame.mTime.mDelta );
            }

            // Placed decals' flipbooks play from the start of Play.
            for ( auto [handle, decal, tag]: frame.mWorld.GetRegistry().view<DecalComponent, TagComponent>().each() ) {
                if ( tag.IsActive() ) {
                    decal.mAnimationTime += frame.mTime.mDelta;
                }
            }
        }
    }

    auto AnimationWorldSystem::OnClear( World &world ) -> void {
        world.GetAnimation().Clear();
    }

    auto AnimationWorldSystem::UpdateKeyframes( WorldFrame &frame ) -> void {
        auto &world{ frame.mWorld };
        const bool playing{ frame.mState == WorldState::ePlaying };
        const bool idle{ frame.mState == WorldState::eIdle };

        for ( auto [handle, animation, tag]: world.GetRegistry().view<KeyframeAnimationComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() || !( playing || ( idle && animation.IsPreviewing() ) ) ) {
                continue;
            }

            if ( auto *entity{ world.FindByHandle( handle ) } ) {
                animation.Update( *entity, frame.mTime.mDelta );
            }
        }
    }

    auto AnimationWorldSystem::OnStateChanged( World &world, WorldState previous, WorldState next ) -> void {
        auto &registry{ world.GetRegistry() };

        // Restore previewed properties before the world is hidden or cloned for Play.
        if ( next == WorldState::eIdle ) {
            for ( auto [handle, animation]: registry.view<KeyframeAnimationComponent>().each() ) {
                if ( animation.IsPreviewing() ) {
                    if ( auto *entity{ world.FindByHandle( handle ) } ) {
                        animation.Stop( *entity );
                    }
                }
            }
        }

        if ( previous == next ) {
            return;
        }

        // Every sprite starts Play, and leaves it, at its default animation's start.
        for ( auto [handle, sprite]: registry.view<SpriteRendererComponent>().each() ) {
            sprite.ResetAnimation();
        }

        // Decals spawned during Play do not outlive it, and placed ones' flipbooks start over.
        if ( FindDecalPool( world ) ) {
            GetDecalPool( world ).Clear();
        }

        for ( auto [handle, decal]: registry.view<DecalComponent>().each() ) {
            decal.mAnimationTime = 0.0f;
        }

        for ( auto [handle, animation]: registry.view<KeyframeAnimationComponent>().each() ) {
            if ( auto *entity{ world.FindByHandle( handle ) } ) {
                animation.Stop( *entity );

                if ( next == WorldState::ePlaying && animation.mClip.mPlayOnStart ) {
                    animation.Play( *entity, false );
                }
            }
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
    // ParticleSystem
    // =================================================

    auto ParticleSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eSimulation;
    }

    auto ParticleSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame.mState == WorldState::eIdle ) {
            return;
        }

        // Script and animation transforms were published before this phase. Simulated bodies
        // still show last update's pose: their step is running alongside this phase.
        for ( auto [entity, simulator, transform, tag]:
            frame.mWorld.GetRegistry().view<ParticleSimulatorComponent, TransformComponent, TagComponent>().each() ) {
            if ( tag.IsActive() ) {
                simulator.Update( frame.mTime.mDelta, transform.GetWorldTransform(), tag.GetGuid() );
            }
        }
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
            return owner && owner->HasComponent<AudioMixerComponent>() ? owner->GetComponent<AudioMixerComponent>().GetMixer( device ) : nullptr;
        } };

        auto mixers{ registry.view<AudioMixerComponent, TagComponent>() };
        auto groups{ registry.view<AudioMixerGroupComponent, TagComponent>() };

        // Mixer volumes, then every group's settings, then group routing, so a route
        // never targets a group that has not been updated this frame.
        for ( auto [handle, component, tag]: mixers.each() ) {
            if ( auto *mixer{ component.GetMixer( device ) } ) {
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
            if ( auto *mixer{ component.GetMixer( device ) } ) {
                mixer->EndUpdate();
            }
        }

        for ( auto [entity, transform, listenerComponent, tag]: registry.view<TransformComponent, AudioListenerComponent, TagComponent>().each() ) {
            if ( !listenerComponent.IsActive() ) {
                continue;
            }

            auto &listener{ listenerComponent.GetListener() };
            const auto &pose{ transform.GetWorldTransform() };
            const bool active{ listenerComponent.IsEnabled() && tag.IsActive() };

            // Listeners face -Z with +Y up.
            const core::float3 forward{ -core::float3{ pose[2] } };
            const core::float3 up{ core::float3{ pose[1] } };

            listener.UpdatePosition( core::float3{ pose[3] }, active ? delta : 0.0f );
            listener.SetOrientation( forward.x, forward.y, forward.z, up.x, up.y, up.z );
            listener.SetEnabled( active );
        }

        for ( auto [entity, transform, sourceComponent, tag]: registry.view<TransformComponent, AudioSourceComponent, TagComponent>().each() ) {
            audio::AudioSourceHandle source{ sourceComponent.GetSource() };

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

            auto *mixer{ output && output->HasComponent<AudioMixerComponent>() ? output->GetComponent<AudioMixerComponent>().GetMixer( device ) : nullptr };

            if ( !source->SetOutput( mixer, mixer ? groupID : 0 ) ) {
                source->SetOutput( nullptr );
            }

            const bool active{ tag.IsActive() };
            source->UpdatePosition( core::float3{ transform.GetWorldTransform()[3] }, active ? delta : 0.0f );

            if ( !active ) {
                source->Stop();
            }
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

        // Legacy pointer-only references are resolved once, then upgraded to entity IDs.
        ankerl::unordered_dense::map<const Camera *, entt::entity> cameras{};

        for ( const auto [entity, camera, transform, tag]: registry.view<CameraComponent, TransformComponent, TagComponent>().each() ) {
            if ( camera.HasCamera() ) {
                cameras.emplace( &camera.GetCamera(), entity );
            }
        }

        struct CaptureView {
            TextureRenderComponent *mCapture{};
            const CameraComponent *mCamera{};
            core::float4x4 mCameraWorld{};
            material::MaterialHandle mSource{};
        };

        eastl::fixed_vector<CaptureView, kInlineCaptureViews> views{};

        for ( auto [entity, capture, tag]: captures.each() ) {
            if ( !tag.IsActive() || ( !capture.GetCamera() && !capture.GetCameraEntityID() ) ) {
                continue;
            }

            auto *cameraEntity{ capture.GetCameraEntityID() ? world.FindByID( capture.GetCameraEntityID() ) : nullptr };

            if ( !capture.GetCameraEntityID() ) {
                const auto found{ cameras.find( capture.GetCamera() ) };
                cameraEntity = found == cameras.end() ? nullptr : world.FindByHandle( found->second );
            }

            if ( !cameraEntity || !cameraEntity->HasComponent<CameraComponent>() || !cameraEntity->GetComponent<CameraComponent>().HasCamera() ) {
                capture.SetCamera( nullptr );
                continue;
            }

            if ( !cameraEntity->GetComponent<TagComponent>().IsActive() ) {
                continue;
            }

            const auto &camera{ cameraEntity->GetComponent<CameraComponent>() };
            capture.SetCamera( &camera.GetCamera(), cameraEntity->GetComponent<TagComponent>().GetGuid() );

            const auto *material{ registry.try_get<MaterialComponent>( entity ) };
            const auto source{ material ? material->GetMaterial() : material::MaterialHandle{} };
            capture.PrepareMaterial( source );

            views.push_back( CaptureView{
                .mCapture = &capture,
                .mCamera = &camera,
                .mCameraWorld = cameraEntity->GetComponent<TransformComponent>().GetWorldTransform(),
                .mSource = source,
            } );
        }

        // Every capture's material identity exists before the first one renders, so
        // capture order and refresh rates cannot leak a temporary material to other views.
        for ( const auto &view: views ) {
            view.mCapture->Update( world, *view.mCamera, view.mCameraWorld, view.mSource, frame.mTime.mDelta );
        }
    }

    // =================================================
    // Registration
    // =================================================

    auto RegisterSceneSystems() -> void {
        WorldSystemRegistry::Register( kPartitionSystemName, [] { return eastl::make_unique<WorldPartitionSystem>(); } );
        WorldSystemRegistry::Register( kAnimationSystemName, [] { return eastl::make_unique<AnimationWorldSystem>(); } );
        WorldSystemRegistry::Register( kWindSystemName, [] { return eastl::make_unique<WindSystem>(); } );
        WorldSystemRegistry::Register( kParticleSystemName, [] { return eastl::make_unique<ParticleSystem>(); } );
        WorldSystemRegistry::Register( kAudioSystemName, [] { return eastl::make_unique<AudioSystem>(); } );
        WorldSystemRegistry::Register( kWaterSystemName, [] { return eastl::make_unique<WaterSystem>(); } );
        WorldSystemRegistry::Register( kCaptureSystemName, [] { return eastl::make_unique<CaptureSystem>(); } );
        WorldSystemRegistry::Register( kReflectionProbeSystemName, [] { return eastl::make_unique<ReflectionProbeSystem>(); } );
        WorldSystemRegistry::Register( kSpringArmSystemName, [] { return eastl::make_unique<SpringArmSystem>(); } );
        // After the spring arms: shakes fade with the distance from the camera they placed.
        WorldSystemRegistry::Register( kCameraShakeSystemName, [] { return eastl::make_unique<CameraShakeSystem>(); } );
        mediaplayer::VideoWorldSystem::Register();
    }

    auto UnregisterSceneSystems() -> void {
        for ( const auto name: { kPartitionSystemName, kAnimationSystemName, kWindSystemName, kParticleSystemName, kAudioSystemName, kWaterSystemName, kCaptureSystemName, kReflectionProbeSystemName, kSpringArmSystemName, kCameraShakeSystemName } ) {
            WorldSystemRegistry::Unregister( name );
        }

        mediaplayer::VideoWorldSystem::Unregister();
    }
}// namespace mikoto::scene
