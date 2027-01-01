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

#ifndef MIKOTO_SCENE_MESH_RESIDENCY_HH
#define MIKOTO_SCENE_MESH_RESIDENCY_HH

#include <chrono>
#include <utility>

#include <ankerl/unordered_dense.h>

#include <EASTL/deque.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Assets/Asset.hh>
#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/Material.hh>

#include <Scene/GeometryChanges.hh>

namespace mikoto::material {
    class SurfaceMaterial;
}

namespace mikoto::scene {

    class ActorCreation;
    class Camera;
    class World;

    /**
     * Which models and textures of a world stay loaded: those of meshes in range of a view rendered
     * lately, and those physics, animation or area lights need. Without any view everything stays.
     *
     * It asks for each batch, the meshes that share a model and a material: one of them in range
     * keeps both. The batches follow the world's GeometryChanges, a limited number of meshes a frame.
     */
    class MeshResidency {
    public:
        auto Update( World &world ) -> void;

        /** Tells where a view looks from; each view calls it whenever it renders.
         * @param retainDistant Meshes past the camera's far plane are needed too. */
        auto UpdateView( const void *owner, const Camera &camera, bool retainDistant ) -> void;

        /** Forgets all meshes. The next update finds those of the world again. */
        auto Clear() -> void;

    private:
        // [Internal constants]
        static constexpr core::u32 kNone{ ~core::u32{} };

        // [Internal types]
        using Duration = std::chrono::steady_clock::duration;

        struct View {
            const void *mOwner{};
            core::float3 mPosition{};
            core::f32 mRange{};
            std::chrono::steady_clock::time_point mLastSeen{};
        };

        /** Meshes with the same model and material. */
        struct Batch {
            core::u32 mModel{ kNone }; /**< in mModels; none for meshes that were not loaded from a file */
            core::u32 mPlaceInModel{};
            material::MaterialHandle mMaterial{};
            material::SurfaceMaterial *mSurface{}; /**< mMaterial, where it has textures */

            eastl::vector<entt::entity> mMeshes{};
            eastl::vector<core::float4> mSpheres{}; /**< of each mesh: its center, and its radius or kHiddenRadius */

            core::u32 mPinnedCount{}; /**< meshes that are needed wherever they are */
            core::u32 mNearest{}; /**< the one that was in range last time */
        };

        /** A model file, loaded and let go of once for all of its meshes. */
        struct ModelDemand {
            filesystem::Path mPath{};
            eastl::vector<core::u32> mBatches{};

            core::u32 mMeshCount{};
            core::u32 mHolderCount{}; /**< meshes that have the model */

            asset::ModelHandle mModel{}; /**< what meshes without a model get */
            asset::AssetHandle<asset::Model> mRequest{};
            Duration mLastNeeded{};

            // Where handing out or taking back goes on in the next frame.
            core::u32 mNextBatch{};
            core::u32 mNextMesh{};

            bool mIsWanted{ true };
            bool mIsKept{}; /**< one with an armature: animation reads it without any mesh */
            bool mIsListed{}; /**< in mUnsettled */
        };

        /** What was seen of a mesh when it was looked at last. */
        struct Record {
            const asset::Model *mModel{}; /**< only compared; it may be gone */
            core::u32 mBatch{ kNone };
            core::u32 mPlace{}; /**< in the batch */
            core::u16 mWalk{};
            bool mIsPinned{};
        };

        enum class WalkStage {
            eDone,
            eMeshes, /**< looks at every mesh of the world */
            eRecords, /**< drops the records of those that weren't there */
        };

    private:
        // [Internal usage]
        auto QueueChanges( const GeometryChanges &changes ) -> void;
        auto Queue( entt::entity entity ) -> void;
        auto ProcessChanges( World &world ) -> void;

        auto StartWalk() -> void;
        auto Walk( World &world ) -> void;

        auto ReviewBatches( Duration elapsed ) -> void;
        auto ReviewBatch( Batch &batch ) -> void;
        auto ReviewAreaLights( World &world ) -> void;

        /** Hands models out to their meshes, or takes them back. */
        auto ApplyModels( World &world ) -> void;
        /** @return Whether all of its meshes are as they should be. */
        auto ApplyModel( World &world, ModelDemand &model, core::u32 &budget ) -> bool;
        auto ReleaseModels( ActorCreation &creation ) -> void;

        /** Brings what is known about an actor up to date. */
        auto Look( const World &world, entt::entity entity ) -> void;
        auto AddMesh( entt::entity entity, core::u32 batch ) -> void;
        auto RemoveMesh( Record &record ) -> void;
        auto NoteModel( Record &record, const asset::Model *model ) -> void;

        auto FindBatch( core::u32 model, const material::MaterialHandle &material ) -> core::u32;
        auto FindModel( const filesystem::Path &path ) -> core::u32;
        auto RemoveBatch( core::u32 batch ) -> void;
        /** Has ApplyModels look at a model whose meshes don't all have what they should. */
        auto SettleModel( core::u32 model ) -> void;

        MKT_NODISCARD auto IsNeeded( Batch &batch ) const -> bool;
        MKT_NODISCARD auto IsInRange( const core::float4 &sphere ) const -> bool;
        MKT_NODISCARD static auto IsSettled( const ModelDemand &model ) -> bool;

    private:
        eastl::vector<View> mViews{};

        // By the index of their entity.
        eastl::vector<Record> mRecords{};
        eastl::vector<entt::entity> mQueuedFlags{};

        eastl::vector<Batch> mBatches{};
        eastl::vector<core::u32> mFreeBatches{};
        ankerl::unordered_dense::map<std::pair<core::u32, const material::IMaterial *>, core::u32> mBatchIndices{};

        eastl::vector<ModelDemand> mModels{};
        eastl::vector<core::u32> mFreeModels{};
        eastl::vector<core::u32> mUnsettled{};
        ankerl::unordered_dense::map<filesystem::Path, core::u32> mModelIndices{};

        // What changed and wasn't looked at yet. Each actor is in it once, however often it changes.
        eastl::deque<entt::entity> mQueue{};
        core::u64 mQueuedCount{};
        core::u64 mProcessedCount{};
        GeometryChanges::Revision mCursor{};

        // By model, how many meshes have it.
        ankerl::unordered_dense::map<const asset::Model *, core::u32> mHeldModels{};
        // Models that ActorCreation keeps and no mesh has, with mQueuedCount when that was found.
        ankerl::unordered_dense::map<const asset::Model *, core::u64> mUnheldModels{};

        WalkStage mWalkStage{ WalkStage::eDone };
        core::u16 mWalk{};
        bool mWalksAgain{};
        bool mHasWalked{}; /**< until then a mesh nobody knows about may need what would be let go */
        core::usize mWalkPlace{};

        Duration mTime{};
        Duration mSinceReview{};
        core::f64 mDueBatches{};
        core::usize mNextBatch{};
        std::chrono::steady_clock::time_point mLastUpdate{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_MESH_RESIDENCY_HH
