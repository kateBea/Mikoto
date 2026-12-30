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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryScene.hh>
#include <Renderer/ForwardRenderer/Passes/PartitionCulling.hh>
#include <Renderer/ForwardRenderer/Passes/VirtualCulling.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    class WorldRenderState;

    /** Scene tables every geometry pass reads. World storage is imported; the material
     * table and the scene record belong to the view (descriptors are graph-local). */
    struct GeometrySceneInfo {
        FGBufferHandle mSceneBuffer{}; /**< GeometrySceneRecord */

        // Geometry arenas.
        FGBufferHandle mAttributeBuffer{};
        FGBufferHandle mIndexBuffer{};
        FGBufferHandle mSimulationBuffer{}; /**< simulated surfaces: positions and vertex-triangle adjacency */
        FGBufferHandle mMeshletBuffer{}; /**< only with mesh shaders */

        FGBufferHandle mMeshBuffer{};
        FGBufferHandle mLodBuffer{};

        // Instances and materials.
        FGBufferHandle mInstanceBuffer{};
        FGBufferHandle mTransformBuffer{};
        FGBufferHandle mPreviousTransformBuffer{}; /**< a frame ago ( GeometryWorld::mPreviousTransforms ) */
        FGBufferHandle mPartitionBuffer{};         /**< GeometryInstancePartition[] ( InstancePartitions ) */
        FGBufferHandle mPartitionSlotBuffer{};
        FGBufferHandle mMaterialBuffer{};
        FGBufferHandle mMaterialDeformBuffer{};

        // Deformation and wind.
        FGBufferHandle mPaletteBuffer{};
        FGBufferHandle mDeformationBuffer{};
        FGBufferHandle mWindBuffer{}; /**< a sample per swaying instance, then the last frame's */
        FGBufferHandle mWindListBuffer{};
        FGBufferHandle mImpostorBuffer{}; /**< GeometryImpostorPlacement[] */
        FGBufferHandle mWindFieldBuffer{}; /**< the world's wind ( scene::WindField ), read by base/Wind_Helpers.slang */

        // Clusters ( VirtualGeometryWorld ).
        FGBufferHandle mVirtualMeshBuffer{};
        FGBufferHandle mVirtualNodeBuffer{};
        FGBufferHandle mVirtualGroupBuffer{};
        FGBufferHandle mVirtualPageBuffer{};
        FGBufferHandle mVirtualPartBuffer{};

        FGBufferHandle mCameraDrawBuffer{};
        FGBufferHandle mLightDrawBuffer{};

        FGSamplerHandle mBasicSampler{};
        FGSamplerHandle mMaterialSampler{};

        bool mUseMeshShaders{}; /**< opaque and mask camera draws use task + mesh shaders */

        // Refreshed every frame before any consumer records.
        core::u32 mWindCount{};
        GeometryDrawTable const *mCameraDraws{};
        GeometryDrawTable const *mLightDraws{};
        eastl::vector<GeometryMeshDraw> const *mDecalMeshDraws{}; /**< DBuffer mesh decals ( DecalModule ) */
        eastl::vector<GeometryMeshDraw> const *mBehindHairDraws{}; /**< heads of drawn characters ( GeometryShadingModule ) */

        core::u32 mInstanceSlotCount{};
        core::u32 mPartitionCount{};
        core::u32 mCoverageInstanceCount{}; /**< mask + blend instances; zero skips coverage pipelines */

        bool mHasStylizedContours{};
        bool mHasAnime{};
        bool mFollowsExposure{};
        bool mHasAfterDepthOfField{}; /**< some material draws after depth of field */
        bool mMeshesVisible{ true };
    };

    /** A virtual mesh that rays can meet ( VirtualRayGeometry ). */
    struct RayClusterMesh {
        core::u32 mVirtualMesh{};
        core::u64 mSerial{};
    };

    /** One culled stream of the camera view. */
    enum class GeometryStream : core::u32 {
        eFinal,   /**< every visible instance: shading, picking, debug views */
        eSeed,    /**< occlusion: last frame's visible set, drawn into the first depth */
        eRecovery, /**< occlusion: visible now but absent from the seed */
        eCount
    };
    inline constexpr core::u32 kGeometryStreamCount{ core::as<core::u32>( GeometryStream::eCount ) };

    /** Indirect draws and instances of one stream. Commands hold the working area
     * ( one per camera draw ) followed by the output area, where each class starts at
     * its table offset: compacted when counts are available, blend in view order. */
    struct GeometryDrawList {
        FGBufferHandle mCommands{};
        FGBufferHandle mInstances{}; /**< slot per drawn instance */
        FGBufferHandle mCounts{};   /**< u32 per class: drawn commands ( count path ) and meshlet jobs */
        FGBufferHandle mJobs{};     /**< mesh path, per class: GeometryJobHeader ( task arguments ), then jobs */
    };

    /** The camera's culling counts of a finished frame, read back a frame or two late. */
    struct GeometryCullCounts {
        core::u32 mCandidates{}; /**< live instances tested */
        core::u32 mInside{};    /**< inside the view frustum */
        core::u32 mOccluded{};  /**< inside, hidden by the Hi-Z */
        core::u32 mVisible{};   /**< drawn */
        core::u32 mTriangles{}; /**< of what is drawn, at its levels of detail */
        core::u32 mFullTriangles{}; /**< the same with full meshes */
        bool mValid{};
    };

    /** What culling a view made: visible instances, draws and the depth pyramid. */
    struct GeometryViewInfo {
        eastl::array<GeometryDrawList, kGeometryStreamCount> mStreams{};

        // Statistics.
        FGBufferHandle mStatistics{};        /**< kGeometryCullStatisticCount u32, reset every frame */
        FGBufferHandle mStatisticsReadback{}; /**< a copy of them the CPU reads */
        GeometryCullCounts mCullCounts{};    /**< written by the readback */

        FGBufferHandle mCullView{};  /**< GeometryCullView */
        FGBufferHandle mImpostors{}; /**< the cards to draw: the arguments of one draw, then an entry each */
        FGBufferHandle mBlendOrder{}; /**< camera draw index per blend rank */

        // Occlusion.
        FGBufferHandle mHistory{};   /**< u32 per instance slot: when it was last visible, and its level of detail ( occlusion ) */
        FGBufferHandle mHiZFrame{};  /**< GeometryHiZFrame */
        FGTextureHandle mHiZ{};      /**< the farthest depth, halved from mip to mip; none without occlusion */

        core::u32 mJobCapacity{};    /**< meshlet jobs per class region */
        const VirtualCulling *mClusters{}; /**< the virtual meshes' clusters; none where this view draws ordinary meshes only */
        bool mOcclusion{};
        bool mIndirectCount{};
    };

    /** Shader prefix of every geometry draw: the scene record and the stream's instance list. */
    struct GeometryDrawAddresses {
        core::u64 mScene{};
        core::u64 mInstances{};  /**< vertex path: slot per drawn instance */
        core::u64 mJobs{};       /**< mesh path: class regions ( GeometryJobHeader, then jobs ) */
        core::u32 mJobCapacity{};

        /** The push-constant instance pointer of a class: list base, or its job region on the mesh path. */
        MKT_NODISCARD auto GetInstances( GeometryClass geometryClass, bool meshPath ) const -> core::u64;
    };

    // ------------------------------------------------------------------------------------
    // Consumer helpers: declare what a geometry draw reads, then record it.
    // ------------------------------------------------------------------------------------

    /** Declares every scene table a geometry shader may read at @p stage. */
    auto UseGeometryScene( FGTask &task, const GeometrySceneInfo &scene, FGPipelineStage stage ) -> void;
    /** Declares a stream's indirect arguments, counts and instance list ( and meshlet jobs ). */
    auto UseGeometryStream( FGTask &task, const GeometrySceneInfo &scene, const GeometryViewInfo &view, GeometryStream stream, FGPipelineStage stage ) -> void;

    MKT_NODISCARD auto GetGeometryAddresses( RasterContext &context, const GeometrySceneInfo &scene,
        const GeometryViewInfo &view, GeometryStream stream ) -> GeometryDrawAddresses;

    /** Whether @p geometryClass of the camera streams draws through task and mesh shaders. */
    MKT_NODISCARD auto IsGeometryMeshPath( const GeometrySceneInfo &scene, GeometryClass geometryClass ) -> bool;

    /** Records the indexed draws of one class. Push constants must already be set. */
    auto DrawGeometryStream( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewInfo &view,
        GeometryStream stream, GeometryClass geometryClass ) -> void;
    /** Records the task-shader dispatch of one class ( mesh path ). Push constants must already be set. */
    auto DispatchGeometryStream( RasterContext &context, const GeometryViewInfo &view, GeometryStream stream, GeometryClass geometryClass ) -> void;

    /** The two pipelines of one geometry pass. */
    struct GeometryPipelines {
        FGPipelineHandle mVertex{}; /**< indexed draws: blend always, every class without mesh shaders */
        FGPipelineHandle mMesh{};  /**< GeometryTask_Amp + mesh shader; null without mesh shaders */
    };

    /** Builds a pass's pipelines from @p base, which holds the fixed state and the fragment stage:
     * the vertex path always, the task + mesh path when the scene draws through mesh shaders. */
    MKT_NODISCARD auto CreateGeometryPipelines( FrameGraph &graph, const GeometrySceneInfo &scene, const char *name,
        const FGPipelineDescription &base, const char *vertexShader, const char *meshShader ) -> GeometryPipelines;

    /** Declares the scene tables and one stream for a raster pass, on whichever paths it uses. */
    auto UseGeometryDraws( FGTask &task, const GeometrySceneInfo &scene, const GeometryViewInfo &view, GeometryStream stream ) -> void;

    /** Whether a class of the camera table has any draw this frame. */
    MKT_NODISCARD auto HasGeometryClass( const GeometrySceneInfo &scene, GeometryClass geometryClass ) -> bool;

    /** Records one class of a stream. @p parameters starts with the geometry prefix
     * { u64 mScene; u64 mInstances; }, filled here; the class's pipeline is bound here too.
     *
     * A pass without a mesh pipeline draws every class on the vertex path. Only the final
     * stream keeps vertex lists for mesh-path classes, so vertex-only passes draw eFinal. */
    template<typename Parameters>
    auto RecordGeometryClass( RasterContext &context, const GeometrySceneInfo &scene, const GeometryViewInfo &view,
        const GeometryDrawAddresses &addresses, GeometryStream stream, GeometryClass geometryClass,
        const GeometryPipelines &pipelines, Parameters &parameters ) -> void {
        if ( !HasGeometryClass( scene, geometryClass ) ) {
            return;
        }

        const bool meshPath{ IsGeometryMeshPath( scene, geometryClass ) && pipelines.mMesh.mHandle };
        parameters.mScene = addresses.mScene;
        parameters.mInstances = addresses.GetInstances( geometryClass, meshPath );

        context.Bind( meshPath ? pipelines.mMesh : pipelines.mVertex );
        context.SetParameters( parameters );

        if ( meshPath ) {
            DispatchGeometryStream( context, view, stream, geometryClass );
        }
        else {
            DrawGeometryStream( context, scene, view, stream, geometryClass );
        }
    }

    /** A view culled against the frustum of @p viewProjection ( kGeometryCullFrustumBit is added ),
     * and against @p clipPlane when given: geometry where dot( plane, p ) < 0 is dropped. */
    MKT_NODISCARD auto MakeGeometryCullView( const core::float4x4 &viewProjection, core::u32 flags = 0,
        const core::float4 *clipPlane = nullptr ) -> GeometryCullView;

    /** Which draw table a view batch culls. */
    enum class GeometryDrawSet : core::u32 {
        eLight, /**< light paths ( static / cached / general ): shadows and light captures */
        eCamera, /**< classes ( opaque / mask / blend ), vertex path: clip-plane captures */
    };

    /** Light, capture and reflection views, culled on the GPU in one dispatch per batch.
     *
     * Each view gets its own copy of the draw table and instance list. Light batches: static opaque
     * instances pick a level of detail per view; positions come straight from the arena
     * ( kGeometryStaticPositionStride ) or the deformation cache ( kGeometryCachedPositionStride )
     * through the draw's vertexOffset.
     */
    class GeometryViewBatch {
    public:
        /** Fills this frame's views at upload time, after CPU frame preparation. */
        using ViewSource = eastl::function<void( eastl::vector<GeometryCullView> & )>;

        /** Asked before every frame, when set: whether to cull at all. Set it before Register; what
         * draws the batch must not run without it either. */
        auto SetCondition( eastl::function<bool()> condition ) -> void;
        /** Buffers that the views name and culling reads ( GeometryCullView::mShadowPages ). Before Register. */
        auto SetReads( eastl::span<const FGBufferHandle> buffers ) -> void;

        /** Registers the batch's lists and its reset, cull and finalize passes, as a part of @p group.
         * @param after Written by the pass that prepares the views; the upload follows it. */
        auto Register( FrameGraph &graph, eastl::string_view name, eastl::string_view group, core::u32 maxViews,
            GeometryDrawSet set = GeometryDrawSet::eLight, FGBufferHandle after = {} ) -> void;

        /** Sets this frame's views ( at most the registered maximum ). */
        auto SetViews( eastl::span<const GeometryCullView> views ) -> void;
        /** Replaces SetViews: @p source runs at the start of every upload. */
        auto SetViewSource( ViewSource source ) -> void;

        auto Use( FGTask &task, FGPipelineStage stage ) const -> void;
        /** Records one light path of one view ( light batches ). Push constants must already be set. */
        auto Draw( RasterContext &context, const GeometrySceneInfo &scene, core::u32 view, GeometryLightPath path ) const -> void;
        /** Records one class of one view ( camera batches ). Push constants must already be set. */
        auto Draw( RasterContext &context, const GeometrySceneInfo &scene, core::u32 view, GeometryClass geometryClass ) const -> void;

        MKT_NODISCARD auto GetInstanceList( RasterContext &context, core::u32 view ) const -> core::u64;

        MKT_NODISCARD auto GetViewCount() const -> core::u32;
        MKT_NODISCARD auto GetCommands() const -> FGBufferHandle;

    private:
        // [Internal usage]
        auto DrawSegment( RasterContext &context, const GeometrySceneInfo &scene, core::u32 view, core::usize segment ) const -> void;

        MKT_NODISCARD auto GetDrawBuffer( const GeometrySceneInfo &scene ) const -> FGBufferHandle;

    private:
        eastl::string mName{};
        eastl::string mPassGroup{};
        GeometryDrawSet mSet{};

        // Views to cull for.
        eastl::function<bool()> mCondition{};
        eastl::fixed_vector<FGBufferHandle, 2> mReads{};
        ViewSource mSource{};
        eastl::vector<GeometryCullView> mViews{};
        core::u32 mMaxViews{};
        FGBufferHandle mViewBuffer{};

        PartitionCulling mPartitions{};

        // Results.
        FGBufferHandle mCommands{};
        FGBufferHandle mInstances{};
        FGBufferHandle mCounts{};

        core::u32 mDrawCount{};       // light draws per view this frame
        core::u32 mInstanceCapacity{};// instances per view this frame
        eastl::array<core::u32, 4> mFirstDraw{};
        bool mIndirectCount{};
    };

    /** How much geometry a world holds. */
    struct GeometryStatistics {
        core::u32 mInstances{};
        core::u32 mMeshes{};
        core::u32 mMaterials{};

        core::u32 mCameraDraws{};
        core::u32 mLightDraws{};

        core::u32 mDeformationJobs{};
        core::u32 mWindInstances{};
    };

    /** Per-view geometry: binds the world's scene geometry into this view's graph, resolves
     * material descriptors, culls the camera ( frustum, two-phase Hi-Z occlusion ) and
     * publishes GeometrySceneInfo / GeometryViewInfo for every geometry consumer.
     *
     * Registration order: RegisterScene, RegisterCameraCulling, then after the seed depth
     * RegisterOcclusionCulling. The recovery depth pass belongs to the depth prepass.
     */
    class GeometryModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Geometry" };

        GeometryModule();

        auto RegisterScene( FrameGraph &graph ) -> void;

        /** Runs the world's own graph: prepare before this view's preparation,
         * execute before this view's graph. The first view in a frame does the work.
         */
        auto PrepareWorldGraph( core::u64 frame ) -> void;
        auto ExecuteWorldGraph( core::u64 frame ) -> void;
        auto RegisterCameraCulling( FrameGraph &graph, rhi::RenderResolution resolution ) -> void;

        /** Finds the clusters that this view draws; before what draws them. Nothing without virtual geometry. */
        auto RegisterClusterCulling( FrameGraph &graph, VirtualPhase phase ) -> void;
        /** After the seed depth: Hi-Z, final cull and stream finalization ( occlusion only ). */
        auto RegisterOcclusionCulling( FrameGraph &graph ) -> void;

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetFrustumCullingEnabled( bool enabled ) -> void;
        auto SetCullingDebugCamera( const scene::Camera *camera ) -> void;

        /** Draw only actors marked Static in the camera passes ( baked reflection probe captures ). */
        auto SetStaticActorsOnly( bool enabled ) -> void;
        auto SetOcclusionCullingEnabled( bool enabled ) -> void;

        /** Where the depth it culls against lies on the film ( TemporalModule::GetFilmShiftMatrix ). */
        auto SetFilmShift( const core::float4x4 &shift ) -> void;
        /**
         * Whether meshes that have clusters are drawn from them; before registering. Only where the visibility buffer
         * is what gets shaded, since no other pass draws the same triangles.
         */
        auto SetVirtualGeometryEnabled( bool enabled ) -> void;
        /** Whether that goes for what sways in the wind, too; before registering. */
        auto SetPlantClustersEnabled( bool enabled ) -> void;
        /**
         * Whether actor masks ( outlines ) draw clusters; before registering. Wherever the picture shows them, also when
         * rays meet them.
         */
        auto SetMaskClustersEnabled( bool enabled ) -> void;
        /** Whether a compute shader draws this view's small clusters; before registering. */
        auto SetComputeClustersEnabled( bool enabled ) -> void;
        /** Of the GPU Device's memory, for the clusters of this view's world. */
        auto SetClusterMemoryShare( core::f32 share ) -> void;
        /** Whether this view draws cards for far models; before registering. */
        auto SetImpostorsEnabled( bool enabled ) -> void;
        /** The pictures that far models of the world are drawn from, as placements number them. */
        MKT_NODISCARD auto GetImpostors() const -> eastl::span<const asset::ImpostorHandle>;
        /** Moves the materials' textures by some mips; before registering. Below zero is sharper. */
        auto SetMaterialMipBias( core::f32 mips ) -> void;
        /**
         * Static opaque instances take the coarsest level of detail whose error stays under a limit.
         * @param maximumError In pixels; zero draws full meshes.
         * @param size Of the image the camera renders.
         * @param frozen Keeps the levels of the moment it was set, to look at them from close by.
         */
        auto SetLevelsOfDetail( core::f32 maximumError, core::uint2 size, bool frozen ) -> void;
        /** Has all of them take one level, whatever its error; empty lets them choose again. */
        auto SetForcedLevel( eastl::optional<core::u32> level ) -> void;
        auto SetMeshesVisible( bool visible ) -> void;
        auto SetMeshShadersAllowed( bool allowed ) -> void;
        auto SetAccelerationBuildInputEnabled( bool enabled ) -> void;

        /** World extraction and table sizing, once per frame before execution. */
        auto PrepareWorld( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;

        MKT_NODISCARD auto IsOcclusionCullingEnabled() const -> bool;
        MKT_NODISCARD auto HasStylizedContours() const -> bool;

        /** Whether the world has materials that show their color whatever the light. */
        MKT_NODISCARD auto FollowsExposure() const -> bool;
        MKT_NODISCARD auto GetStatistics() const -> GeometryStatistics;
        MKT_NODISCARD auto GetSharedMaterialCount() const -> core::usize;
        /** Changes with any instance, transform, material or deformation edit ( shadow caching ). */
        MKT_NODISCARD auto GetContentRevision() const -> core::u64;

        /** Whether some meshes of the world are only coarse versions of their clusters, as of its last preparation. */
        MKT_NODISCARD auto HasStandIns() const -> bool;

        /** Arena range of a resident mesh, for ray tracing. */
        MKT_NODISCARD auto FindMeshAllocation( const MeshRenderData *mesh ) const -> const GeometryMeshAllocation *;
        /** The version of a mesh that the arenas hold ( MeshDetail ); the mesh itself where they don't. */
        MKT_NODISCARD auto GetResidentMesh( const MeshRenderDataHandle &mesh ) const -> MeshRenderDataHandle;
        MKT_NODISCARD auto GetGeometryLayoutRevision() const -> core::u64;

        // The world's clusters as rays meet them.
        /** Rays of this frame want them. */
        auto UseRayClusters() -> void;
        /** What rays of a recent frame hit, a bit per group of the world. */
        auto RequestClusters( eastl::span<const core::u32> groups ) -> void;
        /** Has a mesh in memory with an error of no more than @p error in its own space, whether anything hits it or not. */
        auto RequestClusterDetail( core::u32 virtualMesh, core::f32 error ) -> void;
        /** The clusters of a mesh, given as a whole; nothing while rays can't meet them. */
        MKT_NODISCARD auto FindRayClusters( const MeshRenderData *mesh ) const -> eastl::optional<RayClusterMesh>;
        MKT_NODISCARD auto GetRayClusters() const -> const VirtualRayGeometry *;
        /** What a surface may be off by in this view: x times its distance from the camera, plus y. */
        MKT_NODISCARD auto GetAllowedError() const -> core::float2;

        /** How many times more than that clusters may be off, for want of memory ( VirtualGeometryStatistics::mErrorScale ). */
        MKT_NODISCARD auto GetClusterErrorScale() const -> core::f32;

        /** Instance slot of @p entity in the world geometry, or kGeometryInvalidIndex. */
        MKT_NODISCARD auto FindInstanceSlot( entt::entity entity ) const -> core::u32;

        /** The instances a ray may hit: bounds it crosses, and those whose bounds don't hold every pose. */
        auto FindInstancesOnRay( const core::float3 &origin, const core::float3 &direction, eastl::vector<entt::entity> &entities ) const -> void;

        /** One draw of the instance's whole mesh, with @p firstInstance as its instance id. */
        MKT_NODISCARD auto GetInstanceDraw( core::u32 slot, core::u32 firstInstance ) const -> DrawIndexedIndirectCommand;
        /** Whether actor masks draw the instance from its clusters: its mesh may only stand in for them. */
        MKT_NODISCARD auto HasMaskClusters( core::u32 slot ) const -> bool;
        MKT_NODISCARD auto AreMaskClustersEnabled() const -> bool;
        /** What this view culls against, without occlusion. */
        MKT_NODISCARD auto GetCameraView() const -> GeometryCullView;
        /** The slot's object-to-world transform, exactly as geometry shaders read it. */
        MKT_NODISCARD auto GetInstanceTransform( core::u32 slot ) const -> core::float4x4;
        /** Changes whenever the slot's deformation cache output ( skinning, displacement ) changes; zero if it has none. */
        MKT_NODISCARD auto GetDeformationRevision( core::u32 slot ) const -> core::u64;

        ~GeometryModule();

    private:
        // [Internal types]
        struct PackedMaterial {
            const material::SurfaceMaterial *mSurface{};
            core::u64 mRevision{};

            auto operator==( const PackedMaterial & ) const -> bool = default;
        };

    private:
        // [Internal usage]
        auto RegisterSceneImports( FrameGraph &graph ) -> void;
        auto RegisterSceneUpload( FrameGraph &graph ) -> void;
        auto RegisterViewLists( FrameGraph &graph, const core::uint2 &size ) -> void;
        auto RegisterCull( FrameGraph &graph, eastl::string_view name, GeometryStream stream, bool finalCull ) -> void;
        auto RegisterFinalize( FrameGraph &graph, GeometryStream stream ) -> void;
        auto RegisterHiZ( FrameGraph &graph ) -> void;
        /** Copies the camera's culling counters out after its last cull and reads them back. */
        auto RegisterCullStatistics( FrameGraph &graph ) -> void;

        auto SortBlendDraws() -> void;
        auto PrepareView( TransferContext &context, core::Blackboard &blackboard ) -> void;
        auto PrepareStreams( TransferContext &context, core::Blackboard &blackboard ) -> void;
        auto ResolveMaterials( TransferContext &context, const GeometrySceneInfo &info ) -> void;

        MKT_NODISCARD auto BuildCullView( bool occlusion ) const -> GeometryCullView;
        MKT_NODISCARD auto PushTexture( TransferContext &context, const rhi::TextureHandle &texture ) -> core::i32;

    private:
        core::Ref<WorldRenderState> mWorldState{};
        GeometryWorld *mWorld{};
        const scene::World *mScene{};
        const scene::Camera *mCamera{};
        core::float4x4 mFilmShift{ 1.0f };
        core::f32 mMaterialMipBias{};
        bool mImpostorsEnabled{};
        const scene::Camera *mCullingDebugCamera{};

        // View material table: world parameters plus this graph's descriptors.
        eastl::vector<MeshMaterialInfo> mMaterials{};
        eastl::vector<core::u32> mDirtyMaterials{};
        eastl::vector<PackedMaterial> mPackedMaterials{}; /**< what each row was packed from */

        eastl::vector<material::MaterialGraphBinding> mGraphBindings{};
        MaterialGraphPayload mGraphPayload{};

        // Textures and buffers as last seen.
        ankerl::unordered_dense::map<const rhi::ITexture *, core::i32> mFrameTextures{};
        core::u64 mResidencyRevision{ ~core::u64{} };
        core::u64 mMaterialContentRevision{};
        core::u64 mMaterialAddress{};

        bool mHasStylizedContours{};
        bool mHasAnime{};
        bool mFollowsExposure{};
        bool mHasAfterDepthOfField{};// some material draws after depth of field

        // Blend draws in back-to-front order for this camera.
        eastl::vector<core::u32> mBlendOrder{};
        eastl::vector<core::u64> mBlendKeys{};

        // Culling.
        PartitionCulling mFirstPartitions{}; /**< for the only cull, or the seed */
        PartitionCulling mFinalPartitions{}; /**< for the final one with occlusion */
        core::u32 mViewFrame{ 2 };           /**< stamps the history, which looks two frames back */
        bool mFrustumCullingEnabled{ true };
        bool mStaticActorsOnly{};
        bool mOcclusionCullingEnabled{};
        bool mOcclusionHistoryValid{};
        GeometryHiZFrame mLastHiZ{}; /**< the last frame's */
        core::uint2 mHiZSize{};

        // Virtual geometry.
        VirtualCulling mClusterCulling{};
        bool mVirtualGeometryEnabled{};
        bool mPlantClustersEnabled{};
        bool mComputeClustersEnabled{};
        bool mMaskClustersEnabled{};

        // Levels of detail.
        core::f32 mLodError{};
        core::uint2 mLodSize{};
        bool mLodsFrozen{};
        eastl::optional<core::u32> mForcedLevel{};
        core::float4x4 mFrozenViewProjection{ 1.0f };

        // What to draw.
        bool mMeshesVisible{ true };

        // Paths the device allows.
        bool mMeshShadersAllowed{ true };
        bool mAccelerationBuildInput{};
        bool mIndirectCount{};
        bool mUseMeshShaders{};

        FGPipelineHandle mResetPipeline{};
        FGPipelineHandle mCullPipeline{};
        FGPipelineHandle mFinalizePipeline{};
        FGPipelineHandle mHiZPipeline{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_MODULE_HH
