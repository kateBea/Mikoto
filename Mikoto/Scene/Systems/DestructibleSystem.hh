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


#ifndef MIKOTO_SCENE_SYSTEMS_DESTRUCTIBLE_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_DESTRUCTIBLE_SYSTEM_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Assets/AssetModel.hh>
#include <Assets/Fracture.hh>
#include <Assets/Prefab.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/Material.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/DestructibleComponent.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /**
     * Shows what broke. The pieces of a broken actor are render parts of it ( World::CreateRenderPart ), one for each
     * piece and material, and its own mesh isn't drawn meanwhile. Physics says where they are
     * ( DestructibleComponent::mState ). It also puts the prefabs in the world that belong to breaking: dust, sounds, decals.
     */
    class DestructibleSystem final : public WorldSystem {
    public:
        /** Makes the meshes of the pieces before they are needed. */
        auto Update( WorldFrame &frame ) -> void override;

        /** After physics: moves the pieces, and makes them where something broke. */
        auto LateUpdate( WorldFrame &frame ) -> void override;

        auto OnClear( World &world ) -> void override;
        auto OnActorDestroying( World &world, Actor &actor ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

        /** The meshes that the pieces of an actor stand for: its own, and those of the actors under it. */
        MKT_NODISCARD static auto CollectMeshes( const World &world, entt::entity entity, bool includesChildren ) -> eastl::vector<entt::entity>;

    private:
        // [Internal types]
        struct Part {
            entt::entity mEntity{ entt::null };
            core::u32 mPiece{};
        };

        /** The pieces of an actor in the world. */
        struct Pieces {
            eastl::shared_ptr<const asset::Fracture> mFracture{};
            filesystem::Path mInsideMaterial{};
            bool mIncludesChildren{};
            eastl::vector<Part> mParts{};
            eastl::vector<core::u32> mFirstParts{}; // by piece, and the end
            eastl::vector<entt::entity> mReplaced{};

            // What was shown last.
            core::u32 mRevision{};
            core::f32 mSpread{};
            eastl::vector<DestructibleIsland> mShown{};
            TransformPose mOwner{};
        };

        /** A prefab that goes away again. */
        struct Effect {
            core::u64 mActor{};
            core::f32 mSeconds{};
        };

    private:
        // [Internal usage]
        auto BuildPieces( World &world, entt::entity owner, const DestructibleComponent &component ) -> void;
        auto RemovePieces( World &world, Pieces &pieces ) -> void;

        /** True if anything moved. */
        auto PlacePieces( World &world, entt::entity owner, const DestructibleComponent &component, Pieces &pieces ) -> bool;

        auto PlayEffects( World &world, core::f32 delta ) -> void;

        MKT_NODISCARD auto GetModel( const eastl::shared_ptr<const asset::Fracture> &fracture ) -> asset::ModelHandle;
        MKT_NODISCARD auto LoadPrefab( const filesystem::Path &path ) -> const asset::Prefab *;

    private:
        ankerl::unordered_dense::map<entt::entity, Pieces> mPieces{};

        /** One node per section; actors with the same pieces share it. */
        struct PieceModel {
            eastl::shared_ptr<const asset::Fracture> mFracture{};
            asset::ModelHandle mModel{};
        };

        eastl::vector<PieceModel> mModels{};

        ankerl::unordered_dense::map<eastl::string, eastl::unique_ptr<asset::Prefab>> mPrefabs{};
        eastl::vector<Effect> mEffects{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_DESTRUCTIBLE_SYSTEM_HH
