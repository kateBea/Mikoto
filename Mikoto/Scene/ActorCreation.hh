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

#ifndef MIKOTO_SCENE_ACTOR_CREATION_HH
#define MIKOTO_SCENE_ACTOR_CREATION_HH

#include <mutex>

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/Material.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Modules/Gui/Font.hh>

#include <Scene/Actor.hh>

namespace mikoto::scene {

    class World;

    /** What a new actor is, and what it starts with. */
    struct ActorCreateInfo {
        Actor *mRoot{};
        eastl::string mName{};
        asset::ModelHandle mModel{};
        asset::AssetRef<asset::Model> mModelAsset{};

        ActorType mEntityType{ ActorType::eEmpty };

        /** Light config */
        graphics::LightType mLightType{ graphics::LightType::eDirectional };

        // Text config
        graphics::FontHandle mFont{};
        bool mIsWorldText{ false };

        core::f32 mTextSize{ 12.0f };
        core::f32 mTextSpacing{ 1.0f };
        eastl::string mInitialContents{};

        // PostProcess material

        /**
         * Requested identity: streamed cells restore the GUIDs their actors had, so references
         * to them survive an unload and reload. Zero, or a GUID in use, gets a new one.
         */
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

    /** A loaded model whose actors are being created. */
    struct ModelExpansion {
        eastl::string mName{};
        core::usize mCreated{};
        core::usize mTotal{};
    };

    /**
     * Creates a world's actors from descriptions: at once, or queued. Queued creations and removals
     * run at the start of the world's update. A model becomes one actor per mesh under a root that
     * exists from the first frame; loading and creating its meshes is spread over the frames after.
     * Push, Remove, Resume and Cancel may be called from any thread.
     */
    class ActorCreation {
    public:
        explicit ActorCreation( World &world );

        ActorCreation( const ActorCreation & ) = delete;
        auto operator=( const ActorCreation & ) -> ActorCreation & = delete;

        /** Runs the queue within the frame's budget. */
        auto Process() -> void;

        auto Clear() -> void;

        /** Runs only the queued removals. */
        auto ApplyRemovals() -> void;

        auto Remove( core::u64 actorID ) -> void;

        /** Queues a creation under @p parentID, 0 for a root; the description's own root is ignored. */
        auto Push( const ActorCreateInfo &info, core::u64 parentID ) -> void;

        /** Queues the rest of a model whose root exists, from its mesh @p nextMesh. */
        auto Resume( core::u64 rootID, const asset::AssetRef<asset::Model> &reference, core::usize nextMesh ) -> void;

        /** Gives @p actor a model's mesh and the material it was imported with, unless it has one. */
        auto AttachMesh( Actor &actor, asset::ModelHandle model, core::i32 index ) -> void;

        /** Forgets the imported materials of each model for which @p isUnused is true. */
        auto ReleaseModels( const eastl::function<bool( const asset::Model * )> &isUnused ) -> void;

        /** Drops a queued creation; true when there was one. */
        auto Cancel( core::u64 actorID ) -> bool;

        /** Creates an actor now, with every mesh of its model. */
        MKT_NODISCARD auto Create( const ActorCreateInfo &info ) -> Actor *;

        MKT_NODISCARD auto HasPending() const -> bool;

        /** The models whose actors are being created. */
        MKT_NODISCARD auto GetExpansions() const -> eastl::vector<ModelExpansion>;

        /** How far the model under @p rootID is; none once it is complete. */
        MKT_NODISCARD auto GetProgress( core::u64 rootID ) const -> eastl::optional<ModelCreationProgress>;

    private:
        // [Internal types]
        struct Command {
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

        struct ImportedMaterials {
            asset::ModelHandle mModel{};
            ankerl::unordered_dense::map<core::u64, material::MaterialHandle> mMaterials{};
        };

    private:
        // [Internal usage]
        auto Collect() -> void;
        auto ProcessRemovals() -> void;

        auto SetupModelNode( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void;
        auto SetupCameraComponent( Actor *entity, const asset::ModelCameraDescription &description ) -> void;
        auto AddMeshActor( Actor *root, asset::ModelHandle model, core::i32 index, core::u64 animatorID = 0 ) -> void;

        MKT_NODISCARD auto ResolveModel( Command &command ) -> asset::ModelHandle;

        /** One step of a creation; true when it is complete. */
        MKT_NODISCARD auto ProcessCreation( Command &command, core::usize &created ) -> bool;

    private:
        World &mWorld;

        // Any thread appends to the first; the scene's thread moves it to the second and runs that.
        mutable std::mutex mMutex{};
        eastl::vector<Command> mIncoming{};
        eastl::vector<Command> mPending{};

        // Changes with Clear, so a queue being run notices that its actors are gone.
        core::u64 mGeneration{};
        bool mProcessing{};

        // Per world, so Play edits cannot change the editor scene's materials.
        ankerl::unordered_dense::map<const asset::Model *, ImportedMaterials> mImportedMaterials{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_ACTOR_CREATION_HH
