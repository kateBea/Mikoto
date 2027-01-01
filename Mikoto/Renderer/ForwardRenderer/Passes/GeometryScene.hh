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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_SCENE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_SCENE_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <entt/entity/entity.hpp>

#include <Animation/HeadBinding.hh>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/Core/MeshMaterialInfo.hh>
#include <Renderer/Core/MeshRenderData.hh>

#include <Renderer/ForwardRenderer/Passes/GeometryArena.hh>
#include <Renderer/ForwardRenderer/Passes/InstancePartitions.hh>
#include <Renderer/VirtualGeometry/MeshDetail.hh>
#include <Renderer/VirtualGeometry/VirtualGeometryWorld.hh>
#include <Renderer/VirtualGeometry/VirtualRayGeometry.hh>

#include <Scene/Components/ScreenContent.hh>

namespace mikoto::animation {
    class AnimationWorld;
}

namespace mikoto::scene {
    class World;
    struct DeformedMeshComponent;
    struct MorphedMeshComponent;
}

namespace mikoto::renderer {

    class ComputeContext;

    class TransferContext;
    struct GeometrySceneInfo;

    /** CPU world-space results shared by every renderer of one scene (World::GetGeometryCache).
     * No component pointers are retained, so EnTT storage moves cannot invalidate it. */
    struct SceneGeometryCache : public core::RevisionTracked {
        /** An actor's mesh as it was last seen, to tell what changed. */
        struct Entry {
            entt::entity mEntity{ entt::null };

            // Revisions it was gathered at.
            core::u64 mRevision{};
            core::u64 mWorldRevision{};
            core::u64 mMeshRevision{};

            // The mesh.
            MeshRenderDataHandle mMesh{};
            core::RefConst<asset::Model> mModel{}; /**< Pins the immutable mesh node and its skin binding. */
            const asset::MeshNode *mNode{};

            bool mPosed{};
            bool mSimulated{}; /**< bounds follow the simulated surface, mesh revision is its pose revision */

            // Placement.
            core::float4x4 mTransform{ 1.0f };
            core::float3 mCenter{};
            core::float3 mExtent{};
            bool mMirrored{};
        };

        /** Entity index addresses the entry; the full handle rejects recycled generations. */
        eastl::vector<Entry> mEntries{};

        auto InvalidateMembership( entt::entity entity ) -> void;
        MKT_NODISCARD auto Resolve( entt::entity entity ) -> Entry &;
    };

    /** Which draw set an instance belongs to in light views. */
    enum class GeometryLightPath : core::u32 {
        eStatic,  /**< opaque, arena positions: instanced per (mesh, level of detail), position-only */
        eCached,  /**< opaque, deformation cache positions: one draw per instance, position-only */
        eGeneral, /**< everything else: instanced per mesh, full vertex pulling */
        eCount
    };
    inline constexpr core::u32 kGeometryLightPathCount{ core::as<core::u32>( GeometryLightPath::eCount ) };

    /** A draw table and where each class (or light path) starts in it. */
    struct GeometryDrawTable {
        eastl::vector<GeometryDrawRecord> mDraws{};
        eastl::array<core::u32, 4> mFirstDraw{}; /**< per class (camera) or light path, plus the end */
        core::u32 mInstanceCapacity{};          /**< instances one view's list must hold */
        core::u32 mJobCapacity{};               /**< task-shader jobs ( 32 meshlets each ) per class region */
        core::u64 mRevision{};
    };

    /** Settings that change what the world extracts. Views with differing settings
     * (wind preview) override them on the GPU, never in world records. */
    struct GeometryWorldSettings {
    };

    /** World-owned scene geometry, shared by every view of one world:
     *
     *   instances    ECS extraction driven by GeometryChanges: stable slots, records,
     *                transforms, world bounds and classification
     *   materials    one packed MeshMaterialInfo per material revision; views add descriptors
     *   deformation  skinning palettes, simulated surfaces ( soft bodies, cloth ) and cached
     *                deformation jobs ( skinning, displacement, simulation )
     *   draw tables  camera and light draw sets: instances join and leave the draws of their mesh,
     *                and the tables are built again only when they lack a draw or room in one
     *   partitions   near instances together, which views test before each one of them
     *
     * Preparation runs once per world change on the CPU; the first view to execute after it
     * records the uploads and deformation, later views find them current.
     */
    class GeometryWorld {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Geometry" };

        /** A material's place in the material buffer. */
        struct MaterialSlot {
            // The material.
            material::MaterialHandle mSource{};
            const material::SurfaceMaterial *mSurface{};

            core::u64 mRevision{ ~core::u64{} }; /**< packed parameters' source revision */

            MeshMaterialInfo mParameters{};       /**< descriptor-free; views resolve textures */
            core::u32 mClass{};                   /**< GeometryClass from the alpha mode */
            core::u32 mFaceFlags{};               /**< double-sided, coverage attributes */

            // What its draws need.
            bool mHasContours{};
            bool mFollowsExposure{}; /**< unlit, or its emission does */
            bool mIsAnime{};
            bool mIsAnimeFace{};
            bool mShowsThroughHair{};
            bool mAfterDepthOfField{};
            bool mHasGraph{};
            bool mWind{};
            bool mDisplacement{};
            bool mKeepsMesh{}; /**< a later pass draws its meshes once more, which must be the same triangles then: no clusters */

            /**
             * What a screen shows on top of the surface material ( ResolveScreenMaterial ); each
             * screen has its own slot, keyed by the material and the picture.
             */
            eastl::optional<scene::ScreenContent> mScreen{};
        };

        /** A video material on a certain screen: each screen has a picture of its own. */
        struct ScreenMaterialKey {
            const material::IMaterial *mMaterial{};
            const mediaplayer::ScreenPicture *mPicture{};

            auto operator==( const ScreenMaterialKey &other ) const -> bool = default;
        };

        /** Hash of a ScreenMaterialKey. */
        struct ScreenMaterialKeyHash {
            using is_avalanching = void;

            auto operator()( const ScreenMaterialKey &key ) const noexcept -> core::u64 {
                // Mix the two pointers with the 64-bit golden ratio before the avalanching hash.
                constexpr core::u64 kGoldenRatio{ 0x9E3779B97F4A7C15ull };
                const auto material{ reinterpret_cast<core::usize>( key.mMaterial ) };
                const auto picture{ reinterpret_cast<core::usize>( key.mPicture ) };
                return ankerl::unordered_dense::hash<core::u64>{}( static_cast<core::u64>( material ) * kGoldenRatio ^ static_cast<core::u64>( picture ) );
            }
        };

        /** The instances of a mesh that a draw table draws together, whatever their levels of detail. */
        enum class DrawGroupKind : core::u32 {
            eCameraOpaque,
            eCameraMask,
            eLightStatic,
            eLightGeneral,
            eCount,
        };
        struct DrawGroup {
            core::u32 mDraw{ kGeometryInvalidIndex }; /**< of the full mesh; the other levels follow */
            core::u32 mCount{};
            core::u32 mCapacity{};
            bool mGrows{}; /**< ran out of room before: gets some to spare */
        };

        /** Where an instance is drawn. */
        struct DrawPlaces {
            core::u32 mCameraGroup{ kGeometryInvalidIndex }; /**< in mDrawGroups */
            core::u32 mLightGroup{ kGeometryInvalidIndex };
            bool mHasOwnDraws{}; /**< blended, deformed or a mesh decal: draws of its own, which only new tables make */
            bool mIsBehindHair{}; /**< in mBehindHairDraws, which only new tables fill as well */

            auto operator==( const DrawPlaces &other ) const -> bool = default;
        };

        /** An actor's place in the instance buffer. */
        struct InstanceSlot {
            entt::entity mEntity{ entt::null };
            core::u64 mLastSeen{};
            core::u64 mDerivedRevision{};

            // Slots in the other tables.
            core::u32 mMesh{ kGeometryInvalidIndex };    /**< arena slot */
            core::u32 mMaterial{ kGeometryInvalidIndex };
            core::u32 mPalette{ kGeometryInvalidIndex };
            core::u32 mJob{ kGeometryInvalidIndex };     /**< deformation job */
            core::u32 mSimulation{ kGeometryInvalidIndex }; /**< simulated surface, or the weights of its morph targets */
            core::u32 mWindSlot{ kGeometryInvalidIndex };

            // In the draw tables, once it is listed.
            DrawPlaces mDraws{};
            core::u32 mLivePlace{ kGeometryInvalidIndex };    /**< in mLiveInstances */
            core::u32 mDynamicPlace{ kGeometryInvalidIndex }; /**< in mDynamicInstances */
            core::u32 mMeshletJobs{}; /**< what it adds to those of its class */
            bool mIsCoverage{};       /**< counts in mCoverageCount */

            core::u32 mObjectID{};
            core::u32 mDecalLayers{}; /**< scene::kDecalLayer*: the decals this instance receives */

            bool mPickable{ true };
            bool mDecalMesh{};  /**< over the surface beneath it, no shadow ( MeshComponent::IsDecalMesh ) */
            bool mDecalBuffer{}; /**< a mesh decal drawn into the DBuffer, outside the camera draws */
            bool mActorStatic{}; /**< the actor is marked Static ( baked probe captures draw only these ) */
            core::u32 mFadeBits{}; /**< GetGeometryFadeBits */
            bool mShadowOnly{}; /**< only light views draw it ( MeshComponent::IsShadowOnly ) */
            core::u32 mDecalChannels{}; /**< the channels a DBuffer mesh decal writes */
            bool mIsMoving{}; /**< it has moved lately ( mMovers ) */
            core::u64 mMovedAt{}; /**< by mCasterChangeFrame */
            bool mDynamic{}; /**< re-examined every preparation (skinned, deformed mesh, video, capture) */

            // The world bounds of a posed mesh, from its joints ( MeshNode::GetSkinnedBounds ).
            core::float3 mPosedCenter{};
            core::float3 mPosedExtent{};
            bool mHasPosedBounds{};
        };

        /**
         * Deformation.
         * Skinning palettes: one per ( animator, mesh node ), each a range of mPaletteData as
         * long as its skin's joint list, so a skin costs its joints only. Shaders read joint j
         * of a palette at mPaletteData[ mOffset + j ]; joint ids never reach the joint count,
         * the importers zero the weight of any that would.
         */
        struct PaletteSlot {
            // Whose pose it is.
            core::u64 mAnimator{};
            const asset::MeshNode *mNode{};
            core::RefConst<asset::Model> mModel{};

            core::u64 mPoseRevision{ ~core::u64{} };

            // Its range in the packed palettes.
            core::u32 mOffset{ kGeometryInvalidIndex }; /**< first matrix of the range */
            core::u32 mCount{};                        /**< joints of the skin */

            eastl::optional<animation::HeadBinding> mHead{}; /**< once a face has asked for it */
            bool mValid{};
        };
        /** A mesh whose vertices are computed each frame: skinned, simulated or moved by wind. */
        struct DeformationJob {
            // What it deforms.
            core::u32 mMesh{};
            core::u32 mPalette{ kGeometryInvalidIndex };
            core::u32 mMaterial{ kGeometryInvalidIndex };  /**< displacement source, or invalid */
            core::u32 mSimulation{ kGeometryInvalidIndex }; /**< simulated positions, weights of morph targets, or invalid */

            core::u32 mVertexCount{};
            core::u32 mOffset{}; /**< first float4 of positions; normals follow, then last frame's positions */

            core::u64 mInputRevision{ ~core::u64{} };
            core::u64 mDeformedRevision{};

            // The positions of the frame before, for motion.
            bool mHasPrevious{}; /**< the cache holds this job's last positions */
            bool mMoved{};       /**< they differ from the current ones until it runs once more */
            bool mIsUnused{};    /**< no instance needs it any more */
        };
        /**
         * ( animator, node ) -> palette. Core's eastl::pair hash does not instantiate, so
         * the key is folded here: multiply spreads the animator id, the u64 hash avalanches.
         */
        using PaletteKey = eastl::pair<core::u64, const asset::MeshNode *>;
        /** Hash of a palette's key. */
        struct PaletteKeyHash {
            using is_avalanching = void;

            auto operator()( const PaletteKey &key ) const noexcept -> core::u64 {
                const auto node{ static_cast<core::u64>( reinterpret_cast<std::uintptr_t>( key.second ) ) };
                return ankerl::unordered_dense::hash<core::u64>{}( key.first * 0x9e3779b97f4a7c15ull ^ node );
            }
        };
        /** ( mesh, palette, material, simulation ) -> job; instances sharing all four share output. */
        struct JobKey {
            core::u32 mMesh{};
            core::u32 mPalette{};
            core::u32 mMaterial{};
            core::u32 mSimulation{};

            auto operator==( const JobKey &other ) const -> bool = default;
        };
        /** Hash of a deformation's key. */
        struct JobKeyHash {
            using is_avalanching = void;

            auto operator()( const JobKey &key ) const noexcept -> core::u64 {
                const auto first{ ( core::u64{ key.mMesh } << 32 ) | key.mPalette };
                const auto second{ ( core::u64{ key.mMaterial } << 32 ) | key.mSimulation };
                return ankerl::unordered_dense::hash<core::u64>{}( first * 0x9e3779b97f4a7c15ull ^ second );
            }
        };

        /**
         * Simulated surfaces: one region per instance in one u32 buffer,
         *   [ positions: float4 x V ][ adjacency offsets: V + 1 ][ adjacent triangles: index count ]
         * Positions are uploaded per published pose; the adjacency of the rest topology once,
         * so the deformation pass gathers face normals per vertex without atomics.
         *
         * A mesh with morph targets has its weights there instead, one f32 for each target.
         */
        struct SimulationSlot {
            entt::entity mEntity{ entt::null };
            core::u32 mMesh{ kGeometryInvalidIndex };
            core::u32 mPoseWords{};                    /**< what a new pose uploads */
            core::u32 mOffset{ kGeometryInvalidIndex }; /**< first u32 of the region */
            core::u32 mWords{};                        /**< region size, 16-byte aligned */
            core::u64 mRevision{};                     /**< uploaded pose revision */
            bool mIsMorph{};                           /**< weights of morph targets */
            bool mIsResting{};                         /**< all of those are zero */
        };

        GeometryWorld();

        /** Extracts changes since the last preparation and sizes every GPU table. */
        auto Prepare( FGResourcePreparationContext &context, const GeometrySceneInfo &info,
            const scene::World *world, const GeometryWorldSettings &settings ) -> void;

        /** Records the world uploads once per preparation. @return True if this call recorded them. */
        auto Upload( TransferContext &context, const GeometrySceneInfo &info ) -> bool;

        /** Re-extracts every instance at the next preparation ( external world reset ). */
        auto Invalidate() -> void;

        /** World graph work, once a frame before any view: imports every world storage, prepares
         * the world, uploads its tables and the wind field, samples the wind per foliage instance
         * and deforms what changed. Views import the same storages and only read them.
         */
        auto RegisterWorldGraph( FrameGraph &graph ) -> void;
        auto PrepareWorldGraph( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;

        /** A view draws meshlets: the world graph must import and upload the meshlet arena.
         * @return True the first time, when the world graph has to be built again.
         */
        auto RequireMeshlets() -> bool;

        /** A view builds ray-tracing structures from the arenas, which then need build-input usage. */
        auto RequireAccelerationBuildInput() -> void;

        MKT_NODISCARD auto IsUploadPending() const -> bool;

        /** Whether something that never stands still, a skeleton or a plant in the wind, casts into a sphere. */
        MKT_NODISCARD auto HasRestlessCaster( const core::float3 &center, core::f32 radius ) const -> bool;
        MKT_NODISCARD auto IsDeformationPending() const -> bool;

    public:
        const scene::World *mGraphWorld{}; /**< The world the world graph prepares. */
        bool mMeshletsRequired{};

        // Instances.
        eastl::vector<InstanceSlot> mInstances{};
        eastl::vector<GeometryInstanceRecord> mRecords{};
        eastl::vector<eastl::array<core::float4, 3>> mTransforms{};
        eastl::vector<eastl::array<core::float4, 3>> mPreviousTransforms{}; /**< a frame ago; the same where nothing moved */
        eastl::vector<core::u32> mMovedInstances{};                          /**< where the two differ */

        // Slot bookkeeping.
        eastl::vector<core::u32> mEntitySlots{}; /**< entity index -> slot */
        eastl::vector<core::u32> mFreeInstances{};
        eastl::vector<core::u32> mLiveInstances{}; /**< slots, in no order */

        eastl::vector<core::u32> mMeshUsers{};    /**< live instances per arena slot */
        eastl::vector<core::u32> mDynamicInstances{};

        // Entities waiting to be read.
        eastl::vector<entt::entity> mQueued{};
        eastl::vector<entt::entity> mQueuedFlags{}; /**< entity index -> queued handle, deduplicates the queue */

        // Materials.
        eastl::vector<MaterialSlot> mMaterials{};
        eastl::vector<GeometryMaterialDeform> mMaterialDeforms{};

        // Slot bookkeeping.
        ankerl::unordered_dense::map<const material::IMaterial *, core::u32> mMaterialSlots{};
        ankerl::unordered_dense::map<ScreenMaterialKey, core::u32, ScreenMaterialKeyHash> mScreenMaterialSlots{};
        eastl::vector<core::u32> mFreeMaterials{};

        core::u64 mMaterialRevision{}; /**< bumps when any live material's packed data changes */

        // Skinning palettes, packed.
        eastl::vector<PaletteSlot> mPalettes{};
        eastl::vector<core::float4x4> mPaletteData{};
        core::u32 mPaletteLiveMatrices{};

        bool mPalettesMoved{};    /**< ranges changed place: records must follow */
        bool mPaletteUploadAll{};

        ankerl::unordered_dense::map<PaletteKey, core::u32, PaletteKeyHash> mPaletteSlots{};
        eastl::vector<core::u32> mFreePalettes{};

        // Deformation jobs.
        eastl::vector<DeformationJob> mJobs{};
        ankerl::unordered_dense::map<JobKey, core::u32, JobKeyHash> mJobSlots{};
        core::u32 mDeformationFloat4s{};
        bool mWarnedDeformationCapacity{};

        eastl::vector<SimulationSlot> mSimulations{};
        eastl::vector<core::u32> mFreeSimulations{};
        eastl::vector<core::u32> mSimulationData{};
        eastl::vector<core::u32> mDirtySimulations{};
        core::u32 mSimulationLiveWords{};
        bool mSimulationUploadAll{};

        /** Wind slots: instance slot per wind entry, sampled on the GPU every frame. */
        eastl::vector<core::u32> mWindInstances{};

        // Draw tables.
        GeometryDrawTable mCameraDraws{};
        GeometryDrawTable mLightDraws{};

        eastl::vector<DrawGroup> mDrawGroups{};      /**< a DrawGroupKind of each mesh */
        eastl::vector<core::u32> mBlendSlots{};      /**< the instance of each blended camera draw */
        eastl::array<core::u32, 2> mMeshletJobs{};   /**< that all opaque and all mask instances together may emit */
        core::u32 mCoverageCount{};                  /**< mask and blended instances */

        InstancePartitions mPartitions{};

        // Pictures of far models, and how each mesh stands in its model.
        eastl::vector<asset::ImpostorHandle> mImpostors{};
        eastl::vector<GeometryImpostorPlacement> mImpostorPlacements{};
        ankerl::unordered_dense::map<const asset::Impostor *, core::u32> mImpostorNumbers{};
        ankerl::unordered_dense::map<const asset::MeshNode *, core::u32> mImpostorPlaces{};
        bool mImpostorsDirty{};
        eastl::vector<GeometryMeshDraw> mDecalMeshDraws{}; /**< DBuffer mesh decals ( kGeometryDecalBufferBit ) */
        eastl::vector<GeometryMeshDraw> mBehindHairDraws{}; /**< drawn faces, and what shows through the hair before them */

        GeometryArena mArena{};
        VirtualGeometryWorld mClusters{};
        VirtualRayGeometry mRayClusters{};
        MeshDetail mMeshDetail{};

        /** Center and extent of what looked different at the last preparation, before and after, for shadows that are kept.
         * The center's w is 1 for casters that stand still and 0 for those that move anyway. */
        eastl::vector<core::float4> mCasterChanges{};
        eastl::vector<core::u32> mMovers{}; /**< instances that count as moving until they have stood still for a while */
        core::u64 mCasterChangeFrame{}; /**< counts the preparations */
        eastl::shared_ptr<SceneGeometryCache> mSharedCache{};

        // Revisions. Preparation advances only when the world changed.
        core::u64 mPreparationRevision{};
        core::u64 mUploadedRevision{ ~core::u64{} };

        core::u64 mContentRevision{};   /**< any record, transform or deformation change */

        core::RevisionTracked::Revision mChangesCursor{};
        core::u64 mPreparedWorldRevision{ ~core::u64{} };
        const scene::World *mPreparedWorld{};

        bool mRebuild{ true };
        bool mHasStandIns{}; /**< a mesh in use is only a coarse version of its clusters ( MeshRenderData::IsStandIn ) */

        // Materials, palettes and deformation jobs without instances go together, now and then.
        bool mHasReleased{};
        core::u64 mNextSweep{}; /**< by mCasterChangeFrame */

        // Pending GPU writes, drained by Upload.
        eastl::vector<core::u32> mDirtyRecords{};
        eastl::vector<core::u32> mDirtyTransforms{};
        eastl::vector<core::u32> mDirtyPreviousTransforms{};
        eastl::vector<core::u32> mDirtyMaterialDeforms{};
        eastl::vector<core::u32> mDirtyPalettes{}; /**< palette slots */

        bool mDrawTablesDirty{ true };
        bool mWindListDirty{ true };
        bool mWindHistoryStale{ true }; /**< the wind buffer's last samples belong to other instances */

        // Instances and materials.
        eastl::shared_ptr<FGSharedBufferStorage> mInstanceStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mTransformStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mPreviousTransformStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mPartitionStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mPartitionSlotStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mMaterialDeformStorage{ eastl::make_shared<FGSharedBufferStorage>() };

        // Deformation and wind.
        eastl::shared_ptr<FGSharedBufferStorage> mPaletteStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mDeformationStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mSimulationStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mWindStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mWindListStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mImpostorStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mWindFieldStorage{ eastl::make_shared<FGSharedBufferStorage>() };

        eastl::shared_ptr<FGSharedBufferStorage> mCameraDrawStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mLightDrawStorage{ eastl::make_shared<FGSharedBufferStorage>() };

    private:
        // The world graph's pipelines.
        FGPipelineHandle mWindPipeline{};
        FGPipelineHandle mDeformPipeline{};

    private:
        // [Internal usage]
        auto Clear() -> void;
        auto RetireInstances() -> void;
        auto SweepUnused() -> void;

        // Draw tables: what an instance takes part in, and keeping the tables that way.
        MKT_NODISCARD auto FindDrawPlaces( core::u32 slot ) const -> DrawPlaces;
        MKT_NODISCARD auto CanJoin( const DrawPlaces &places ) -> bool;
        auto List( core::u32 slot ) -> void;
        auto Unlist( core::u32 slot ) -> void;
        auto UpdateListing( core::u32 slot ) -> void;
        auto UpdateImpostor( core::u32 slot ) -> void;
        MKT_NODISCARD auto CountMeshletJobs( core::u32 mesh ) const -> core::u32;
        MKT_NODISCARD auto GetBounds( core::u32 slot ) const -> InstancePartitions::Bounds;
        auto Queue( entt::entity entity ) -> void;

        auto UploadWind( TransferContext &context, const GeometrySceneInfo &info ) const -> void;

        /** The scene record of the world graph's own passes. It has no materials: those are a view's. */
        auto UploadSceneRecord( TransferContext &context, const GeometrySceneInfo &info ) const -> void;

        /** Samples the wind field at the root of every foliage instance. */
        auto SampleWind( ComputeContext &context, const GeometrySceneInfo &info ) -> void;

        /** Dispatches pending deformation jobs ( palette, displacement or mesh changes only ). */
        auto Deform( ComputeContext &context, const GeometrySceneInfo &info ) -> void;
        auto ReleaseInstance( core::u32 slot ) -> void;
        auto RebuildMembership( const scene::World &world ) -> void;
        auto ProcessEntity( const scene::World &world, entt::entity entity ) -> void;

        auto CompactPalettes() -> void;
        auto CompactSimulations() -> void;
        auto ReleaseSimulation( core::u32 instance ) -> void;
        auto ReleasePaletteRange( PaletteSlot &palette ) -> void;
        auto AllocatePaletteRange( PaletteSlot &palette, core::u32 count ) -> void;
        auto UploadPalettes( TransferContext &context, FGBufferHandle buffer ) -> void;

        auto BuildDrawTables() -> void;
        auto ScheduleJobs() -> void;
        auto RefreshMaterial( core::u32 slot ) -> bool;
        auto NoteCaster( const GeometryInstanceRecord &record ) -> void;
        auto SettleMovers() -> void;
        auto WriteInstance( core::u32 slot, const SceneGeometryCache::Entry &derived ) -> void;

        MKT_NODISCARD auto ResolveInstance( entt::entity entity ) -> core::u32;
        MKT_NODISCARD auto ResolveMaterial( const material::MaterialHandle &source ) -> core::u32;
        /** The slot of a surface material with a screen's picture on it; refreshed every frame. */
        MKT_NODISCARD auto ResolveScreenMaterial( const material::MaterialHandle &source, const scene::ScreenContent &screen ) -> core::u32;
        MKT_NODISCARD auto AllocateMaterialSlot() -> core::u32;
        MKT_NODISCARD auto ResolvePalette( const animation::AnimationWorld &animations, core::u64 animator, const asset::MeshNode &node, core::RefConst<asset::Model> model ) -> core::u32;
        /** Where shaders find a palette: its first matrix + 1, 0 = bind pose. */
        MKT_NODISCARD auto GetPaletteReference( core::u32 palette ) const -> core::u32;
        MKT_NODISCARD auto GetHead( core::u32 palette ) -> animation::HeadBinding;
        MKT_NODISCARD auto ResolveJob( core::u32 mesh, core::u32 palette, core::u32 material, core::u32 simulation ) -> core::u32;
        MKT_NODISCARD auto ResolveSimulation( core::u32 instance, const scene::DeformedMeshComponent &surface ) -> core::u32;
        MKT_NODISCARD auto ResolveMorph( core::u32 instance, const scene::MorphedMeshComponent &morph ) -> core::u32;
        /** A region of @p words in the simulation buffer for the instance's mesh. */
        MKT_NODISCARD auto AllocateSimulation( core::u32 instance, core::u32 words ) -> SimulationSlot &;
        /** Has the jobs that read the region run again. */
        auto NotePose( core::u32 simulation ) -> void;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_SCENE_HH
