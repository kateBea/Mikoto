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

#include <algorithm>
#include <cmath>
#include <typeinfo>

#include <EASTL/algorithm.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>

#include <entt/entt.hpp>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Animation/AnimationWorld.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/TypeName.hh>
#include <Core/Types.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Graphics/Core/WorldRenderState.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Components/TextureCapture.hh>
#include <Scene/Components/VideoScreen.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto World::SetGameRules( const SceneGameRules &rules ) -> void {
        mGameRules = rules;
    }

    auto World::GetGameRules() const -> const SceneGameRules & {
        return mGameRules;
    }

    auto World::SetPartitionSettings( const WorldPartitionSettings &settings ) -> void {
        mPartitionSettings = settings;
        mPartitionSettings.Sanitize();
    }

    auto World::GetPartitionSettings() const -> const WorldPartitionSettings & {
        return mPartitionSettings;
    }

    auto World::GetPartition() -> WorldPartition & {
        return mPartition;
    }

    auto World::GetPartition() const -> const WorldPartition & {
        return mPartition;
    }

    auto World::SetCookedCellsEnabled( const bool enabled ) -> void {
        sCookedCellsEnabled.store( enabled, std::memory_order_relaxed );
    }

    auto World::GetCookedCells() const -> const eastl::optional<CookedCells> & {
        return mCookedCells;
    }

    static constexpr core::u32 kNoTransform{ ~core::u32{} };

    // Looking only at what moved pays off while no more than one in this many did.
    static constexpr core::usize kFewMovedShare{ 8 };

    static auto OnMeshRendererAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !reg.any_of<MaterialComponent>( e ) ) {
            reg.emplace<MaterialComponent>( e );
        }

        MaterialComponent &materialComponent{ reg.get<MaterialComponent>( e ) };

        if ( materialComponent.HasMaterial() ) {
            return;
        }

        MeshComponent &meshComponent{ reg.get<MeshComponent>( e ) };

        if ( const asset::MeshNode *meshNode{ meshComponent.GetMesh() } ) {
            // Material is internal as it comes from the mesh itself
            // these kind of materials do not need to be serialized
            materialComponent.SetIsInternal( true );
            materialComponent.SetMaterial( asset::AssetRegistryService::Get()->CreateMaterial( meshNode->GetProperties() ) );
        }
        else {
            materialComponent.SetIsInternal( false );
            materialComponent.SetMaterial( asset::AssetRegistryService::Get()->CreateMaterial( material::SurfaceMaterialDescription{} ) );
        }
    }

    // A component's runtime state ( Components/AudioRuntime.hh and the like ) goes with it.
    template<typename Component, typename... Runtimes>
    static auto BindRuntime( entt::registry &registry ) -> void {
        ( registry.on_destroy<Component>().template connect<&entt::registry::remove<Runtimes>>(), ... );
    }

    auto World::OnAnimatorRemoved( entt::registry &reg, entt::entity entity ) -> void {
        MKT_BEGIN_PROFILER();
        // The owning component controls the animator lifetime, including scene
        // unload and failed Play deserialization, not only the Stop button.
        mAnimation.Destroy( reg.get<AnimatorComponent>( entity ).GetAnimatorID() );
    }

    auto World::SetCompressionEnabled( bool enabled ) -> void {
        mCompressionEnabled = enabled;
    }

    auto World::IsCompressionEnabled() const -> bool {
        return mCompressionEnabled;
    }

    auto World::SetSourcePath( const filesystem::Path &path ) -> void {
        mSourcePath = path;
    }

    auto World::GetSourcePath() const -> const filesystem::Path & {
        return mSourcePath;
    }

    // https://skypjack.github.io/entt/index.html

    auto World::UpdateWorldTransforms( eastl::span<const core::usize> parents,
        eastl::span<const TransformPose> localPoses,
        eastl::span<TransformPose> worldPoses,
        eastl::span<core::u8> dirty ) -> core::usize {
        assert( parents.size() == localPoses.size() );
        assert( parents.size() == worldPoses.size() );
        assert( parents.size() == dirty.size() );

        core::usize updated{};

        for ( core::usize index{}; index < parents.size(); ++index ) {
            const auto parent{ parents[index] };
            assert( parent == kNoTransformParent || parent < index );
            const bool parentChanged{ parent != kNoTransformParent && dirty[parent] != 0 };
            dirty[index] = dirty[index] != 0 || parentChanged;

            if ( !dirty[index] ) {
                continue;
            }

            worldPoses[index] = parent == kNoTransformParent ? localPoses[index] : worldPoses[parent].Compose( localPoses[index] );

            ++updated;
        }

        return updated;
    }

    World::World( const eastl::string_view name, bool compressOnSave )
        : mName{ name },
          mCompressionEnabled{ compressOnSave },
          mHierarchySignal{ eastl::make_shared<HierarchySignal>() } {
        mRegistry.on_construct<TransformComponent>().connect<&World::OnTransformStorageChanged>( this );
        mRegistry.on_destroy<TransformComponent>().connect<&World::OnTransformStorageChanged>( this );

        // Renderer views compare the shared cache's revision. Observe structural
        // changes once instead of revalidating every cached entity in every view.
        const auto observeGeometry = [this]<typename Component>() {
            mRegistry.on_construct<Component>().template connect<&World::OnGeometryMembershipChanged>( this );
            mRegistry.on_destroy<Component>().template connect<&World::OnGeometryMembershipChanged>( this );
            if constexpr ( std::is_same_v<Component, MeshComponent> || std::is_same_v<Component, MaterialComponent> ||
                           std::is_same_v<Component, TagComponent> ) {
                mRegistry.on_update<Component>().template connect<&World::OnGeometryMembershipChanged>( this );
            }
            else {
                // Replacing runtime deformation/pose data preserves membership.
                // Physics may publish it every frame through emplace_or_replace.
                mRegistry.on_update<Component>().template connect<&World::OnGeometryDataChanged>( this );
            }
        };
        observeGeometry.template operator()<TagComponent>();
        observeGeometry.template operator()<TransformComponent>();
        observeGeometry.template operator()<MeshComponent>();
        observeGeometry.template operator()<MaterialComponent>();
        observeGeometry.template operator()<SkinnedMeshRenderer>();
        observeGeometry.template operator()<DeformedMeshComponent>();
        observeGeometry.template operator()<MorphedMeshComponent>();
        observeGeometry.template operator()<FadedComponent>();
        observeGeometry.template operator()<VideoComponent>();
        observeGeometry.template operator()<TextureRenderComponent>();

        // These keep a mesh loaded wherever it is ( MeshResidency ).
        mRegistry.on_construct<MeshColliderComponent>().connect<&World::OnGeometryDataChanged>( this );
        mRegistry.on_destroy<MeshColliderComponent>().connect<&World::OnGeometryDataChanged>( this );
        mRegistry.on_construct<RigidBodyComponent>().connect<&World::OnGeometryDataChanged>( this );
        mRegistry.on_destroy<RigidBodyComponent>().connect<&World::OnGeometryDataChanged>( this );

        MKT_BEGIN_PROFILER();

        // Renderer
        mRegistry.on_construct<MeshComponent>().connect<&OnMeshRendererAdded>();

        // Animation
        mRegistry.on_destroy<AnimatorComponent>().connect<&World::OnAnimatorRemoved>( this );

        // Audio
        BindRuntime<AudioListenerComponent, AudioListenerSlot>( mRegistry );
        BindRuntime<AudioMixerComponent, AudioMixerBuses>( mRegistry );
        BindRuntime<AudioSourceComponent, AudioVoice>( mRegistry );
        BindRuntime<MusicComponent, MusicPlayer>( mRegistry );
        BindRuntime<VideoComponent, VideoScreen>( mRegistry );
        BindRuntime<TextureRenderComponent, TextureCapture>( mRegistry );
        BindRuntime<SpriteRendererComponent, SpriteSheetSlot, SpritePlayback>( mRegistry );
        BindRuntime<TilemapComponent, TilemapSheetSlot>( mRegistry );
        BindRuntime<DecalComponent, DecalPlayback>( mRegistry );
        BindRuntime<GroomComponent, GroomStrands>( mRegistry );

        // Physics
        mRegistry.on_construct<RigidBodyComponent>().connect<&World::OnRigidBodyAdded>( this );
        mRegistry.on_construct<MeshColliderComponent>().connect<&World::OnColliderAdded<MeshColliderComponent>>( this );
        mRegistry.on_construct<BoxColliderComponent>().connect<&World::OnColliderAdded<BoxColliderComponent>>( this );
        mRegistry.on_construct<SphereColliderComponent>().connect<&World::OnColliderAdded<SphereColliderComponent>>( this );
        mRegistry.on_construct<CapsuleColliderComponent>().connect<&World::OnColliderAdded<CapsuleColliderComponent>>( this );

        ForEachExtendedPhysicsComponent( [&]<typename T>( const char * ) {
            if constexpr ( requires { T::GetColliderType(); } ) {
                mRegistry.on_construct<T>().template connect<&World::OnColliderAdded<T>>( this );
                mRegistry.on_destroy<T>().template connect<&World::OnColliderRemoved>( this );
            }
        } );
        mRegistry.on_destroy<RigidBodyComponent>().connect<&World::OnRigidBodyRemoved>( this );
        mRegistry.on_destroy<MeshColliderComponent>().connect<&World::OnColliderRemoved>( this );
        mRegistry.on_destroy<BoxColliderComponent>().connect<&World::OnColliderRemoved>( this );
        mRegistry.on_destroy<SphereColliderComponent>().connect<&World::OnColliderRemoved>( this );
        mRegistry.on_destroy<CapsuleColliderComponent>().connect<&World::OnColliderRemoved>( this );

        // Systems connect their observers after the world's own; the physics system
        // creates this world's simulation before any entity exists.
        // Phase order also orders state notifications, independent of which service
        // happened to register first; registration order holds within a phase.
        auto systems{ WorldSystemRegistry::CreateSystems() };

        for ( core::u32 phase{}; phase < static_cast<core::u32>( WorldPhase::eCount ); ++phase ) {
            for ( auto &system: systems ) {
                if ( system && static_cast<core::u32>( system->GetPhase() ) == phase ) {
                    mSystems.push_back( eastl::move( system ) );
                }
            }
        }

        for ( auto &system: mSystems ) {
            const auto &type{ *system };
            mSystemMemoryOwners.push_back( core::GetMemoryOwnerName( "Scene", typeid( type ).name() ) );
            const memory::AllocationScope memoryOwner{ mSystemMemoryOwners.back().c_str() };
            system->Attach( *this );
        }
    }

    auto World::OnRigidBodyAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !HasCollider( reg, e ) ) {
            reg.emplace_or_replace<BoxColliderComponent>( e );
        }

        const TagComponent &tag{ reg.get<TagComponent>( e ) };
        Actor *entity{ FindByID( tag.GetGuid() ) };
        if ( mPhysics ) {
            mPhysics->AddRigidBody( entity );
        }

        ++mStatistics.mRigidBodyCount;
    }

    template<typename Collider>
    auto World::OnColliderAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();
        // One authoritative collider per entity. Replacing it is explicit and deterministic.
        ForEachColliderComponent( [&]<typename T>() {
            if constexpr ( !std::is_same_v<Collider, T> ) {
                reg.remove<T>( e );
            }
        } );

        ++mStatistics.mColliderCount;
    }

    auto World::OnRigidBodyRemoved( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPhysics ) {
            mPhysics->RemoveEntityBody( e );
        }

        if ( mStatistics.mRigidBodyCount > 0 ) {
            --mStatistics.mRigidBodyCount;
        }
        // On the next synchronization the remaining collider becomes a static body.
    }

    auto World::OnColliderRemoved( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPhysics ) {
            mPhysics->RemoveEntityBody( e );
        }

        if ( mStatistics.mColliderCount > 0 ) {
            --mStatistics.mColliderCount;
        }
    }

    auto World::GetWorldStats() const -> const WorldStatistics & {
        MKT_BEGIN_PROFILER();
        return mStatistics;
    }

    auto World::SetName( const eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();
        mName = name;
    }

    auto World::GetName() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return mName;
    }

    auto World::GetActors() const -> const ankerl::unordered_dense::map<core::u64, eastl::unique_ptr<Actor>> & {
        MKT_BEGIN_PROFILER();
        return mEntities;
    }

    auto World::Clear() -> void {
        MKT_BEGIN_PROFILER();
        EndPreview();

        for ( auto &system: mSystems ) {
            system->OnClear( *this );
        }

        if ( mPhysics ) {
            mPhysics->ClearBodies();
        }

        mRegistry.clear();

        mEntities.clear();
        mRootEntities.clear();

        // Discard cached transforms and geometry together with their entity identities.
        mTransformEntities.clear();
        mTransformParents.clear();
        mLocalPoses.clear();
        mWorldPoses.clear();
        mTransformDirty.clear();
        // Old views retain their state/resources; the next view of this cleared
        // world gets a fresh state rather than reusing the previous actor slots.
        mRenderState.Reset();
        mGeometryCache.reset();
        mWaterSurfaces.Clear();

        NotifyHierarchyChanged( true );
        mStatistics = {};
        mCreation.Clear();
        mResidency.Clear();
    }

    World::~World() {
        MKT_BEGIN_PROFILER();
        Clear();

        for ( auto &system: mSystems ) {
            system->Detach( *this );
        }

        mSystems.clear();
    }

    auto World::SetPhysics( physics::PhysicsSceneBridge *physics ) -> void {
        mPhysics = physics;
    }

    auto World::SetNavigation( navigation::NavigationSystem *navigation ) -> void {
        mNavigation = navigation;
    }

    auto World::SetPhysicsSettings( const physics::PhysicsSceneSettings &settings ) -> void {
        mPhysicsSettings = settings;
    }

    auto World::GetPhysicsSettings() const -> const physics::PhysicsSceneSettings & {
        return mPhysicsSettings;
    }

    auto World::GetWind() -> WindField & {
        return mWind;
    }

    auto World::GetWeather() -> Weather & {
        return mWeather;
    }

    auto World::GetWeather() const -> const Weather & {
        return mWeather;
    }

    auto World::GetWindField() const -> const WindField & {
        return mWind;
    }

    auto World::GetCameraShakes() -> CameraShakePlayer & {
        return mCameraShakes;
    }

    auto World::GetCameraShakes() const -> const CameraShakePlayer & {
        return mCameraShakes;
    }

    auto World::GetDebugDraw() -> DebugDrawList & {
        return mDebugDraw;
    }

    auto World::GetDebugDraw() const -> const DebugDrawList & {
        return mDebugDraw;
    }

    auto World::GetWaterSurfaces() const -> const WaterSurfaceSnapshots & {
        return mWaterSurfaces;
    }

    auto World::GetAnimation() -> animation::AnimationWorld & {
        return mAnimation;
    }

    auto World::GetAnimation() const -> const animation::AnimationWorld & {
        return mAnimation;
    }

    auto World::GetPhysics() const -> physics::PhysicsSceneBridge * {
        return mPhysics;
    }

    auto World::GetNavigation() const -> navigation::NavigationSystem * {
        return mNavigation;
    }

    auto World::GetRootActors() const -> const ankerl::unordered_dense::set<Actor *> & {
        MKT_BEGIN_PROFILER();
        return mRootEntities;
    }

    auto World::GetActorCount() const -> core::usize {
        MKT_BEGIN_PROFILER();
        return mEntities.size();
    }

    auto World::GetRegistry() -> entt::registry & {
        return mRegistry;
    }

    auto World::GetRegistry() const -> const entt::registry & {
        return mRegistry;
    }

    auto World::IsPlaying() const -> bool {
        return mWorldState == WorldState::ePlaying;
    }

    auto World::GetTime() const -> const WorldTime & {
        return mTime;
    }

    auto World::SetTimeScale( core::f32 scale ) -> void {
        mTimeScale = glm::max( scale, 0.0f );
    }

    auto World::SetTimeDilation( const core::f32 dilation ) -> void {
        mTimeDilation = glm::max( dilation, 0.0f );
    }

    auto World::SetClockCorrection( const core::f32 rate ) -> void {
        mClockCorrection = glm::max( rate, 0.0f );
    }

    auto World::GetTimeDilation() const -> core::f32 {
        return mTimeDilation;
    }

    auto World::GetTimeScale() const -> core::f32 {
        return mTimeScale;
    }

    auto World::RunFixedUpdate( WorldFrame &frame, core::f32 step ) -> bool {
        bool changed{};

        for ( core::usize index{}; index < mSystems.size(); ++index ) {
            const memory::AllocationScope memoryOwner{ mSystemMemoryOwners[index].c_str() };
            changed |= mSystems[index]->FixedUpdate( frame, step );
        }

        return changed;
    }

    auto World::GetContactEvents() const -> eastl::span<const physics::ContactEvent> {
        return { mContactEvents.data(), mContactEvents.size() };
    }

    auto World::SetContactListeners( physics::ContactListeners listeners ) -> void {
        mContactListeners = eastl::move( listeners );
        ++mContactListenersRevision;
    }

    auto World::GetContactListeners() const -> const physics::ContactListeners & {
        return mContactListeners;
    }

    auto World::GetContactListenersRevision() const -> core::u64 {
        return mContactListenersRevision;
    }

    auto World::IsLoadingActorArchive() const -> bool {
        return mLoadingActorArchive;
    }

    auto World::SetState( WorldState state ) -> void {
        MKT_BEGIN_PROFILER();

        const auto previous{ mWorldState };
        EndPreview();

        if ( state == WorldState::eIdle ) {
            mTime = WorldTime{};
            mTimeScale = 1.0f;
            mTimeDilation = 1.0f;
            mClockCorrection = 1.0f;
            mContactEvents.clear();
            mDebugDraw.Clear();
            mCameraShakes.Clear();
            mCameraDirector.Reset();
            mInputEnabled = true;
        }

        mWorldState = state;

        for ( auto &system: mSystems ) {
            system->OnStateChanged( *this, previous, state );
        }
    }

    auto World::SetToneMapping( graphics::ToneMapper type ) -> void {
        MKT_BEGIN_PROFILER();
        const core::i32 value{ static_cast<core::i32>( type ) };
        mToneMapping = value >= 0 && value < static_cast<core::i32>( graphics::ToneMapper::eCount )
                           ? type
                           : graphics::ToneMapper::eAces;
    }

    auto World::GetToneMapping() const -> graphics::ToneMapper {
        MKT_BEGIN_PROFILER();
        return mToneMapping;
    }

    auto World::SetAtmosphereSettings( const graphics::AtmosphereSettings &settings ) -> void {
        mAtmosphereSettings = settings;
        mAtmosphereSettings.Sanitize();
    }

    auto World::GetAtmosphereSettings() const -> const graphics::AtmosphereSettings & {
        return mAtmosphereSettings;
    }

    auto World::FindSunLight() const -> eastl::optional<SunLight> {
        // Rec. 709 luma weights: how bright a light's color times intensity looks.
        static constexpr core::float3 kLuminanceWeights{ 0.2126f, 0.7152f, 0.0722f };
        static constexpr core::f32 kMinimumDirectionLengthSquared{ 1e-8f };

        const auto chosen{ mAtmosphereSettings.mSunActor };
        eastl::optional<SunLight> sun{};
        core::f32 sunBrightness{};

        for ( const auto [entity, tag, transform, light]: mRegistry.view<const TagComponent, const TransformComponent, const LightComponent>().each() ) {
            if ( !tag.IsActive() || light.GetActiveType() != graphics::LightType::eDirectional ) {
                continue;
            }

            // Light direction points away from the sun.
            const auto &directional{ light.Get<graphics::DirectionalLight>() };
            const core::float3 axis{ transform.GetWorldTransform() * core::float4{ directional.GetDirection(), 0.0f } };
            const core::f32 lengthSquared{ glm::dot( axis, axis ) };

            if ( lengthSquared < kMinimumDirectionLengthSquared ) {
                continue;
            }

            const SunLight candidate{
                .mDirection = -axis / glm::sqrt( lengthSquared ),
                .mIlluminance = directional.GetColor() * directional.GetIntensity(),
                .mGuid = tag.GetGuid(),
            };

            // The user's choice wins, even dimmed: they picked it.
            if ( chosen != 0 && candidate.mGuid == chosen ) {
                return candidate;
            }

            const core::f32 brightness{ glm::dot( candidate.mIlluminance, kLuminanceWeights ) };
            const bool brighter{ brightness > sunBrightness };
            const bool tied{ brightness == sunBrightness && sun && candidate.mGuid < sun->mGuid };

            if ( brightness > 0.0f && ( !sun || brighter || tied ) ) {
                sun = candidate;
                sunBrightness = brightness;
            }
        }

        return sun;
    }

    auto World::OnViewPortResize( const core::f32 width, const core::f32 height ) -> void {
        MKT_BEGIN_PROFILER();
        // Resize non-fixed aspect ratio cameras
        for ( const auto &entity: mRegistry.view<CameraComponent>() ) {
            CameraComponent &cameraComponent{ mRegistry.get<CameraComponent>( entity ) };
            cameraComponent.OnViewportResize( width, height );
        }
    }

    auto World::IsSimulating() const -> bool {
        MKT_BEGIN_PROFILER();
        return mWorldState == WorldState::eSimulating;
    }

    auto World::HasGpuParticleSimulators() const -> bool {
        for ( const auto entity: mRegistry.view<particles::ParticleSimulatorComponent>() ) {
            if ( mRegistry.get<particles::ParticleSimulatorComponent>( entity ).GetSimulationMode() == particles::ParticleSimulationMode::eGpu ) {
                return true;
            }
        }
        return false;
    }

    auto World::RunSystems( WorldPhase phase, WorldFrame &frame ) -> void {
        for ( core::usize index{}; index < mSystems.size(); ++index ) {
            if ( mSystems[index]->GetPhase() == phase ) {
                const memory::AllocationScope memoryOwner{ mSystemMemoryOwners[index].c_str() };
                mSystems[index]->Update( frame );
            }
        }
    }

    auto World::Update( core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        const memory::AllocationScope memoryOwner{ "Scene/World" };

        mCreation.Process();

        // One clock per world: every view samples it and rendering never advances it. The time
        // scale slows everything that simulates; previews keep real time.
        mTime.mUnscaledDelta = glm::max( timeStep, 0.0f );
        mTime.mDelta = mWorldState != WorldState::eIdle ? mTime.mUnscaledDelta * mTimeScale * mTimeDilation * mClockCorrection : mTime.mUnscaledDelta;
        mTime.mPreviewTime += mTime.mUnscaledDelta;
        ++mTime.mFrame;

        if ( mWorldState != WorldState::eIdle ) {
            mTime.mSimulationTime += mTime.mDelta;
        }

        // Last frame's script lines go before this frame's scripts draw again.
        mDebugDraw.Expire( mTime.mSimulationTime, mTime.mFrame );

        // The last steps' contacts, drained in every state so a stale batch never reaches
        // scripts, and kept for this update's systems only while playing.
        mContactEvents.clear();

        if ( mPhysics ) {
            auto events{ mPhysics->GetContactEvents() };

            if ( IsPlaying() ) {
                mContactEvents = eastl::move( events );
            }
        }

        WorldFrame frame{ .mWorld = *this, .mTime = mTime, .mState = mWorldState };

        RunSystems( WorldPhase::eScripts, frame );
        RunSystems( WorldPhase::eAnimation, frame );

        // Publish what scripts and sequences moved before physics synchronization and the
        // spatial systems.
        UpdateWorldTransformations();
        mResidency.Update( *this );

        // The physics step runs on Jolt's job system while the simulation phase ( particles,
        // audio, water, captures ) reads last update's poses, then joins and presents.
        RunSystems( WorldPhase::ePhysics, frame );
        RunSystems( WorldPhase::eSimulation, frame );

        for ( core::usize index{}; index < mSystems.size(); ++index ) {
            const memory::AllocationScope memoryOwner{ mSystemMemoryOwners[index].c_str() };
            mSystems[index]->Complete( frame );
        }

        // Late scripts follow what animation and physics moved; what they move is shown this frame.
        for ( core::usize index{}; index < mSystems.size(); ++index ) {
            const memory::AllocationScope memoryOwner{ mSystemMemoryOwners[index].c_str() };
            mSystems[index]->LateUpdate( frame );
        }

        if ( frame.mTransformsChanged ) {
            UpdateWorldTransformations();
        }

        if ( mWorldState != WorldState::eIdle ) {
            mCameraDirector.Update( *this, mTime.mDelta );
        }

        // This revision belongs to the world update, independent of how many views render.
        BumpRevision();

        RunSystems( WorldPhase::ePublish, frame );
    }

    auto World::GetSkyActor() const -> const Actor * {
        const TagComponent *selected{};

        for ( const auto [entity, sky, tag]: mRegistry.view<SkyLightComponent, TagComponent>().each() ) {
            if ( tag.IsActive() && ( !selected || tag.GetGuid() < selected->GetGuid() ) ) {
                selected = &tag;
            }
        }

        return selected ? FindByID( selected->GetGuid() ) : nullptr;
    }

    auto World::GetSkyLight() const -> const SkyLightComponent * {
        const auto *actor{ GetSkyActor() };
        return actor ? &actor->GetComponent<SkyLightComponent>() : nullptr;
    }

    auto World::GetSkySource() const -> SkyLightSource {
        const auto *sky{ GetSkyLight() };
        return sky ? sky->GetSource() : SkyLightSource::eNone;
    }

    auto World::HasSky() const -> bool {
        return GetSkySource() == SkyLightSource::eAtmosphere || GetSkyPicture();
    }

    auto World::GetSkyPicture() const -> material::MaterialHandle {
        const auto *sky{ GetSkyLight() };
        return sky && sky->GetSource() == SkyLightSource::ePicture ? sky->GetPicture() : material::MaterialHandle{};
    }

    auto World::GetEnvironmentIntensity() const -> core::f32 {
        const auto *sky{ GetSkyLight() };

        // The path tracer has a plain sky of its own for scenes without one.
        if ( !sky ) {
            return 1.0f;
        }

        if ( !sky->IsEnabled() || sky->GetSource() == SkyLightSource::eNone ) {
            return 0.0f;
        }

        const auto picture{ GetSkyPicture() };
        return sky->GetIntensity() * ( picture ? picture.As<material::SkyboxMaterial>()->GetAmbientScale() : 1.0f );
    }

    auto World::GetMainCamera() const -> const Actor * {
        MKT_BEGIN_PROFILER();
        return mCameraDirector.GetCamera( *this );
    }

    auto World::GetCameraDirector() -> CameraDirector & {
        return mCameraDirector;
    }

    auto World::GetCameraDirector() const -> const CameraDirector & {
        return mCameraDirector;
    }

    auto World::SetPreview( IWorldPreview *preview ) -> void {
        mPreview = preview;
    }

    auto World::EndPreview() -> void {
        // It takes itself out of the world on the way.
        if ( mPreview ) {
            mPreview->End();
        }

        mPreview = nullptr;
    }

    auto World::GetPreview() const -> IWorldPreview * {
        return mPreview;
    }

    auto World::SetInputEnabled( const bool enabled ) -> void {
        mInputEnabled = enabled;
    }

    auto World::SetFocus( const bool hasFocus ) -> void {
        mHasFocus = hasFocus;
    }

    auto World::SetScreen( const core::u64 screen ) -> void {
        mScreen = screen;
    }

    auto World::HasFocus() const -> bool {
        return mHasFocus;
    }

    auto World::GetScreen() const -> core::u64 {
        return mScreen;
    }

    auto World::IsInputEnabled() const -> bool {
        return mInputEnabled && mHasFocus;
    }

    auto World::FindByID( const core::u64 uniqueID ) -> Actor * {
        const auto it{ mEntities.find( uniqueID ) };
        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::FindFirstByName( const eastl::string_view name ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const auto it{ eastl::find_if( mEntities.begin(), mEntities.end(), [&]( auto &pair ) -> bool {
            const auto &entity{ pair.second };

            // All entities have tag component you can only create
            // them from the CreateEntity method
            const auto &tag{ entity->template GetComponent<TagComponent>() };
            return tag.GetTag() == name;
        } ) };

        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::FindFirstByName( const eastl::string_view name ) const -> const Actor * {
        MKT_BEGIN_PROFILER();

        const auto it{ eastl::find_if( mEntities.begin(), mEntities.end(), [&]( auto &pair ) -> bool {
            const auto &entity{ pair.second };

            // All entities have tag component you can only create
            // them from the CreateEntity method
            const auto &tag{ entity->template GetComponent<TagComponent>() };
            return tag.GetTag() == name;
        } ) };

        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::ExistsByName( const eastl::string_view name ) -> bool {
        MKT_BEGIN_PROFILER();
        return FindFirstByName( name ) != nullptr;
    }

    auto World::CreateActorDefault( const ActorCreateInfo &info ) -> Actor * {
        MKT_BEGIN_PROFILER();

        if ( info.mRoot && info.mRoot->mRegistry != &mRegistry ) {
            MKT_THROW_RUNTIME_ERROR( "Entity parent belongs to another scene" );
        }

        Actor *parent{ info.mRoot && !info.mRoot->HasComponent<GroupComponent>() ? info.mRoot : nullptr };

        eastl::unique_ptr<Actor> entity{ new Actor{ mRegistry, info.mEntityType } };

        Actor *result{ entity.get() };
        const entt::entity handle{ result->Get() };

        core::u64 id{};
        bool registered{};

        try {
            if ( parent ) {
                result->AddComponent<RelationComponent>( eastl::make_optional( parent->GetComponent<TagComponent>().GetGuid() ) );
            }
            else {
                result->AddComponent<RelationComponent>();
            }

            result->AddComponent<TagComponent>( info.mName );
            result->AddComponent<TransformComponent>( mikoto::core::double3{ 0.0 }, mikoto::core::float3{ 1.0f }, mikoto::core::float3{ 0.0f } );

            if ( info.mGuid != 0 && info.mGuid <= eastl::numeric_limits<core::u32>::max() && !mEntities.contains( info.mGuid ) ) {
                result->GetComponent<TagComponent>().GetGuidObject() = math::random::Guid{ static_cast<core::u32>( info.mGuid ) };
            }

            // TODO: improve
            do {
                id = result->GetComponent<TagComponent>().GetGuid();

                if ( mEntities.contains( id ) ) {
                    result->GetComponent<TagComponent>().GetGuidObject().Recreate();
                    id = result->GetComponent<TagComponent>().GetGuid();
                }
                else {
                    break;
                }
            } while ( true );

            result->GetComponent<TagComponent>().mScene = this;
            auto &relation{ result->GetComponent<RelationComponent>() };

            relation.mScene = this;
            relation.mEntityID = id;

            if ( info.mEntityType == ActorType::eGrouping ) {
                auto &group{ result->AddComponent<GroupComponent>() };
                group.mScene = this;
                group.mEntityID = id;
            }

            // Publish one owner before component callbacks run. A GUID collision
            // must never leak a registry handle or leave a dangling root pointer.
            const auto [it, inserted]{ mEntities.try_emplace( id ) };

            if ( !inserted ) {
                MKT_THROW_RUNTIME_ERROR( "Entity GUID collision" );
            }

            it->second = eastl::move( entity );
            registered = true;

            if ( parent ) {
                parent->GetComponent<RelationComponent>().mChildrenIDs.insert( id );
                RefreshActive( *result );
            }
            else {
                mRootEntities.emplace( result );
            }

            if ( info.mRoot && !parent ) {
                SetActorGroup( id, info.mRoot->GetComponent<TagComponent>().GetGuid() );
            }

            // Creation already maintains highlight membership incrementally.
            mTransformOrderDirty = true;
            mHierarchySignal->publish( true );
            return result;

        } catch ( ... ) {
            if ( registered && parent ) {
                parent->GetComponent<RelationComponent>().mChildrenIDs.erase( id );
            }

            if ( registered ) {
                SetActorGroup( id, 0 );
            }

            mRootEntities.erase( result );
            mRegistry.destroy( handle );

            if ( registered ) {
                mEntities.erase( id );
            }

            throw;
        }
    }

    auto World::PushActor( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();
        const ActorCreateInfo info{
            .mRoot = nullptr,
            .mName = eastl::string{ name },
        };

        PushActor( info );
    }

    auto World::CreateActor( eastl::string_view name ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const ActorCreateInfo info{
            .mRoot{ nullptr },
            .mName{ name },
            .mModel{ asset::ModelHandle::CreateEmpty() }
        };

        return CreateActor( info );
    }

    auto World::DestroyActorSingle( core::u64 entityID ) -> bool {
        MKT_BEGIN_PROFILER();
        Actor *entity{ FindByID( entityID ) };

        if ( !entity ) {
            return false;
        }

        // Deleting an organizational folder dissolves it, not its contents.
        if ( entity->HasComponent<GroupComponent>() ) {
            const auto members{ entity->GetComponent<GroupComponent>().GetChildren() };
            const auto enclosingGroup{ GetActorGroup( entityID ) };

            for ( const auto member: members ) {
                SetActorGroup( member, enclosingGroup );
            }
        }

        SetActorGroup( entityID, 0 );

        const auto &relation{ entity->GetComponent<RelationComponent>() };
        const auto parentID{ relation.GetParent() };
        // Children erase themselves from this relation, so traverse a snapshot.
        const auto children{ relation.GetChildren() };

        for ( const core::u64 childID: children ) {
            ( void )DestroyActorSingle( childID );
        }

        if ( parentID ) {
            if ( auto *parent{ FindByID( *parentID ) } ) {
                parent->GetComponent<RelationComponent>().mChildrenIDs.erase( entityID );
            }
        }
        // Behaviours' OnDestroy and managed OnDestroy can still read transforms here, before any
        // component is removed.
        for ( auto &system: mSystems ) {
            system->OnActorDestroying( *this, *entity );
        }

        // Removal callbacks still need the owning Entity. Dense-map iterators
        // cannot be kept across recursive erase operations; the pointer is stable.
        mRegistry.destroy( entity->Get() );
        mRootEntities.erase( entity );
        mEntities.erase( entityID );
        NotifyHierarchyChanged( true );
        return true;
    }

    auto World::ReparentActor( const core::u64 entityID, const core::u64 parentID ) -> bool {
        auto *entity{ FindByID( entityID ) };
        auto *parent{ parentID ? FindByID( parentID ) : nullptr };

        if ( !entity || ( parentID && !parent ) ||
             ( parent && parent->HasComponent<GroupComponent>() ) || WouldCreateHierarchyCycle( entityID, parentID ) ) {
            return false;
        }

        auto &relation{ entity->GetComponent<RelationComponent>() };

        if ( relation.mParent.value_or( 0 ) == parentID ) {
            return true;
        }
        // Reject cycles before mutating either endpoint. The step limit also
        // prevents an already malformed ancestor chain from trapping the editor.
        core::usize remaining{ mEntities.size() };

        for ( auto *ancestor{ parent }; ancestor; ) {
            if ( ancestor == entity || remaining-- == 0 ) {
                return false;
            }

            const auto id{ ancestor->GetComponent<RelationComponent>().GetParent() };
            ancestor = id ? FindByID( *id ) : nullptr;
        }
        // Allocate the new membership before erasing the old one.
        if ( parent ) {
            parent->GetComponent<RelationComponent>().mChildrenIDs.insert( entityID );
        }
        else {
            mRootEntities.insert( entity );
        }

        if ( auto *oldParent{ FindByID( relation.mParent.value_or( 0 ) ) } ) {
            oldParent->GetComponent<RelationComponent>().mChildrenIDs.erase( entityID );
        }
        else if ( !relation.mParent ) {
            mRootEntities.erase( entity );
        }

        relation.mParent = parentID ? eastl::make_optional( parentID ) : eastl::nullopt;
        RefreshActive( *entity );
        NotifyHierarchyChanged( true );
        return true;
    }

    auto World::RefreshActive( Actor &actor ) -> void {
        const auto *parent{ FindByID( actor.GetComponent<RelationComponent>().GetParent().value_or( 0 ) ) };
        auto &tag{ actor.GetComponent<TagComponent>() };
        const bool wasActive{ tag.IsActive() };
        tag.mIsParentActive = !parent || parent->GetComponent<TagComponent>().IsActive();

        if ( tag.IsActive() != wasActive ) {
            tag.NotifyGeometryChanged();
            PassActiveDown( tag.GetGuid() );
        }
    }

    auto World::PassActiveDown( const core::u64 entityID ) -> void {
        const auto *actor{ FindByID( entityID ) };

        if ( !actor ) {
            return;
        }

        for ( const auto childID: actor->GetComponent<RelationComponent>().GetChildren() ) {
            if ( auto *child{ FindByID( childID ) } ) {
                RefreshActive( *child );
            }
        }
    }

    auto World::CreateGroup( eastl::string_view name, Actor *container ) -> Actor * {
        ActorCreateInfo info{};
        info.mName = name;
        info.mRoot = container;
        info.mEntityType = ActorType::eGrouping;
        return CreateActor( info );
    }

    auto World::GetActorGroup( core::u64 entityID ) const -> core::u64 {
        const auto *entity{ FindByID( entityID ) };
        return entity ? entity->GetComponent<RelationComponent>().mGroup.value_or( 0 ) : 0;
    }

    auto World::GetHierarchyParent( core::u64 entityID ) const -> core::u64 {
        const auto *entity{ FindByID( entityID ) };

        if ( !entity ) {
            return 0;
        }

        const auto &relation{ entity->GetComponent<RelationComponent>() };
        return relation.mGroup.value_or( relation.mParent.value_or( 0 ) );
    }

    auto World::WouldCreateHierarchyCycle( core::u64 entityID, core::u64 parentID ) const -> bool {
        eastl::vector<core::u64> pending{ parentID };
        ankerl::unordered_dense::set<core::u64> visited;

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();

            if ( !id ) {
                continue;
            }

            if ( id == entityID ) {
                return true;
            }

            if ( !visited.insert( id ).second ) {
                continue;
            }

            if ( const auto *ancestor{ FindByID( id ) } ) {
                const auto &relation{ ancestor->GetComponent<RelationComponent>() };
                // Check both graphs so removing a folder cannot expose a hidden cycle.
                if ( relation.mParent ) {
                    pending.push_back( *relation.mParent );
                }

                if ( relation.mGroup ) {
                    pending.push_back( *relation.mGroup );
                }
            }
        }

        return false;
    }

    auto World::SetActorGroup( core::u64 entityID, core::u64 groupID ) -> void {
        auto *entity{ FindByID( entityID ) };
        auto *group{ groupID ? FindByID( groupID ) : nullptr };

        if ( !entity || ( groupID && ( !group || !group->HasComponent<GroupComponent>() ) ) ||
             WouldCreateHierarchyCycle( entityID, groupID ) ) {
            return;
        }

        auto &relation{ entity->GetComponent<RelationComponent>() };

        if ( relation.mGroup.value_or( 0 ) == groupID ) {
            return;
        }

        if ( group ) {
            group->GetComponent<GroupComponent>().mChildren.insert( entityID );
        }

        if ( auto *previous{ FindByID( relation.mGroup.value_or( 0 ) ) } ) {
            previous->GetComponent<GroupComponent>().mChildren.erase( entityID );
        }

        relation.mGroup = groupID ? eastl::make_optional( groupID ) : eastl::nullopt;
        // Organizational edits do not invalidate the transform traversal.
        mHierarchySignal->publish( true );
    }

    auto World::MoveActorInHierarchy( core::u64 entityID, core::u64 targetID ) -> void {
        auto *entity{ FindByID( entityID ) };
        auto *target{ targetID ? FindByID( targetID ) : nullptr };

        if ( !entity || ( targetID && !target ) || WouldCreateHierarchyCycle( entityID, targetID ) ) {
            return;
        }

        if ( target && target->HasComponent<GroupComponent>() ) {
            SetActorGroup( entityID, targetID );
            return;
        }
        // Un-grouping an item at the root only removes its folder membership.
        // Its independently authored transform parent remains intact.
        if ( !targetID && GetActorGroup( entityID ) ) {
            SetActorGroup( entityID, 0 );
            return;
        }

        UpdateWorldTransformations();
        const auto parentWorld{ target ? target->GetComponent<TransformComponent>().GetWorldTransform() : core::float4x4{ 1.0f } };
        const auto determinant{ glm::determinant( parentWorld ) };

        if ( glm::abs( determinant ) <= 1e-6f ) {
            return;
        }

        auto local{ glm::inverse( parentWorld ) * entity->GetComponent<TransformComponent>().GetWorldTransform() };
        local[0][3] = local[1][3] = local[2][3] = 0.0f;
        local[3][3] = 1.0f;

        if ( !ReparentActor( entityID, targetID ) ) {
            return;
        }

        SetActorGroup( entityID, 0 );
        entity->GetComponent<TransformComponent>().SetTransform( local );
    }

    auto World::SetLocalTransform( core::u64 entityID, const core::float4x4 &local, bool transformChildren ) -> void {
        auto *entity{ FindByID( entityID ) };

        if ( !entity ) {
            return;
        }

        if ( local[0][3] != 0.0f || local[1][3] != 0.0f || local[2][3] != 0.0f || local[3][3] != 1.0f ) {
            return;
        }

        auto &transform{ entity->GetComponent<TransformComponent>() };

        if ( transform.GetTransform() == local ) {
            return;
        }

        eastl::vector<eastl::pair<TransformComponent *, core::float4x4>> children;
        const auto &childIDs{ entity->GetComponent<RelationComponent>().GetChildren() };

        if ( !transformChildren && !childIDs.empty() ) {
            const auto determinant{ glm::determinant( local ) };

            if ( determinant == 0.0f ) {
                return;
            }
            // Ancestor transforms cancel out, so no possibly stale world cache is needed.
            const auto compensation{ glm::inverse( local ) * transform.GetTransform() };
            children.reserve( childIDs.size() );

            for ( const auto childID: childIDs ) {
                auto *child{ FindByID( childID ) };

                if ( !child ) {
                    return;
                }

                auto &childTransform{ child->GetComponent<TransformComponent>() };
                auto corrected{ compensation * childTransform.GetTransform() };
                corrected[0][3] = corrected[1][3] = corrected[2][3] = 0.0f;
                corrected[3][3] = 1.0f;
                children.emplace_back( &childTransform, corrected );
            }
        }
        // Validate the entire edit before committing. Keeping direct children fixed
        // also keeps their descendants fixed, without altering hierarchy membership.
        transform.SetTransform( local );

        for ( auto &[child, corrected]: children ) {
            child->SetTransform( corrected );
        }
    }

    auto World::GetHierarchySignal() const -> eastl::shared_ptr<HierarchySignal> {
        return mHierarchySignal;
    }

    auto World::GetHierarchyRevision() const -> core::u64 {
        return mHierarchyRevision;
    }

    auto World::NotifyHierarchyChanged( bool structureChanged ) -> void {
        mHierarchyRevision += structureChanged ? 1 : 0;
        mTransformOrderDirty |= structureChanged;
        mHierarchySignal->publish( structureChanged );
    }

    auto World::RemoveActorNow( core::u64 uniqueID ) -> bool {
        MKT_BEGIN_PROFILER();
        return DestroyActorSingle( uniqueID );
    }

    auto World::RemoveActor( core::u64 uniqueID ) -> void {
        mCreation.Remove( uniqueID );
    }

    auto World::ApplyQueuedRemovals() -> void {
        mCreation.ApplyRemovals();
    }

    auto World::CancelQueuedActor( core::u64 uniqueID ) -> bool {
        return mCreation.Cancel( uniqueID );
    }

    auto World::GetModelCreationProgress( core::u64 rootID ) const -> eastl::optional<ModelCreationProgress> {
        return mCreation.GetProgress( rootID );
    }

    auto World::GetModelExpansions() const -> eastl::vector<ModelExpansion> {
        return mCreation.GetExpansions();
    }

    auto World::HasPendingActorCommands() const -> bool {
        return mCreation.HasPending();
    }

    auto World::GetActorCreation() -> ActorCreation & {
        return mCreation;
    }

    auto World::UpdateStreamingView( const void *owner, const Camera &camera, bool retainDistant ) const -> void {
        mResidency.UpdateView( owner, camera, retainDistant );
    }

    auto World::FindByHandle( entt::entity handle ) -> Actor * {
        MKT_BEGIN_PROFILER();
        // Resolve through the registry's sparse set and GUID hash table instead
        // of scanning every entity for script and physics callbacks.
        if ( !mRegistry.valid( handle ) ) {
            return nullptr;
        }

        const auto *tag{ mRegistry.try_get<TagComponent>( handle ) };
        return tag ? FindByID( tag->GetGuid() ) : nullptr;
    }

    auto World::FindByID( const core::u64 uniqueID ) const -> const Actor * {
        const auto it{ mEntities.find( uniqueID ) };
        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::ExistsByID( const core::u64 uniqueID ) -> bool {
        MKT_BEGIN_PROFILER();
        return FindByID( uniqueID ) != nullptr;
    }

    auto World::CreateActor( const ActorCreateInfo &createInfo ) -> Actor * {
        MKT_BEGIN_PROFILER();
        return mCreation.Create( createInfo );
    }

    auto World::PushActor( const ActorCreateInfo &createInfo ) -> void {
        MKT_BEGIN_PROFILER();
        core::u64 parentID{};

        // The caller keeps the parent alive while enqueueing. Only its ID crosses
        // the deferred boundary; resolve it again when the scene drains the queue.
        if ( createInfo.mRoot ) {
            if ( createInfo.mRoot->mRegistry != &mRegistry ) {
                MKT_THROW_RUNTIME_ERROR( "Entity parent belongs to another scene" );
            }

            parentID = createInfo.mRoot->GetComponent<TagComponent>().GetGuid();
        }

        mCreation.Push( createInfo, parentID );
    }

    auto World::CreateActor( Actor *root, eastl::string_view name ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const ActorCreateInfo info{
            .mRoot{ root },
            .mName{ name },
            .mModel{ asset::ModelHandle::CreateEmpty() }
        };

        return CreateActor( info );
    }

    auto World::BindGeometryChanges( entt::registry &registry, entt::entity entity ) -> void {
        // Bind freshly constructed/replaced components without retaining addresses
        // into EnTT storage. Storage moves carry the binding with the component.
        const auto bind = [&]<typename Component>() {
            if ( auto *component{ registry.try_get<Component>( entity ) } ) {
                component->BindGeometryChanges( mGeometryChanges, entity );
            }
        };
        bind.template operator()<TagComponent>();
        bind.template operator()<TransformComponent>();
        bind.template operator()<MeshComponent>();
        bind.template operator()<MaterialComponent>();
    }

    auto World::OnGeometryDataChanged( entt::registry &registry, entt::entity entity ) -> void {
        BindGeometryChanges( registry, entity );
        mGeometryChanges->Notify( entity, false );
    }

    auto World::OnGeometryMembershipChanged( entt::registry &registry, entt::entity entity ) -> void {
        BindGeometryChanges( registry, entity );
        mGeometryChanges->Notify( entity, true );
        if ( mGeometryCache ) {
            mGeometryCache->InvalidateMembership( entity );
        }
    }

    auto World::OnTransformStorageChanged( entt::registry &, entt::entity ) -> void {
        mTransformOrderDirty = true;
    }

    auto World::CreateRenderPart( entt::entity owner, const core::double3 &position, const core::float3x3 &basis ) -> entt::entity {
        const auto part{ mRegistry.create() };
        mRegistry.emplace<RenderPartComponent>( part, owner );

        // A copy: emplacing may move the storage the owner's tag is in.
        auto tag{ mRegistry.get<TagComponent>( owner ) };
        tag.SetActive( mRegistry.get<TagComponent>( owner ).IsActive() );
        mRegistry.emplace<TagComponent>( part, tag );
        mRegistry.emplace<TransformComponent>( part ).SetLocalPose( position, basis );

        ++mHierarchyRevision;
        return part;
    }

    auto World::DestroyRenderPart( entt::entity part ) -> void {
        if ( mRegistry.valid( part ) ) {
            mRegistry.destroy( part );
            ++mHierarchyRevision;
        }
    }

    auto World::RebuildTransformOrder() -> void {
        MKT_BEGIN_PROFILER();
        mTransformEntities.clear();
        mTransformParents.clear();
        mLocalPoses.clear();
        mWorldPoses.clear();
        mTransformDirty.clear();

        const auto count{ mEntities.size() };
        mTransformEntities.reserve( count );
        mTransformParents.reserve( count );
        mLocalPoses.reserve( count );
        mWorldPoses.reserve( count );
        mTransformDirty.reserve( count );

        // The growing array is also a breadth-first queue. Hierarchy traversal
        // and GUID lookups only happen when its structure changes.
        ankerl::unordered_dense::set<entt::entity> visited{};
        visited.reserve( count );
        const auto append = [&]( Actor *entity, core::usize parent ) {
            if ( !entity || !mRegistry.valid( entity->Get() ) || !visited.insert( entity->Get() ).second ) {
                return;
            }

            mTransformEntities.push_back( entity->Get() );
            mTransformParents.push_back( parent );
            auto *transform{ mRegistry.try_get<TransformComponent>( entity->Get() ) };
            mLocalPoses.push_back( transform ? transform->GetLocalPose() : TransformPose{} );
            mWorldPoses.emplace_back();
            mTransformDirty.push_back( 1 );
        };

        for ( auto *root: mRootEntities ) {
            append( root, kNoTransformParent );
        }

        for ( core::usize index{}; index < mTransformEntities.size(); ++index ) {
            if ( const auto *relation{ mRegistry.try_get<RelationComponent>( mTransformEntities[index] ) } ) {
                for ( const auto child: relation->GetChildren() ) {
                    append( FindByID( child ), index );
                }
            }
        }

        // Render parts follow their actor, whatever its place in the hierarchy.
        if ( const auto parts{ mRegistry.view<RenderPartComponent, TransformComponent>() }; parts.begin() != parts.end() ) {
            ankerl::unordered_dense::map<entt::entity, core::usize> indices{};
            indices.reserve( mTransformEntities.size() );

            for ( core::usize index{}; index < mTransformEntities.size(); ++index ) {
                indices.emplace( mTransformEntities[index], index );
            }

            for ( const auto [entity, part, transform]: parts.each() ) {
                const auto owner{ indices.find( part.mOwner ) };

                if ( owner == indices.end() ) {
                    continue;
                }

                mTransformEntities.push_back( entity );
                mTransformParents.push_back( owner->second );
                mLocalPoses.push_back( transform.GetLocalPose() );
                mWorldPoses.emplace_back();
                mTransformDirty.push_back( 1 );
            }
        }

        // From the back, so that siblings keep their order.
        const auto total{ mTransformEntities.size() };
        mFirstChildren.assign( total, kNoTransform );
        mNextSiblings.assign( total, kNoTransform );

        for ( auto index{ total }; index-- > 0; ) {
            if ( const auto parent{ mTransformParents[index] }; parent != kNoTransformParent ) {
                mNextSiblings[index] = mFirstChildren[parent];
                mFirstChildren[parent] = static_cast<core::u32>( index );
            }

            const auto entity{ entt::to_entity( mTransformEntities[index] ) };

            if ( entity >= mTransformPlaces.size() ) {
                mTransformPlaces.resize( core::usize{ entity } + 1, kNoTransform );
            }

            mTransformPlaces[entity] = static_cast<core::u32>( index );
        }

        mTransformOrderDirty = false;
    }

    auto World::UpdateWorldTransformations() -> void {
        MKT_BEGIN_PROFILER();
        const auto moved{ mGeometryChanges->GetMoved() };

        if ( mTransformOrderDirty || moved.size() > mTransformEntities.size() / kFewMovedShare ) {
            UpdateEveryTransform();
        }
        else if ( !moved.empty() ) {
            UpdateMovedTransforms( moved );
        }

        mGeometryChanges->ClearMoved();
    }

    auto World::UpdateMovedTransforms( const eastl::span<const entt::entity> moved ) -> void {
        mMovedPlaces.clear();

        for ( const auto entity: moved ) {
            const auto index{ entt::to_entity( entity ) };
            const auto place{ index < mTransformPlaces.size() ? mTransformPlaces[index] : kNoTransform };

            // Without a place are those that no hierarchy reaches, such as a part whose actor is gone.
            if ( place < mTransformEntities.size() && mTransformEntities[place] == entity ) {
                if ( const auto *transform{ mRegistry.try_get<TransformComponent>( entity ) } ) {
                    mLocalPoses[place] = transform->GetLocalPose();
                    mMovedPlaces.push_back( place );
                }
            }
        }

        // Parents come before their children in the order.
        eastl::sort( mMovedPlaces.begin(), mMovedPlaces.end() );

        for ( const auto top: mMovedPlaces ) {
            const auto *transform{ mRegistry.try_get<TransformComponent>( mTransformEntities[top] ) };

            // One above it moved as well and took it along.
            if ( !transform || !transform->mTransformDirty ) {
                continue;
            }

            // Everything below it, down before sideways. Then back up to where a sibling is left.
            for ( core::usize place{ top };; ) {
                const auto parent{ mTransformParents[place] };
                mWorldPoses[place] = parent == kNoTransformParent ? mLocalPoses[place] : mWorldPoses[parent].Compose( mLocalPoses[place] );
                PublishTransform( place );

                if ( mFirstChildren[place] != kNoTransform ) {
                    place = mFirstChildren[place];
                    continue;
                }

                while ( place != top && mNextSiblings[place] == kNoTransform ) {
                    place = mTransformParents[place];
                }

                if ( place == top ) {
                    break;
                }

                place = mNextSiblings[place];
            }
        }
    }

    auto World::UpdateEveryTransform() -> void {
        MKT_BEGIN_PROFILER();
        const bool rebuilt{ mTransformOrderDirty };

        if ( rebuilt ) {
            RebuildTransformOrder();
        }

        // Gather local edits. Never cache component addresses: EnTT can move
        // components when another entity is removed or storage is sorted.
        bool anyDirty{ rebuilt };

        for ( core::usize index{}; index < mTransformEntities.size(); ++index ) {
            auto *transform{ mRegistry.try_get<TransformComponent>( mTransformEntities[index] ) };
            mTransformDirty[index] = rebuilt || ( transform && transform->mTransformDirty );
            anyDirty |= mTransformDirty[index] != 0;

            if ( transform && mTransformDirty[index] ) {
                mLocalPoses[index] = transform->GetLocalPose();
            }
        }

        if ( !anyDirty ) {
            return;
        }

        const auto count{ mTransformEntities.size() };
        const auto updated{ UpdateWorldTransforms(
            { mTransformParents.data(), count }, { mLocalPoses.data(), count },
            { mWorldPoses.data(), count }, { mTransformDirty.data(), count } ) };

        if ( updated == 0 ) {
            return;
        }

        for ( core::usize index{}; index < count; ++index ) {
            if ( mTransformDirty[index] ) {
                PublishTransform( index );
            }
        }
    }

    // Only changed results are published, and that must not mark local data dirty again.
    auto World::PublishTransform( const core::usize place ) -> void {
        auto *transform{ mRegistry.try_get<TransformComponent>( mTransformEntities[place] ) };

        if ( !transform ) {
            return;
        }

        const auto &pose{ mWorldPoses[place] };
        const auto relative{ pose.ToRelativeMatrix( mOrigin ) };

        if ( transform->mWorldPosition != pose.mPosition || transform->mWorldTransform != relative ) {
            transform->mWorldPosition = pose.mPosition;
            transform->mWorldTransform = relative;
            transform->mWorldRevision = TransformComponent::NextWorldRevision();
            // Publish after parent propagation. Every changed child
            // queues its own GPU record, including hierarchy edits.
            mGeometryChanges->Notify( mTransformEntities[place], false );
        }

        transform->mTransformDirty = false;
    }

    auto World::SetOrigin( const core::double3 &origin ) -> void {
        if ( mOrigin == origin ) {
            return;
        }

        // CPU particles live in world space relative to the origin: they move with it.
        const core::float3 shift{ origin - mOrigin };

        for ( auto [entity, simulator]: mRegistry.view<particles::ParticleSimulatorComponent>().each() ) {
            for ( auto &instance: simulator.GetInstances() ) {
                instance.ShiftOrigin( shift );
            }
        }

        // Every relative matrix changes: rebuilding the order marks every transform dirty.
        mOrigin = origin;
        mTransformOrderDirty = true;
        ++mOriginRevision;
    }

    auto World::FollowOrigin( const core::double3 &focus ) -> core::double3 {
        const auto offset{ focus - mOrigin };

        if ( glm::all( glm::lessThanEqual( glm::abs( offset ), core::double3{ kOriginRecenterDistance } ) ) ) {
            return core::double3{ 0.0 };
        }

        const auto previous{ mOrigin };
        SetOrigin( glm::round( focus / kOriginGrid ) * kOriginGrid );
        return mOrigin - previous;
    }

    auto World::GetOriginRevision() const -> core::u64 {
        return mOriginRevision;
    }

    auto World::GetOrigin() const -> const core::double3 & {
        return mOrigin;
    }

    auto World::SetActorWorldPose( const entt::entity entity, const core::double3 &position, const core::quat &rotation, const core::float3 &scale ) -> void {
        auto basis{ core::float3x3{ glm::mat3_cast( rotation ) } };
        basis[0] *= scale.x;
        basis[1] *= scale.y;
        basis[2] *= scale.z;

        const TransformPose world{ .mPosition = position, .mBasis = basis };
        const auto *relation{ mRegistry.try_get<RelationComponent>( entity ) };
        const auto *parent{ relation && relation->HasParent() ? FindByID( *relation->GetParent() ) : nullptr };
        const auto local{ parent ? parent->GetComponent<TransformComponent>().GetWorldPose().ToLocal( world ) : world };

        mRegistry.get<TransformComponent>( entity ).SetLocalPose( local.mPosition, local.mBasis );
    }

    auto World::GetGeometryChanges() const -> const eastl::shared_ptr<GeometryChanges> & {
        return mGeometryChanges;
    }

    auto World::GetGeometryCache() const -> eastl::shared_ptr<graphics::SceneGeometryCache> & {
        return mGeometryCache;
    }

    auto World::GetRenderState() const -> core::Ref<graphics::WorldRenderState> {
        if ( mRenderState.IsEmpty() ) {
            mRenderState = core::Ref<graphics::WorldRenderState>::New( this );
        }

        return mRenderState;
    }
}// namespace mikoto::scene
