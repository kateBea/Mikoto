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
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <entt/entity/entity.hpp>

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

#include <Scene/Components/ScreenContent.hh>

namespace mikoto::animation {
    class AnimationWorld;
}

namespace mikoto::scene {
    class World;
    struct DeformedMeshComponent;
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
        eStatic,  /**< opaque, arena positions: instanced per (mesh, shadow LOD), position-only */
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
     *   draw tables  camera and light draw sets, rebuilt only when membership or class changes
     *
     * Preparation runs once per world change on the CPU; the first view to execute after it
     * records the uploads and deformation, later views find them current.
     */
    class GeometryWorld {
    public:
        /** A material's place in the material buffer. */
        struct MaterialSlot {
            // The material.
            material::MaterialHandle mSource{};
            const material::SurfaceMaterial *mSurface{};

            core::u64 mRevision{ ~core::u64{} }; /**< packed parameters' source revision */
            core::u64 mLastSeen{};

            MeshMaterialInfo mParameters{};       /**< descriptor-free; views resolve textures */
            core::u32 mClass{};                   /**< GeometryClass from the alpha mode */
            core::u32 mFaceFlags{};               /**< double-sided, coverage attributes */

            // What its draws need.
            bool mHasContours{};
            bool mAfterDepthOfField{};
            bool mHasGraph{};
            bool mWind{};
            bool mDisplacement{};
            bool mSubsurface{};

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
            core::u32 mSimulation{ kGeometryInvalidIndex }; /**< simulated surface */
            core::u32 mWindSlot{ kGeometryInvalidIndex };

            core::u32 mObjectID{};
            core::u32 mDecalLayers{}; /**< scene::kDecalLayer*: the decals this instance receives */

            bool mPickable{ true };
            bool mDecalMesh{};  /**< over the surface beneath it, no shadow ( MeshComponent::IsDecalMesh ) */
            bool mDecalBuffer{}; /**< a mesh decal drawn into the DBuffer, outside the camera draws */
            bool mActorStatic{}; /**< the actor is marked Static ( baked probe captures draw only these ) */
            bool mShadowOnly{}; /**< only light views draw it ( MeshComponent::IsShadowOnly ) */
            core::u32 mDecalChannels{}; /**< the channels a DBuffer mesh decal writes */
            bool mDynamic{}; /**< re-examined every preparation (skinned, deformed mesh, video, capture) */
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
            core::u64 mLastSeen{};

            // Its range in the packed palettes.
            core::u32 mOffset{ kGeometryInvalidIndex }; /**< first matrix of the range */
            core::u32 mCount{};                        /**< joints of the skin */

            bool mValid{};
        };
        /** A mesh whose vertices are computed each frame: skinned, simulated or moved by wind. */
        struct DeformationJob {
            // What it deforms.
            core::u32 mMesh{};
            core::u32 mPalette{ kGeometryInvalidIndex };
            core::u32 mMaterial{ kGeometryInvalidIndex };  /**< displacement source, or invalid */
            core::u32 mSimulation{ kGeometryInvalidIndex }; /**< simulated positions, or invalid */

            core::u32 mVertexCount{};
            core::u32 mOffset{}; /**< first float4 of positions; normals follow mVertexCount later */

            core::u64 mInputRevision{ ~core::u64{} };
            core::u64 mDeformedRevision{};
            core::u64 mLastSeen{};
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
         */
        struct SimulationSlot {
            entt::entity mEntity{ entt::null };
            core::u32 mMesh{ kGeometryInvalidIndex };
            core::u32 mVertexCount{};
            core::u32 mOffset{ kGeometryInvalidIndex }; /**< first u32 of the region */
            core::u32 mWords{};                        /**< region size, 16-byte aligned */
            core::u64 mRevision{};                     /**< uploaded pose revision */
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
        MKT_NODISCARD auto IsDeformationPending() const -> bool;

    public:
        const scene::World *mGraphWorld{}; /**< The world the world graph prepares. */
        bool mMeshletsRequired{};

        // Instances.
        eastl::vector<InstanceSlot> mInstances{};
        eastl::vector<GeometryInstanceRecord> mRecords{};
        eastl::vector<eastl::array<core::float4, 3>> mTransforms{};

        // Slot bookkeeping.
        eastl::vector<core::u32> mEntitySlots{}; /**< entity index -> slot */
        eastl::vector<core::u32> mFreeInstances{};
        eastl::vector<core::u32> mLiveInstances{}; /**< slots in deterministic order, rebuilt with membership */

        eastl::vector<core::u32> mMeshUsers{};    /**< live instances per arena slot */
        eastl::vector<core::u32> mDynamicInstances{};

        // Entities waiting to be read.
        eastl::vector<entt::entity> mQueued{};
        eastl::vector<entt::entity> mQueuedFlags{}; /**< entity index -> queued handle, deduplicates the queue */

        // Materials.
        eastl::vector<MaterialSlot> mMaterials{};
        eastl::vector<GeometryMaterialDeform> mMaterialDeforms{};
        eastl::vector<material::SubsurfaceKernel> mSubsurfaceKernels{};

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
        eastl::vector<GeometryDecalMeshDraw> mDecalMeshDraws{}; /**< DBuffer mesh decals ( kGeometryDecalBufferBit ) */

        GeometryArena mArena{};
        eastl::shared_ptr<SceneGeometryCache> mSharedCache{};

        // Revisions. Preparation advances only when the world changed.
        core::u64 mPreparationRevision{};
        core::u64 mUploadedRevision{ ~core::u64{} };

        core::u64 mContentRevision{};   /**< any record, transform or deformation change */
        core::u64 mMembershipRevision{}; /**< instance set, mesh or class changes */

        core::RevisionTracked::Revision mChangesCursor{};
        core::u64 mPreparedWorldRevision{ ~core::u64{} };
        const scene::World *mPreparedWorld{};

        bool mRebuild{ true };
        bool mMembershipDirty{ true };

        // Pending GPU writes, drained by Upload.
        eastl::vector<core::u32> mDirtyRecords{};
        eastl::vector<core::u32> mDirtyTransforms{};
        eastl::vector<core::u32> mDirtyMaterialDeforms{};
        eastl::vector<core::u32> mDirtySubsurface{};
        eastl::vector<core::u32> mDirtyPalettes{}; /**< palette slots */

        bool mDrawTablesDirty{ true };
        bool mWindListDirty{ true };

        // Instances and materials.
        eastl::shared_ptr<FGSharedBufferStorage> mInstanceStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mTransformStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mMaterialDeformStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mSubsurfaceStorage{ eastl::make_shared<FGSharedBufferStorage>() };

        // Deformation and wind.
        eastl::shared_ptr<FGSharedBufferStorage> mPaletteStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mDeformationStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mSimulationStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mWindStorage{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mWindListStorage{ eastl::make_shared<FGSharedBufferStorage>() };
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
        auto RetireUnused() -> void;
        auto Queue( entt::entity entity ) -> void;

        auto UploadWind( TransferContext &context, const GeometrySceneInfo &info ) const -> void;

        /** The scene record of the world graph's own passes. It has no materials: those are a view's. */
        auto UploadSceneRecord( TransferContext &context, const GeometrySceneInfo &info ) const -> void;

        /** Samples the wind field at the root of every foliage instance. */
        auto SampleWind( ComputeContext &context, const GeometrySceneInfo &info ) const -> void;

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
        auto ScheduleJobs( bool retire ) -> void;
        auto RefreshMaterial( core::u32 slot ) -> bool;
        auto WriteInstance( core::u32 slot, const SceneGeometryCache::Entry &derived ) -> void;

        MKT_NODISCARD auto ResolveInstance( entt::entity entity ) -> core::u32;
        MKT_NODISCARD auto ResolveMaterial( const material::MaterialHandle &source ) -> core::u32;
        /** The slot of a surface material with a screen's picture on it; refreshed every frame. */
        MKT_NODISCARD auto ResolveScreenMaterial( const material::MaterialHandle &source, const scene::ScreenContent &screen ) -> core::u32;
        MKT_NODISCARD auto AllocateMaterialSlot() -> core::u32;
        MKT_NODISCARD auto ResolvePalette( const animation::AnimationWorld &animations, core::u64 animator, const asset::MeshNode &node, core::RefConst<asset::Model> model ) -> core::u32;
        /** Where shaders find a palette: its first matrix + 1, 0 = bind pose. */
        MKT_NODISCARD auto GetPaletteReference( core::u32 palette ) const -> core::u32;
        MKT_NODISCARD auto ResolveJob( core::u32 mesh, core::u32 palette, core::u32 material, core::u32 simulation ) -> core::u32;
        MKT_NODISCARD auto ResolveSimulation( core::u32 instance, const scene::DeformedMeshComponent &surface ) -> core::u32;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_SCENE_HH
