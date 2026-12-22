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

#ifndef MIKOTO_SCENE_WORLD_HH
#define MIKOTO_SCENE_WORLD_HH

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/numeric_limits.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <yaml-cpp/yaml.h>

#include <Animation/AnimationWorld.hh>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Serializer.hh>
#include <Core/Types.hh>

#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/TonemapModule.hh>
#include <Renderer/Text/Font.hh>

#include <Scene/ActorArchive.hh>
#include <Physics/ContactEvents.hh>
#include <Physics/PhysicsWorldDescription.hh>

#include <Scene/CameraShake.hh>
#include <Scene/Component.hh>
#include <Scene/DebugDraw.hh>
#include <Scene/Actor.hh>
#include <Scene/Utility.hh>
#include <Scene/WaterSurface.hh>
#include <Scene/WorldPartition.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::physics {
    class PhysicsSceneBridge;
    class PhysicSystem;
}// namespace mikoto::physics

namespace mikoto::renderer {
    class ISceneRenderer;
    class WorldRenderState;
    struct SceneGeometryCache;
}// namespace mikoto::renderer

namespace mikoto::scene {

    inline constexpr core::usize kNoTransformParent{ eastl::numeric_limits<core::usize>::max() };

    enum class EnvironmentLightingSource : core::u8 {
        eEnvironmentMap,
        eSceneLightsOnly,
        eAtmosphere
    };

    /** A script class named by a scene or the project: its language ( CSharp, Lua,
     * Cpp ), source ( project-relative ) and class, as behaviour slots name theirs.
     */
    struct GameClassReference {
        eastl::string mLanguage{};
        eastl::string mSource{};
        eastl::string mClass{};

        MKT_NODISCARD auto IsEmpty() const -> bool {
            return mSource.empty();
        }

        auto operator==( const GameClassReference & ) const -> bool = default;
    };

    /** A scene's own GameMode and GameState classes ( Unreal's World Settings override ); empty
     * ones fall back to the project's defaults.
     */
    struct SceneGameRules {
        GameClassReference mGameMode{};
        GameClassReference mGameState{};

        auto operator==( const SceneGameRules & ) const -> bool = default;
    };

    struct ActorCreateInfo {
        Actor *mRoot{};
        eastl::string mName{};
        asset::ModelHandle mModel{};
        asset::AssetRef<asset::Model> mModelAsset{};

        ActorType mEntityType{ ActorType::eEmpty };

        // Light config
        renderer::LightType mLightType{ renderer::LightType::eDirectional };

        // Text config
        renderer::FontHandle mFont{};
        bool mIsWorldText{ false };

        core::f32 mTextSize{ 12.0f };
        core::f32 mTextSpacing{ 1.0f };
        eastl::string mInitialContents{};

        // PostProcess material

        // Requested identity: streamed cells restore the GUIDs their actors had, so references
        // to them survive an unload and reload. Zero, or a GUID in use, gets a new one.
        core::u64 mGuid{};

        auto SetRoot( Actor *root ) -> ActorCreateInfo &;
        auto SetName( eastl::string_view name ) -> ActorCreateInfo &;
        auto SetModel( asset::ModelHandle modelMesh ) -> ActorCreateInfo &;
    };

    /** Snapshot of a model creation command, read on the scene thread. */
    struct ModelCreationProgress {
        eastl::string mError{};
        core::usize mNextMesh{};
        asset::AssetRef<asset::Model> mReference{};
        asset::AssetState mState{ asset::AssetState::eUnloaded };
    };

    struct WorldStatistics {
        core::usize mEntityCount{ 0 };
        core::usize mMeshCount{ 0 };
        core::usize mLightCount{ 0 };

        core::usize mCameraCount{ 0 };
        core::usize mTextCount{ 0 };

        // Physics.
        core::usize mRigidBodyCount{ 0 };
        core::usize mColliderCount{ 0 };

        // Lights by type.
        core::usize mSpotLightCount{ 0 };
        core::usize mPointLightCount{ 0 };
        core::usize mDirectionalLightCount{ 0 };

        core::usize mScriptCount{ 0 };
        core::usize mParticleEmitterCount{ 0 };
        core::usize mAudioSourceCount{ 0 };
    };

    // Parents precede children. Dirty flags enter as local changes and leave as
    // world changes; the caller supplies fresh local flags before each update.
    // This pass touches only contiguous arrays, without ECS or hierarchy lookups.
    /** @brief The scene's sun as the renderer uses it. */
    struct SunLight {
        core::float3 mDirection{};// Toward the sun, unit length.
        core::float3 mIlluminance{}; // Color times illuminance, in lux ( IlluminanceToShader for shaders ).
        core::u32 mGuid{};
    };

    class World final : public core::ISerializable, public core::RevisionTracked {
    public:
        // Observers retain the signal, not the scene. Connections can therefore
        // be released safely after a workspace destroys its previous scene.
        using HierarchySignal = entt::sigh<void( bool )>;

        // Camera-relative rendering: the origin stays within this distance of
        // the camera, on a grid of this size. A power-of-two grid keeps textures and spectra
        // that tile at a power-of-two size continuous across a shift.
        static constexpr core::f64 kOriginGrid{ 1024.0 };
        static constexpr core::f64 kOriginRecenterDistance{ 2048.0 };

        /** New scenes save as raw YAML unless compression is requested; loading adopts the file's encoding. */
        explicit World( eastl::string_view name = "New World", bool compressOnSave = false );

        auto Update( core::f32 timeStep ) -> void;

        auto UpdateStreamingView( const void *owner, const Camera &camera, bool retainDistant = false ) const -> void;

        auto SetEnvironmentLightingSource( EnvironmentLightingSource source ) -> void;

        auto SetToneMapping( renderer::ToneMapper type ) -> void;
        auto SetAtmosphereSettings( const renderer::AtmosphereSettings &settings ) -> void;

        auto SetState( WorldState state ) -> void;
        auto SetName( eastl::string_view name ) -> void;

        // Highlight a subtree only when its root changes. Entity creation and
        // destruction maintain membership without scanning the scene each frame.
        auto SetHighlightRoot( core::u64 uniqueID ) -> void;
        auto SetHighlightRoots( const eastl::vector<core::u64> &roots ) -> void;
        auto SetCompressionEnabled( bool enabled ) -> void override;

        template<typename ActorFunction>
        auto ApplyToChildren( Actor *parent, const ActorFunction &callable ) -> void;

        template<typename Callback, typename... ComponentTypes>
        auto ForAll( const Callback &c ) -> void;

        template<typename Callback, typename... ComponentTypes>
        auto ForEachGroup( const Callback &c ) -> void;

        auto PushActor( eastl::string_view name ) -> void;
        auto PushActor( const ActorCreateInfo &createInfo = {} ) -> void;

        auto OnViewPortResize( core::f32 width, core::f32 height ) -> void;

        auto Deserialize( const filesystem::Path &filename ) -> void override;
        auto Serialize( const filesystem::Path &filename ) const -> void override;

        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        auto MoveActorInHierarchy( core::u64 entityID, core::u64 targetID ) -> void;

        auto RemoveActor( core::u64 uniqueID ) -> void;

        /** Removes an actor and its transform children now, instead of at the next update as
         * RemoveActor does. For editor undo between frames, so the same GUIDs can be restored
         * at once ( LoadCell ). Queued work for the removed actors is dropped at the next update.
         * @return false when no actor has @p uniqueID.
         */
        auto RemoveActorNow( core::u64 uniqueID ) -> bool;

        /** Runs the removals RemoveActor queued, now. Editor undo calls it between frames
         * before restoring actors, so a queued removal cannot hit a restored GUID later.
         */
        auto ApplyQueuedRemovals() -> void;

        /** Cancels a queued PushActor that requested @p uniqueID ( ActorCreateInfo::mGuid ),
         * with the meshes its model would still publish. For editor undo of a creation that
         * has not happened yet ( a model still streaming ).
         * @return true when queued work was cancelled.
         */
        auto CancelQueuedActor( core::u64 uniqueID ) -> bool;

        auto NotifyHierarchyChanged( bool structureChanged ) -> void;

        auto Clear() -> void;

        auto SetActorGroup( core::u64 entityID, core::u64 groupID ) -> void;
        auto SetLocalTransform( core::u64 entityID, const core::float4x4 &local, bool transformChildren = true ) -> void;

        /** Places an actor at an absolute world pose ( physics write-back ): the local pose is
         * solved against the parent's cached world pose, in double precision.
         */
        auto SetActorWorldPose( entt::entity entity, const core::double3 &position, const core::quat &rotation, const core::float3 &scale = core::float3{ 1.0f } ) -> void;

        /** The point every float world matrix is relative to ( TransformComponent::GetWorldTransform ).
         * Moving it republishes every world matrix at the next transform update, moves CPU
         * particles with it and bumps the origin revision, which renderers watch.
         */
        auto SetOrigin( const core::double3 &origin ) -> void;

        /** Moves the origin to the grid point nearest @p focus ( an absolute position, usually
         * the active camera's ) once the focus is farther than kOriginRecenterDistance from it.
         * @return New origin minus old: zero when the origin stayed. Float positions kept
         * relative to the origin outside the world ( an editor camera ) move by minus this.
         */
        auto FollowOrigin( const core::double3 &focus ) -> core::double3;

        /** Instantiates a captured cell with its actors' identities restored. Throws, leaving
         * the world unchanged, when the cell cannot load.
         * @return The GUIDs of the cell's root actors.
         */
        auto LoadCell( const ActorArchive &cell ) -> eastl::vector<core::u64>;

        /** Adds a scene's actors beside the live ones, keeping their saved ids, as Unreal streams
         * a level into a world. With @p applySettings the world also takes the
         * scene's name, lighting, atmosphere, tone mapping, partition, physics and game rules:
         * opening a level. Throws, leaving the world unchanged, when the scene does not load or
         * shares an actor id with a live actor.
         * @return The scene's root actor ids.
         */
        auto AddScene( const YAML::Node &document, const filesystem::Path &path, bool applySettings ) -> eastl::vector<core::u64>;

        /** The scene's own GameMode and GameState, saved with it. */
        auto SetGameRules( const SceneGameRules &rules ) -> void;

        /** Grid and streaming distances, saved with the scene. */
        auto SetPartitionSettings( const WorldPartitionSettings &settings ) -> void;

        /** How fast time runs outside Idle ( scripts' Time.TimeScale ): 0 pauses animation,
         * physics and Update's step, 1 is real time. Going back to Idle resets it to 1.
         */
        auto SetTimeScale( core::f32 scale ) -> void;

        /** Runs every system's FixedUpdate; the physics system calls it before each step. */
        auto RunFixedUpdate( WorldFrame &frame, core::f32 step ) -> void;

        /** Dimension, engine and capabilities of the scene's physics, saved with the scene. A
         * change of engine or capabilities rebuilds the physics world at the next update.
         */
        auto SetPhysicsSettings( const physics::PhysicsSceneSettings &settings ) -> void;

        /** Set by the world's physics system while it is attached. */
        auto SetPhysics( physics::PhysicsSceneBridge *physics ) -> void;

        /** Recomputes world matrices from local ones in parent-first order. Physics calls it
         * after writing body poses back.
         */
        auto UpdateWorldTransformations() -> void;

        MKT_NODISCARD auto GetOrigin() const -> const core::double3 &;

        /** Increments on every origin move. */
        MKT_NODISCARD auto GetOriginRevision() const -> core::u64;

        MKT_NODISCARD auto HasGpuParticleSimulators() const -> bool;

        MKT_NODISCARD auto GetEnvironmentIntensity() const -> core::f32;
        MKT_NODISCARD auto GetSkyLight() const -> const SkyLightComponent *;
        MKT_NODISCARD auto GetEnvironmentLightingSource() const -> EnvironmentLightingSource;
        MKT_NODISCARD auto GetAtmosphereSettings() const -> const renderer::AtmosphereSettings &;

        /**
         * @brief The directional light that is the sun, for the atmosphere, clouds and shadows alike.
         *
         * The atmosphere's chosen actor while it is an active directional light; else the
         * brightest active one, the lowest GUID breaking ties. A dark light is never chosen
         * automatically ( an imported glTF "SUN" often comes at intensity 0 ). None when no
         * directional light is lit.
         */
        MKT_NODISCARD auto FindSunLight() const -> eastl::optional<SunLight>;

        MKT_NODISCARD auto GetToneMapping() const -> renderer::ToneMapper;
        MKT_NODISCARD auto GetEnvironmentMaterial() const -> material::MaterialHandle;

        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        /** Canonical save destination: .mktscn or .mktscn.zst according to this scene's setting. */
        MKT_NODISCARD auto GetSavePath( const filesystem::Path &filename ) const -> filesystem::Path;
        MKT_NODISCARD auto SerializeText( const filesystem::Path &filename, bool copyMaterials = false ) const -> eastl::string;

        /**
         * Captures a connected hierarchy without allocating another world or writing assets.
         * The archive shares material resources and owns its component records.
         * Captured groups become a transformable actor root; detached members retain
         * their relative poses and nested organizational groups remain intact.
         *
         * @param root Actor owned by this world, including transform children and group members.
         * @return Independent archive with internal references and an unparented root.
         */
        MKT_NODISCARD auto CaptureHierarchy( const Actor &root ) const -> ActorArchive;

        /** The hierarchies under @p roots as one document, identities kept: a streamed cell.
         * Materials the cell uses are retained by the archive.
         */
        MKT_NODISCARD auto CaptureCell( eastl::span<const core::u64> roots ) const -> ActorArchive;

        MKT_NODISCARD auto GetGameRules() const -> const SceneGameRules &;

        MKT_NODISCARD auto GetPartitionSettings() const -> const WorldPartitionSettings &;

        /** The cells of this world while it plays with partitioning enabled. */
        MKT_NODISCARD auto GetPartition() -> WorldPartition &;
        MKT_NODISCARD auto GetPartition() const -> const WorldPartition &;

        /** The cooked cells this world was loaded with, read by WorldPartition::Build. */
        MKT_NODISCARD auto GetCookedCells() const -> const eastl::optional<CookedCells> &;

        /**
         * Appends archived actors with fresh IDs, then reconnects their internal references.
         * World settings and existing actors are retained; failed creation rolls back new actors.
         *
         * @param archive Captured or loaded single-root hierarchy, borrowed during this call.
         * @param parent Destination parent, or null to create a world root.
         * @param rootTransform Optional replacement local transform relative to parent.
         * @return Root owned by this world, valid until it is destroyed.
         */
        MKT_NODISCARD auto InstantiateHierarchy( const ActorArchive &archive, Actor *parent = nullptr, const eastl::optional<core::float4x4> &rootTransform = {} ) -> Actor *;

        MKT_NODISCARD auto GetHierarchySignal() const -> eastl::shared_ptr<HierarchySignal>;
        MKT_NODISCARD auto GetGeometryCache() const -> eastl::shared_ptr<renderer::SceneGeometryCache> &;

        /** Retrieves this world's persistent render data, creating CPU caches on first use.
         * Call on the render thread after world updates are synchronized; GPU allocation stays lazy.
         * Clear/reload replaces the state, while retained references keep the old resources alive.
         *
         * @return Owning reference shared by all renderers viewing this world.
         */
        MKT_NODISCARD auto GetRenderState() const -> core::Ref<renderer::WorldRenderState>;

        MKT_NODISCARD auto ReparentActor( core::u64 entityID, core::u64 parentID ) -> bool;

        MKT_NODISCARD auto IsPlaying() const -> bool;

        /** The world's clock; only Update advances it, so every view samples the same time. */
        MKT_NODISCARD auto GetTime() const -> const WorldTime &;

        MKT_NODISCARD auto GetTimeScale() const -> core::f32;

        /** The contacts the physics steps reported since the last update, collected once for
         * every system at the start of Update; empty outside Play.
         */
        MKT_NODISCARD auto GetContactEvents() const -> eastl::span<const physics::ContactEvent>;

        /** True while an archive or document is being instantiated; component observers
         * skip work the loader finishes itself.
         */
        MKT_NODISCARD auto IsLoadingActorArchive() const -> bool;

        /** The wind of this world, refreshed by its wind system every update. Gameplay adds
         * emitters through GetWind(); renderers and physics sample GetWindField().
         */
        MKT_NODISCARD auto GetWind() -> WindField &;
        MKT_NODISCARD auto GetWindField() const -> const WindField &;

        /** Lines scripts draw while testing ( Debug.DrawLine ), expired at the start of each
         * update and cleared when Play stops; the editor's overlay shows them.
         */
        MKT_NODISCARD auto GetDebugDraw() -> DebugDrawList &;
        MKT_NODISCARD auto GetDebugDraw() const -> const DebugDrawList &;

        /** The camera shakes playing in Play and their sum for the main camera this frame, which
         * the game views add to its view ( CameraShakeSystem ); cleared when Play stops.
         */
        MKT_NODISCARD auto GetCameraShakes() -> CameraShakePlayer &;
        MKT_NODISCARD auto GetCameraShakes() const -> const CameraShakePlayer &;

        /** FFT water surfaces the renderer read back, for buoyancy ( a thread-safe cache ). */
        MKT_NODISCARD auto GetWaterSurfaces() const -> const WaterSurfaceSnapshots &;
        MKT_NODISCARD auto IsSimulating() const -> bool;

        MKT_NODISCARD auto GetWorldStats() const -> const WorldStatistics&;

        MKT_NODISCARD auto FindByID( core::u64 uniqueID ) -> Actor *;
        MKT_NODISCARD auto FindByHandle( entt::entity handle ) -> Actor *;
        MKT_NODISCARD auto FindFirstByName( eastl::string_view name ) -> Actor *;

        MKT_NODISCARD auto DuplicateActor( Actor *other ) -> Actor *;

        MKT_NODISCARD auto FindByID( core::u64 uniqueID ) const -> const Actor *;

        MKT_NODISCARD auto FindFirstByName( eastl::string_view name ) const -> const Actor *;

        /** The active main camera the game shows, the lowest id when several are marked; null without one. */
        MKT_NODISCARD auto GetMainCamera() const -> const Actor *;

        MKT_NODISCARD auto ExistsByID( core::u64 uniqueID ) -> bool;
        MKT_NODISCARD auto ExistsByName( eastl::string_view name ) -> bool;

        MKT_NODISCARD auto GetActorGroup( core::u64 entityID ) const -> core::u64;
        MKT_NODISCARD auto GetHierarchyParent( core::u64 entityID ) const -> core::u64;
        MKT_NODISCARD auto CreateGroup( eastl::string_view name, Actor *container = nullptr ) -> Actor *;

        MKT_NODISCARD auto CreateActor( eastl::string_view name ) -> Actor *;
        MKT_NODISCARD auto CreateActor( Actor *root, eastl::string_view name ) -> Actor *;
        MKT_NODISCARD auto CreateActor( const ActorCreateInfo &createInfo = {} ) -> Actor *;

        /** The scene's physics: the bridge to its physics world, null without one. */
        MKT_NODISCARD auto GetPhysics() const -> physics::PhysicsSceneBridge *;

        MKT_NODISCARD auto GetPhysicsSettings() const -> const physics::PhysicsSceneSettings &;

        /** The animators of this world; component animator IDs are local to it. */
        MKT_NODISCARD auto GetAnimation() -> animation::AnimationWorld &;
        MKT_NODISCARD auto GetAnimation() const -> const animation::AnimationWorld &;

        MKT_NODISCARD auto GetRootActors() const -> const ankerl::unordered_dense::set<Actor *> &;

        MKT_NODISCARD auto GetActorCount() const -> core::usize;
        MKT_NODISCARD auto GetName() const -> eastl::string_view;
        MKT_NODISCARD auto GetRegistry() const -> const entt::registry &;
        MKT_NODISCARD auto GetGeometryChanges() const -> const eastl::shared_ptr<GeometryChanges> &;
        MKT_NODISCARD auto GetModelCreationProgress( core::u64 rootID ) const -> eastl::optional<ModelCreationProgress>;

        /** Whether queued actors are still being created ( models expand over several frames ). */
        MKT_NODISCARD auto HasPendingActorCommands() const -> bool;
        MKT_NODISCARD auto GetActors() const -> const ankerl::unordered_dense::map<core::u64, eastl::unique_ptr<Actor>> &;

        MKT_NODISCARD auto GetRegistry() -> entt::registry &;

        /** A scene file for AddScene: decoded, with its relative asset paths made absolute.
         * Touches no world, so it runs on any thread. Throws when the file cannot be read.
         */
        MKT_NODISCARD static auto ReadSceneDocument( const filesystem::Path &path ) -> YAML::Node;

        /** Process-wide: scenes loaded from now on leave their streamed hierarchies in cooked cell
         * files when the scene has a current cook ( WorldPartition::Cook ). The runtime enables it;
         * the editor always loads whole scenes.
         */
        static auto SetCookedCellsEnabled( bool enabled ) -> void;

        static auto ConvertSceneAssetPaths( YAML::Node node, const filesystem::Path &sceneFile, bool relative ) -> void;

        ~World() override;

    private:
        // [Internal types]
        struct ActorCommand {
            enum class Type {
                eCreate,
                eDestroy
            };

            Type mType{ Type::eCreate };
            ActorCreateInfo mCreateInfo{};

            core::u64 mEntityID{};
            core::u64 mParentID{};
            core::u64 mModelRootID{};
            core::u64 mAnimatorID{};

            // A model created over several frames.
            core::usize mNextMesh{};
            asset::AssetHandle<asset::Model> mModelRequest{};

            bool mFailureReported{};
        };

        // How a document enters the world: as the whole scene, as a prefab instance ( new
        // identities, one root ), or as a streamed cell ( restored identities, references to
        // loaded actors outside the cell kept ).
        enum class ActorDocumentMode : core::u8 {
            eReplace,
            ePrefab,
            eCell,
        };

        struct StreamingView {
            const void *mOwner{};
            core::float3 mPosition{};
            core::f32 mRange{};
            std::chrono::steady_clock::time_point mLastSeen{};
        };

        struct ImportedMaterials {
            asset::ModelHandle mModel{};
            ankerl::unordered_dense::map<core::u64, material::MaterialHandle> mMaterials{};
        };

    private:
        // [Internal usage]
        auto LoadActorDocument( const YAML::Node &data, const filesystem::Path &sourcePath,
            const eastl::vector<material::MaterialHandle> *materials, ActorDocumentMode mode,
            Actor *parent = nullptr, const eastl::optional<core::float4x4> &rootTransform = {},
            eastl::vector<core::u64> *createdRoots = nullptr ) -> Actor *;

        auto CollectEntityCommands() -> void;
        auto ProcessPendingCommands() -> void;
        auto ProcessDestroyCommands() -> void;

        auto UpdateMeshResidency() -> void;
        auto ResumeModelCreation( core::u64 rootID, const asset::AssetRef<asset::Model> &reference, core::usize nextMesh ) -> void;

        auto RunSystems( WorldPhase phase, WorldFrame &frame ) -> void;

        auto OnRigidBodyAdded( entt::registry &reg, entt::entity e ) -> void;
        auto OnAnimatorRemoved( entt::registry &reg, entt::entity e ) -> void;

        auto OnColliderRemoved( entt::registry &reg, entt::entity e ) -> void;
        auto OnRigidBodyRemoved( entt::registry &reg, entt::entity e ) -> void;
        template<typename Collider>
        auto OnColliderAdded( entt::registry &reg, entt::entity e ) -> void;

        auto BindGeometryChanges( entt::registry &registry, entt::entity entity ) -> void;
        auto OnGeometryDataChanged( entt::registry &registry, entt::entity entity ) -> void;
        auto OnTransformStorageChanged( entt::registry &registry, entt::entity entity ) -> void;
        auto OnGeometryMembershipChanged( entt::registry &registry, entt::entity entity ) -> void;

        auto RebuildTransformOrder() -> void;

        auto WorkerDestroyActor( core::u64 entityID ) -> void;
        auto WorkerCreateActor( const ActorCreateInfo &info ) -> void;

        auto CreateActorDefault( const ActorCreateInfo &info ) -> Actor *;
        auto SetupModelNode( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void;
        auto SetupMeshComponent( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void;
        auto SetupCameraComponent( Actor *entity, const asset::ModelCameraDescription &description ) -> void;
        auto AddSingleActorWithRoot( Actor *root, asset::ModelHandle model, core::i32 index, core::u64 animatorID = 0 ) -> void;

        MKT_NODISCARD auto ResolveCommandModel( ActorCommand &command ) -> asset::ModelHandle;
        MKT_NODISCARD auto ProcessCreateCommand( ActorCommand &command, core::usize &created ) -> bool;

        MKT_NODISCARD auto IsMeshResidencyRequired( entt::entity entity, const MeshComponent &mesh,
            const TransformComponent &transform, const TagComponent &tag ) const -> bool;

        MKT_NODISCARD auto DestroyActorSingle( core::u64 entityID ) -> bool;
        MKT_NODISCARD auto CreateActorSingle( const ActorCreateInfo &createInfo ) -> Actor *;
        MKT_NODISCARD auto WouldCreateHierarchyCycle( core::u64 entityID, core::u64 parentID ) const -> bool;

        MKT_NODISCARD static auto UpdateWorldTransforms(
            eastl::span<const core::usize> parents,
            eastl::span<const TransformPose> localPoses,
            eastl::span<TransformPose> worldPoses,
            eastl::span<core::u8> dirty ) -> core::usize;

    private:
        bool mLoadingActorArchive{};

        eastl::string mName{};
        bool mCompressionEnabled{};
        // Outlives registry storage; detached component copies hold weak bindings.
        eastl::shared_ptr<GeometryChanges> mGeometryChanges{ eastl::make_shared<GeometryChanges>() };
        // Declared before the registry so animator removal callbacks can always reach it.
        animation::AnimationWorld mAnimation{};

        WindField mWind{};
        DebugDrawList mDebugDraw{};
        CameraShakePlayer mCameraShakes{};
        WaterSurfaceSnapshots mWaterSurfaces{};

        entt::registry mRegistry{};
        WorldState mWorldState{ WorldState::eIdle };

        // Keep entity IDs that configure the scene

        renderer::AtmosphereSettings mAtmosphereSettings{};
        renderer::ToneMapper mToneMapping{ renderer::ToneMapper::eAgX };

        EnvironmentLightingSource mEnvironmentLightingSource{ EnvironmentLightingSource::eEnvironmentMap };

        physics::PhysicsSceneBridge *mPhysics{};

        WorldTime mTime{};
        core::f32 mTimeScale{ 1.0f };
        eastl::vector<physics::ContactEvent> mContactEvents{};

        // Installed from WorldSystemRegistry at construction, run by phase in Update.
        eastl::vector<eastl::unique_ptr<WorldSystem>> mSystems{};

        // Deletion and creation is deferred until we call update
        mutable std::mutex mCommandQueueMutex{};
        eastl::vector<ActorCommand> mEntityCommands{};
        eastl::vector<ActorCommand> mPendingEntityCommands{};

        core::u64 mCommandGeneration{};
        bool mProcessingEntityCommands{};

        // Unique because iterators are invalidated on resize
        ankerl::unordered_dense::map<core::u64, eastl::unique_ptr<Actor>> mEntities{};

        // Entities with no parent
        // used to calculate hierarchical transform
        ankerl::unordered_dense::set<Actor *> mRootEntities{};
        SceneGameRules mGameRules{};

        // Parallel arrays in parent-first order. Entity handles remain valid
        // across EnTT storage compaction; component pointers would not.
        eastl::vector<core::u8> mTransformDirty{};
        eastl::vector<core::usize> mTransformParents{};
        eastl::vector<entt::entity> mTransformEntities{};
        eastl::vector<TransformPose> mLocalPoses{};
        eastl::vector<TransformPose> mWorldPoses{};

        core::double3 mOrigin{};
        core::u64 mOriginRevision{};
        bool mTransformOrderDirty{ true };

        WorldPartitionSettings mPartitionSettings{};
        physics::PhysicsSceneSettings mPhysicsSettings{};
        WorldPartition mPartition{};
        eastl::optional<CookedCells> mCookedCells{};
        static inline std::atomic<bool> sCookedCellsEnabled{};
        mutable eastl::shared_ptr<renderer::SceneGeometryCache> mGeometryCache{};
        mutable core::Ref<renderer::WorldRenderState> mRenderState{};

        // Asset streaming
        mutable eastl::vector<StreamingView> mStreamingViews{};
        std::chrono::steady_clock::time_point mResidencyUpdate{};

        // Scene-owned so Play edits cannot mutate the editor scene's materials.
        ankerl::unordered_dense::map<const asset::Model *, ImportedMaterials> mImportedMaterials{};

        core::u64 mHighlightRoot{};
        eastl::vector<core::u64> mHighlightRoots{};
        eastl::vector<core::u64> mHighlightPending{};
        ankerl::unordered_dense::set<core::u64> mHighlightedEntities{};
        ankerl::unordered_dense::set<core::u64> mNextHighlightedEntities{};

        bool mHighlightsDirty{ false };
        eastl::shared_ptr<HierarchySignal> mHierarchySignal{};

        // This is updated from when we create/destroy entities
        WorldStatistics mStatistics{};
    };

    using WorldHandle = core::Ref<World>;
}// namespace mikoto::scene

#include <Scene/World.inl>

#endif// MIKOTO_SCENE_WORLD_HH
