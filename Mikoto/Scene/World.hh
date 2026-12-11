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

#include <chrono>
#include <memory>
#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/numeric_limits.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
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
#include <Scene/Component.hh>
#include <Scene/Actor.hh>
#include <Scene/Utility.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::physics {
    class PhysicsWorld;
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
        core::usize mRigidBodyCount{ 0 };
        core::usize mColliderCount{ 0 };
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
    class World final : public core::ISerializable, public core::RevisionTracked {
    public:
        // Observers retain the signal, not the scene. Connections can therefore
        // be released safely after a workspace destroys its previous scene.
        using HierarchySignal = entt::sigh<void( bool )>;

        /** New scenes save as raw YAML unless compression is requested; loading adopts the file's encoding. */
        explicit World( eastl::string_view name = "New World", bool compressOnSave = false );

        auto Update( core::f32 timeStep ) -> void;

        auto UpdateStreamingView( const void *owner, const Camera &camera, bool retainDistant = false ) const -> void;

        auto SetEnvironmentLightingSource( EnvironmentLightingSource source ) -> void;

        auto SetAtmosphereSettings( const renderer::AtmosphereSettings &settings ) -> void;
        auto SetToneMapping( renderer::ToneMapper type ) -> void;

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

        auto DispatchPhysicsEvents() -> void;

        auto RemoveActor( core::u64 uniqueID ) -> void;

        auto NotifyHierarchyChanged( bool structureChanged ) -> void;

        auto Clear() -> void;

        auto SetActorGroup( core::u64 entityID, core::u64 groupID ) -> void;
        auto SetLocalTransform( core::u64 entityID, const core::float4x4 &local, bool transformChildren = true ) -> void;

        MKT_NODISCARD auto HasGpuParticleSimulators() const -> bool;

        MKT_NODISCARD auto GetEnvironmentLightingSource() const -> EnvironmentLightingSource;
        MKT_NODISCARD auto GetSkyLight() const -> const SkyLightComponent *;
        MKT_NODISCARD auto GetEnvironmentIntensity() const -> core::f32;
        MKT_NODISCARD auto GetAtmosphereSettings() const -> const renderer::AtmosphereSettings &;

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

        /** True while an archive or document is being instantiated; component observers
         * skip work the loader finishes itself.
         */
        MKT_NODISCARD auto IsLoadingActorArchive() const -> bool;

        /** The wind of this world, refreshed by its wind system every update. Gameplay adds
         * emitters through GetWind(); renderers and physics sample GetWindField().
         */
        MKT_NODISCARD auto GetWind() -> WindField &;
        MKT_NODISCARD auto GetWindField() const -> const WindField &;
        MKT_NODISCARD auto IsSimulating() const -> bool;

        MKT_NODISCARD auto GetWorldStats() const -> const WorldStatistics&;

        MKT_NODISCARD auto FindByID( core::u64 uniqueID ) -> Actor *;
        MKT_NODISCARD auto FindByHandle( entt::entity handle ) -> Actor *;
        MKT_NODISCARD auto FindFirstByName( eastl::string_view name ) -> Actor *;

        MKT_NODISCARD auto DuplicateActor( Actor *other ) -> Actor *;

        MKT_NODISCARD auto FindByID( core::u64 uniqueID ) const -> const Actor *;
        MKT_NODISCARD auto FindFirstByName( eastl::string_view name ) const -> const Actor *;

        MKT_NODISCARD auto ExistsByID( core::u64 uniqueID ) -> bool;
        MKT_NODISCARD auto ExistsByName( eastl::string_view name ) -> bool;

        MKT_NODISCARD auto GetActorGroup( core::u64 entityID ) const -> core::u64;
        MKT_NODISCARD auto GetHierarchyParent( core::u64 entityID ) const -> core::u64;
        MKT_NODISCARD auto CreateGroup( eastl::string_view name, Actor *container = nullptr ) -> Actor *;

        MKT_NODISCARD auto CreateActor( eastl::string_view name ) -> Actor *;
        MKT_NODISCARD auto CreateActor( Actor *root, eastl::string_view name ) -> Actor *;
        MKT_NODISCARD auto CreateActor( const ActorCreateInfo &createInfo = {} ) -> Actor *;

        MKT_NODISCARD auto GetPhysicsWorld() const -> physics::PhysicsWorld *;

        /** The animators of this world; component animator IDs are local to it. */
        MKT_NODISCARD auto GetAnimation() -> animation::AnimationWorld &;
        MKT_NODISCARD auto GetAnimation() const -> const animation::AnimationWorld &;

        /** Set by the world's physics system while it is attached. */
        auto SetPhysicsWorld( physics::PhysicsWorld *physics ) -> void;

        /** Recomputes world matrices from local ones in parent-first order. Physics calls it
         * after writing body poses back.
         */
        auto UpdateWorldTransformations() -> void;

        MKT_NODISCARD auto GetRootActors() const -> const ankerl::unordered_dense::set<Actor *> &;

        MKT_NODISCARD auto GetName() const -> eastl::string_view;
        MKT_NODISCARD auto GetActorCount() const -> core::usize;
        MKT_NODISCARD auto GetRegistry() const -> const entt::registry &;
        MKT_NODISCARD auto GetGeometryChanges() const -> const eastl::shared_ptr<GeometryChanges> &;
        MKT_NODISCARD auto GetModelCreationProgress( core::u64 rootID ) const -> eastl::optional<ModelCreationProgress>;
        MKT_NODISCARD auto GetActors() const -> const ankerl::unordered_dense::map<core::u64, eastl::unique_ptr<Actor>> &;

        MKT_NODISCARD auto GetRegistry() -> entt::registry &;

        static auto ConvertSceneAssetPaths( YAML::Node node, const filesystem::Path &sceneFile, bool relative ) -> void;

        ~World() override;

    private:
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
            core::usize mNextMesh{};
            asset::AssetHandle<asset::Model> mModelRequest{};
            bool mFailureReported{};
        };

    private:
        MKT_NODISCARD static auto UpdateWorldTransforms(
            eastl::span<const core::usize> parents,
            eastl::span<const core::float4x4> localTransforms,
            eastl::span<core::float4x4> worldTransforms,
            eastl::span<core::u8> dirty ) -> core::usize;

        auto LoadActorDocument( const YAML::Node &data, const filesystem::Path &sourcePath,
            const eastl::vector<material::MaterialHandle> *materials, bool append,
            Actor *parent = nullptr, const eastl::optional<core::float4x4> &rootTransform = {} ) -> Actor *;

        bool mLoadingActorArchive{};

        auto ProcessPendingCommands() -> void;
        auto CollectEntityCommands() -> void;
        auto ProcessDestroyCommands() -> void;

        auto UpdateMeshResidency() -> void;
        auto ResumeModelCreation( core::u64 rootID, const asset::AssetRef<asset::Model> &reference, core::usize nextMesh ) -> void;

        MKT_NODISCARD auto ProcessCreateCommand( ActorCommand &command, core::usize &created ) -> bool;
        MKT_NODISCARD auto ResolveCommandModel( ActorCommand &command ) -> asset::ModelHandle;

        MKT_NODISCARD auto IsMeshResidencyRequired( entt::entity entity, const MeshComponent &mesh,
            const TransformComponent &transform, const TagComponent &tag ) const -> bool;

        MKT_NODISCARD auto DestroyActorSingle( core::u64 entityID ) -> bool;
        MKT_NODISCARD auto WouldCreateHierarchyCycle( core::u64 entityID, core::u64 parentID ) const -> bool;
        MKT_NODISCARD auto CreateActorSingle( const ActorCreateInfo &createInfo ) -> Actor *;

        auto RunSystems( WorldPhase phase, WorldFrame &frame ) -> void;

        auto OnRigidBodyAdded( entt::registry &reg, entt::entity e ) -> void;
        auto OnAnimatorRemoved( entt::registry &reg, entt::entity e ) -> void;

        template<typename Collider>
        auto OnColliderAdded( entt::registry &reg, entt::entity e ) -> void;
        auto OnColliderRemoved( entt::registry &reg, entt::entity e ) -> void;
        auto OnRigidBodyRemoved( entt::registry &reg, entt::entity e ) -> void;

        auto OnTransformStorageChanged( entt::registry &registry, entt::entity entity ) -> void;
        auto OnGeometryMembershipChanged( entt::registry &registry, entt::entity entity ) -> void;
        auto OnGeometryDataChanged( entt::registry &registry, entt::entity entity ) -> void;
        auto BindGeometryChanges( entt::registry &registry, entt::entity entity ) -> void;

        auto RebuildTransformOrder() -> void;

        auto WorkerDestroyActor( core::u64 entityID ) -> void;
        auto WorkerCreateActor( const ActorCreateInfo &info ) -> void;

        auto CreateActorDefault( const ActorCreateInfo &info ) -> Actor *;
        auto SetupModelNode( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void;
        auto SetupCameraComponent( Actor *entity, const asset::ModelCameraDescription &description ) -> void;
        auto SetupMeshComponent( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void;
        auto AddSingleActorWithRoot( Actor *root, asset::ModelHandle model, core::i32 index, core::u64 animatorID = 0 ) -> void;

    private:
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
        eastl::string mName{};
        bool mCompressionEnabled{};
        // Outlives registry storage; detached component copies hold weak bindings.
        eastl::shared_ptr<GeometryChanges> mGeometryChanges{ eastl::make_shared<GeometryChanges>() };
        // Declared before the registry so animator removal callbacks can always reach it.
        animation::AnimationWorld mAnimation{};
        WindField mWind{};
        entt::registry mRegistry{};
        WorldState mWorldState{ WorldState::eIdle };

        // Keep entity IDs that configure the scene

        renderer::AtmosphereSettings mAtmosphereSettings{};
        renderer::ToneMapper mToneMapping{ renderer::ToneMapper::eAces };

        EnvironmentLightingSource mEnvironmentLightingSource{ EnvironmentLightingSource::eEnvironmentMap };

        physics::PhysicsWorld *mPhysicsWorld{};

        WorldTime mTime{};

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

        // Parallel arrays in parent-first order. Entity handles remain valid
        // across EnTT storage compaction; component pointers would not.
        eastl::vector<core::u8> mTransformDirty{};
        eastl::vector<core::usize> mTransformParents{};
        eastl::vector<entt::entity> mTransformEntities{};
        eastl::vector<core::float4x4> mLocalTransforms{};
        eastl::vector<core::float4x4> mWorldTransforms{};

        bool mTransformOrderDirty{ true };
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
