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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_CULL_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_CULL_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/ReferenceCounted.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryMeshDraws.hh>
#include <Renderer/ForwardRenderer/Passes/SheenModule.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/SparseBufferUpload.hh>

#include <Scene/World.hh>
#include <Scene/Wind.hh>

#include <Renderer/Core/MaterialGraphPayload.hh>

namespace mikoto::renderer {

    inline constexpr core::i32 kInvalidTextureID{ -1 };
    inline constexpr core::u32 kMaxActiveLights{ 16'384 };
    inline constexpr core::u32 kMaxUniqueModels{ 100'000 };
    inline constexpr core::u32 kMaxRenderableEntities{ 700'000 };
    // Mirrored by GeometryDraw_Helpers.slang. Counts are All/Opaque/Transparent.
    inline constexpr core::u32 kGeometryCullGroupSize{ 64 };
    inline constexpr core::u32 kGeometryAllCount{ 0 };
    inline constexpr core::u32 kGeometryOpaqueCount{ 1 };
    inline constexpr core::u32 kGeometryTransparentCount{ 2 };
    inline constexpr core::u32 kGeometryDrawCountEntries{ 3 };
    inline constexpr core::u32 kGeometryCullEnabledBit{ 1u << 31 };
    inline constexpr core::u32 kGeometryIndirectCountBit{ 1u << 30 };
    inline constexpr core::usize kGeometryGroupCountAlignment{ 8 };

    inline constexpr core::u32 kVertexBufferSizeMB{ 1024 };
    inline constexpr core::u32 kIndexBufferSizeMB{ 1024 };

    // Mirrored by GeometryOcclusion_Helpers.slang and GeometryHiZBuild_Comp.slang.
    inline constexpr core::u32 kGeometryHiZMaxLevels{ 16 };
    inline constexpr core::u32 kGeometryHiZBuildGroupSize{ 8 };

    // Position-only shadow batches choose their storage before vertex execution.
    enum class GeometryShadowDrawPath : core::u32 {
        eGeneral,
        eStatic,
        eCached,
        eCount
    };
    inline constexpr core::usize kGeometryShadowDrawPathCount{ core::as<core::usize>( GeometryShadowDrawPath::eCount ) };

    struct GeometryViewDrawOptions {
        core::float4 mClipPlane{};// Optional inward plane; keep its positive half-space.
        core::u32 mShadowResolution{};
        core::f32 mShadowError{};// Shadow texels; zero retains original geometry.
        bool mPositionOnly{};
    };
    inline constexpr core::usize kGeometryStaticPositionStride{ sizeof( core::float3 ) };
    inline constexpr core::usize kGeometryCachedPositionStride{ sizeof( core::float4 ) };
    // 48-byte mesh starts preserve the packed stream's 16-byte alignment and
    // make every static position base divisible by the 12-byte vertex stride.
    inline constexpr core::usize kGeometryAttributeAlignment{ 48 };

    // Material information
    struct alignas( 16 ) MeshMaterialInfo {
        core::float4 mBaseColorFactor{};
        core::float4 mEmissiveFactor{};
        core::float4 mDiffuseFactor{};
        core::float4 mSpecularFactor{}; // RGB specular factor, W glossiness factor.

        core::f32 mMetallicFactor{};
        core::f32 mRoughnessFactor{};
        core::f32 mAlphaMask{};
        core::f32 mAlphaMaskCutoff{};
        core::f32 mEmissiveStrength{};

        core::i32 mBaseColorTextureSet{};
        core::i32 mMetallicRoughnessTextureSet{};
        core::i32 mSpecularGlossinessSet{};
        core::i32 mNormalTextureSet{};
        core::i32 mOcclusionTextureSet{};
        core::i32 mEmissiveTextureSet{};

        // Texture indices
        core::i32 mAlbedoIndex{ kInvalidTextureID };
        core::i32 mDiffuseIndex{ kInvalidTextureID };
        core::i32 mNormalIndex{ kInvalidTextureID };
        core::i32 mMetallicIndex{ kInvalidTextureID };
        core::i32 mRoughnessIndex{ kInvalidTextureID };
        core::i32 mAoIndex{ kInvalidTextureID };
        core::i32 mEmissiveIndex{ kInvalidTextureID };
        core::i32 mMetallicRoughnessIndex{ kInvalidTextureID };
        core::i32 mSpecularGlossinessIndex{ kInvalidTextureID };

        core::i32 mIsBloomy{ MKT_SHADER_FALSE };

        core::i32 mWorkflow{};

        core::i32 mPadding[2]{};
        // xyz: screen-space scatter scale, weight, shading model; w: cell bands.
        core::float4 mSubsurface{};
        core::float4 mSurfaceShading{};
        core::float4 mSubsurfaceColorOpacity{ 1.0f, 1.0f, 1.0f, 0.0f };
        core::i32 mClearCoatNormalIndex{ kInvalidTextureID };
        core::i32 mClearCoatNormalTextureSet{};
        core::f32 mClearCoatNormalScale{ 1.0f };
        core::f32 mNormalScale{ 1.0f };
        core::float4 mSubsurfaceTransmission{};// Precomputed profile attenuation RGB.
        core::float4 mUvTransform{ 1, 1, 0, 0 };
        core::float4 mHeightMapping{};
        core::i32 mHeightIndex{ -1 };
        core::u32 mHeightUVSet{};
        core::u32 mHeightPadding[2]{};
        core::float4 mCheckerboardColorA{};// RGB tint, enabled in W.
        core::float4 mCheckerboardColorB{};// RGB tint, world-space cell size in W.
        core::float4 mCheckerboardOffset{};
        // KHR_materials_sheen: RGB factor/roughness; texture IDs/UV sets; visibility and lookup.
        core::float4 mSheenColorRoughness{};
        glm::ivec4 mSheenTextureInfo{ -1, -1, 0, 0 };
        glm::uvec4 mSheenOptions{};
        // KHR_materials_specular: linear RGB/strength; texture indices/UVs; enabled.
        core::float4 mSpecularColorStrength{ 1.0f };
        glm::ivec4 mSpecularTextureInfo{ -1, -1, 0, 0 };
        glm::uvec4 mSpecularOptions{};
        // KHR_materials_iridescence: factor, IOR, thickness endpoints (nm).
        core::float4 mIridescence{ 0.0f, 1.3f, 100.0f, 400.0f };
        glm::ivec4 mIridescenceTextureInfo{ -1, -1, 0, 0 };
        // KHR_texture_transform: two affine UV rows per MapType.
        eastl::array<core::float4, static_cast<core::usize>( material::MapType::eCount ) * 2> mTextureTransforms{};
        material::ColorGradientSettings mColorGradient{};
        material::MaterialGraphBinding mGraph{};
    };

    // Geometry information
    struct alignas( 16 ) MeshGeometryInfo {
        core::float4x4 mTransform{};

        // Index into the buffer
        // of list of skinning matrices
        core::i32 mSkinningMatricesID{ -1 };

        // A mesh could not be animated but still have an armature that deforms it
        // the final pose is passed as a list of matrices we can fetch using mSkinningMatricesID
        core::i32 mHasArmature{ MKT_SHADER_FALSE };

        // Byte offset into the growable shared attribute arena, not a table index.
        // The existing 1 GiB arena budget fits 32-bit byte offsets.
        // Zero is a valid position offset; absent joint streams have offset zero.
        core::u32 mPositionOffset{};

        // For entity selection
        core::u32 mObjectID{};

        core::u32 mIsHighlighted{};

        // Reuses GPU padding so shadow shaders can skip material/UV fetches for opaque casters.
        core::u32 mAlphaMode{};

        // Bit 0: double-sided materia.
        // Bit 1: mirrored instance transform.
        core::u32 mFaceFlags{};
        core::u32 mMaterialIndex{};

        // Mesh-local deformation shared by every instance using the same pose.
        // Zero selects the vertex-skinning fallback.
        rhi::DeviceAddress mSkinnedPositions{};
        rhi::DeviceAddress mSkinnedNormals{};

        core::float4 mFoliageMotion{};// Height, trunk bend, branch motion, leaf flutter.
        core::float4 mFoliageWind{};  // Shared field velocity and scene time.
        core::float4 mFoliageShape{}; // Local root height and frequency.

        // These are byte offsets too. Buffer growth only changes the pass's base
        // address; arena compaction refreshes the affected instance/draw records.
        core::u32 mNormalOffset{};
        core::u32 mColorOffset{};
        core::u32 mUv0Offset{};
        core::u32 mUv1Offset{};
        core::u32 mJoints0Offset{};
        core::u32 mWeights0Offset{};
        core::u32 mJoints1Offset{};
        core::u32 mWeights1Offset{};
    };

    // CPU-only allocation metadata. No allocation table is uploaded to the GPU.
    struct MeshAllocation {
        eastl::array<core::u32, kMeshStreamCount> mStreamOffsets{};
        core::u32 mAllocationIndex{};
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mShadowFirstIndex{};
        MeshletStreams mMeshlets{};
        MeshletStreams mOrderedMeshlets{};
        core::u32 mMeshletOffset{};
    };

    struct MeshletDebugDraw {
        core::u32 mDrawIndex{};
        core::u32 mFirstInstance{};
        core::u32 mInstanceCount{};
        core::u32 mMeshletOffset{};
        core::u32 mColorSeed{};
        MeshletStreams mMeshlets{};
    };

    // Shared with MeshletDebug_Helpers.slang. Dispatch and culling use the same
    // arena addresses and stable geometry/primitive identities.
    struct MeshletDrawParameters {
        core::u64 mGeometry{};
        core::u64 mSkinning{};
        core::u64 mAttributes{};
        core::u64 mCamera{};
        core::u64 mMaterials{};
        core::u64 mMeshlets{};
        core::u64 mMeshletVertices{};
        core::u64 mMeshletTriangles{};
        core::u64 mTriangleMeshletIds{};
        core::u64 mDrawCommands{};
        core::u32 mDrawIndex{};
        core::u32 mFirstInstance{};
        core::u32 mMeshletOffset{};
        core::u32 mJobCount{};
        core::u32 mColorSeed{};
        core::u32 mSampler{};
        core::u64 mVisibleMeshlets{};
        core::u64 mCullFrame{};
        core::u32 mMeshletCount{};
        core::u32 mCullMode{};
    };

    struct MeshletCullBatch {
        MeshletDrawParameters mParameters{};
        core::u32 mStreamOffset{};
    };

    struct GeometryCullModuleInfo;

    class GeometryAllocator {
    public:
        MKT_NODISCARD auto Get( core::u32 index ) const -> const MeshAllocation &;
        MKT_NODISCARD auto GetOrAllocate( const MeshRenderDataHandle &mesh ) -> const MeshAllocation &;

        // Size allocations during world preparation; record uploads in graph passes.
        // Returns true when new meshes/repacking require refreshing direct offsets
        // and the indexed commands that address the shared index arena.
        MKT_NODISCARD auto Prepare( FGResourcePreparationContext &ctx, core::Blackboard &blackboard ) -> bool;
        auto Flush( CommandContext &ctx, core::Blackboard &blackboard ) -> void;
        // A later mesh-shader view can request the optional arena after raster preparation.
        auto PrepareMeshlets( FGResourcePreparationContext &context, const GeometryCullModuleInfo &info ) -> void;
        /** Reports pending arena writes, including preparation by a view that skipped rendering.
         * @return True until a meshlet consumer records the pending arena upload.
         */
        MKT_NODISCARD auto IsMeshletUploadRequired() const -> bool;
        auto Clear() -> void;

        /** Mark allocations used by this view; inactive ranges are compacted after a grace period. */
        auto Touch( core::u32 index, core::u64 frame ) -> void;
        auto CollectUnused( core::u64 frame ) -> void;

    private:
        bool mRepack{};
        bool mUploadMeshlets{};
        rhi::DeviceAddress mMeshletAddress{};

        eastl::vector<core::u64> mLastSeen{};
        eastl::vector<core::u32> mFreeSlots{};

        // Immutable sources pin cache identities, preventing stale allocations
        // if a deleted MeshNode's address is reused by a later model import.
        eastl::vector<MeshAllocation> mAllocations{};
        eastl::vector<MeshRenderDataHandle> mSources{};
        eastl::vector<core::u64> mUploadedRevisions{};
        ankerl::unordered_dense::map<const MeshRenderData *, core::u32> mAllocationIndices{};

        core::usize mIndexCount{};
        core::usize mUploadedCount{};
        core::usize mAttributeBytes{};
        core::usize mMeshletBytes{};
    };

    // CPU world-space results shared by every view of one scene. No component
    // pointers are retained, so EnTT storage moves cannot invalidate this cache.
    struct SceneGeometryCache : public core::RevisionTracked {
        struct Entry {
            entt::entity mEntity{ entt::null };
            core::u64 mRevision{};
            core::u64 mWorldRevision{};
            core::u64 mMeshRevision{};
            MeshRenderDataHandle mMesh{};
            core::RefConst<asset::Model> mModel{};// Pins the immutable mesh node and its skin binding.
            const asset::MeshNode *mNode{};
            bool mPosed{};
            core::float4x4 mTransform{ 1.0f };
            core::float3 mCenter{};
            core::float3 mExtent{};
            core::u32 mMirrored{};
        };

        // Entity index addresses the entry; the full handle rejects recycled generations.
        eastl::vector<Entry> mEntries{};

        // Storage membership changes invalidate only the affected entity.
        auto InvalidateMembership( entt::entity entity ) -> void;
        MKT_NODISCARD auto Resolve( entt::entity entity ) -> Entry &;
    };

    struct GeometryCullModuleInfo {
        FGBufferHandle mMaterialsBuffer{};
        FGBufferHandle mSubsurfaceKernels{};
        FGBufferHandle mGeometryBuffer{};// Draw-ordered MeshGeometryInfo records, shared by mesh passes.
        FGBufferHandle mInstanceBuffer{};
        FGBufferHandle mDrawInstanceBuffer{};
        FGBufferHandle mSkinningBuffer{};
        FGBufferHandle mSkinningCacheBuffer{};
        FGBufferHandle mAttributeBuffer{};
        FGBufferHandle mMeshletCullFrame{};
        FGBufferHandle mVisibleMeshlets{};
        FGBufferHandle mMeshletDispatchOffsets{};
        eastl::vector<MeshletCullBatch> mMeshletCullBatches{};
        core::u32 mMeshletDispatchCount{};
        FGBufferHandle mMeshletBuffer{};// Shared by mesh geometry passes and the optional meshlet view.
        bool mUseMeshShaders{};
        bool mUseShadowTaskShaders{};
        MeshletCullingMode mMeshCullingMode{ MeshletCullingMode::eCompute };
        GeometryMeshDrawStream mMeshDraws{};
        GeometryMeshDrawStream mSeedMeshDraws{};
        GeometryMeshDrawStream mRecoveryMeshDraws{};
        FGBufferHandle mIndexBuffer{};

        FGSamplerHandle mBasicSampler{};
        FGSamplerHandle mMaterialSampler{};

        FGBufferHandle mIndirectBuffer{};
        FGBufferHandle mUnculledIndirectBuffer{};
        FGBufferHandle mDrawBoundsBuffer{};
        FGBufferHandle mCompactedIndirectBuffer{};
        FGBufferHandle mIndirectCountBuffer{};
        FGBufferHandle mDrawGroupOffsets{};
        FGBufferHandle mFrustumIndirectBuffer{};
        FGBufferHandle mOcclusionSeedIndirectBuffer{};
        FGBufferHandle mOcclusionRecoveryIndirectBuffer{};
        FGBufferHandle mOcclusionVisibilityBuffer{};
        FGBufferHandle mOcclusionFrameBuffer{};
        eastl::array<FGTextureHandle, kGeometryHiZMaxLevels> mHiZLevels{};
        core::u32 mHiZLevelCount{};

        // CPU command counts refreshed by GeometryPrepareView, including unchanged frames.
        // Hidden meshes publish zero counts without retiring their GPU allocations.
        // These are maximum command counts; visible counts remain GPU-owned.
        core::u32 mDrawCount{};
        core::u32 mOpaqueDrawCount{};
    };

    class WorldRenderState;

    /** World-owned extraction, stable slots and deformation caches.
     * Views retain only their binding records, draw order and visibility/history.
     * Adapted from Wicked's Scene ownership, with Mikoto graph-local bindings:
     * https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/wiScene.h
     */
    struct WorldGeometryData {
        WorldGeometryData();

        static constexpr core::u32 kInvalidSlot{ ~core::u32{} };
        struct SkinningPalette {
            eastl::array<core::float4x4, asset::kMaxBonesPerMesh> mBoneTransforms{};
        };
        struct SkinningSlot {
            core::RefConst<asset::Model> mModel{};
            core::u64 mRevision{};
            core::u64 mLastSeen{};
            bool mValid{};
        };
        struct SkinningJob {
            core::u32 mGeometryIndex{};
            core::u32 mPaletteIndex{};
            core::u32 mMaterialIndex{};
            core::u32 mVertexCount{};
            rhi::DeviceAddress mPositions{};
            rhi::DeviceAddress mNormals{};
        };

        struct TransparentDraw {
            core::u64 mKey{};
            DrawIndexedIndirectCommand mCommand{};
        };

        struct InstanceBounds {
            core::float3 mCenter{};
            core::float3 mExtent{};
            bool mCullable{};
        };

        struct MeshBatchInfo {
            core::usize mInstanceCount{};
            bool mBoundsDirty{};
            core::u32 mGeometryIndex{};
            core::u64 mMeshRevision{};
            eastl::vector<core::u32> mSlots{};
        };

        struct MaterialSlot {
            material::MaterialHandle mSource{};
            core::u64 mRevision{};
            core::u64 mLastSeen{};
            core::u64 mResidencyRevision{ ~core::u64{} };
            MeshMaterialInfo mParameters{};
            bool mParametersReady{};
            bool mHasContours{};
            core::u64 mClassificationRevision{};
            core::u32 mAlphaMode{};
            core::u32 mFaceFlags{};
            bool mClassificationValid{};
            const material::SurfaceMaterial *mSurface{};
            bool mUsesFoliageWind{};
            bool mUsesDisplacement{};
        };

        struct InstanceSlot {
            entt::entity mEntity{ entt::null };
            core::u64 mLastSeen{};
            InstanceBounds mBounds{};
            core::u32 mMaterialSlot{ kInvalidSlot };
            core::u32 mGeometryIndex{ kInvalidSlot };
            const MeshRenderData *mMesh{};// Pinned by GeometryAllocator.
            core::u64 mDerivedRevision{};
            core::RevisionTracked::Revision mMaterialRevision{};
            core::RevisionTracked::Revision mSettingsRevision{};
            bool mUploaded{};
        };

        struct DrawInstance {
            core::u32 mSlot{};
            core::u32 mDebugFlags{};
        };

        struct alignas( 16 ) DrawBounds {
            core::float4 mCenter{};
            core::float4 mExtent{};// w == 1 only if every instance is safely bounded.
        };

        scene::WindField mFoliageWindField{};
        GeometryAllocator mGeometryAllocator{};
        // Advances only when shared world data is cooked; views reuse this generation.
        core::u64 mPreparationRevision{};
        eastl::shared_ptr<SceneGeometryCache> mSharedCache{};
        core::RevisionTracked::Revision mChangesRevision{};
        core::RevisionTracked::Revision mPreparedSettingsRevision{};
        bool mRefreshMembership{ true };
        // Full handles distinguish recycled actor generations when deduplicating edits.
        eastl::vector<entt::entity> mQueuedEntities{};
        eastl::vector<entt::entity> mChangedInstances{};
        eastl::vector<entt::entity> mDynamicInstances{};
        eastl::vector<core::u32> mChangedBounds{};
        // Sparse actor-index lookup; InstanceSlot checks the full handle generation.
        eastl::vector<core::u32> mInstanceSlots{};
        eastl::vector<InstanceSlot> mInstanceStates{};
        eastl::vector<MaterialSlot> mMaterialStates{};
        ankerl::unordered_dense::map<const material::IMaterial *, core::u32> mMaterialSlots{};
        eastl::vector<core::u32> mFreeInstances{};
        eastl::vector<core::u32> mFreeMaterials{};
        SparseBufferUpload<MeshGeometryInfo> mInstanceUpload{};
        eastl::vector<MeshGeometryInfo> mGeometryList{};
        // Indexed by persistent geometry allocation, independently of any camera.
        eastl::vector<MeshBatchInfo> mMeshBatchInfos{};
        rhi::DeviceAddress mSkinningCacheAddress{};
        eastl::vector<SkinningPalette> mSkinningInfo{};
        ankerl::unordered_dense::map<std::pair<core::u64, const asset::MeshNode *>, core::u32> mSkinningSlots{};
        eastl::vector<SkinningSlot> mSkinningStates{};
        eastl::vector<core::u32> mFreeSkinningSlots{};
        eastl::vector<core::u32> mDirtySkinningSlots{};
        eastl::vector<SkinningJob> mSkinningJobs{};
        ankerl::unordered_dense::map<std::pair<core::u32, core::u64>, core::u32> mSkinningJobIndices{};
        core::usize mSkinningCacheBytes{};
        bool mWarnedSkinningCacheCapacity{};

        core::u64 mPreparedWorldRevision{ ~core::u64{} };
        core::u64 mStagedRevision{ ~core::u64{} };
        core::u64 mUploadedRevision{ ~core::u64{} };
        core::u64 mSkinnedRevision{ ~core::u64{} };
        core::u64 mMembershipRevision{};
        core::u64 mContentRevision{};
        core::u64 mDrawRevision{};
        core::u64 mPreparedDrawContent{ ~core::u64{} };
        core::u64 mPreparedDrawMembership{ ~core::u64{} };
        rhi::DeviceAddress mPreparedDrawAddress{};
        core::usize mPreparedDrawCount{};
        bool mMembershipDirty{ true };

        eastl::shared_ptr<FGSharedBufferStorage> mAttributes{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mIndices{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mMeshlets{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mDrawGeometry{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mInstances{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mPalettes{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mDeformation{ eastl::make_shared<FGSharedBufferStorage>() };
    };

    class GeometryCullModule final : public core::RevisionTracked {
    public:
        GeometryCullModule();
        ~GeometryCullModule();

        auto RegisterGeometryFilterPass( FrameGraph &graph ) -> void;
        auto RegisterSceneUploadPass( FrameGraph &graph ) -> void;
        auto RegisterSkinningPass( FrameGraph &graph ) -> void;
        auto RegisterFrustumCullPass( FrameGraph &graph ) -> void;
        // Optional meshlet consumers register this after ordinary instance visibility.
        auto RegisterMeshletCullPass( FrameGraph &graph, MeshletCullingMode mode ) -> void;
        // Register after the seed depth prepass and before any final geometry consumers.
        auto RegisterOcclusionCullPass( FrameGraph &graph, rhi::RenderResolution resolution ) -> void;

        auto SetScene( const scene::World *scene ) -> void;
        auto PrepareWorld( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;
        auto SetFoliageWindEnabled( bool enabled ) -> void;

        auto SetCamera( const scene::Camera *camera ) -> void;
        auto SetMeshletViewEnabled( bool enabled ) -> void;
        auto SetFrustumCullingEnabled( bool enabled ) -> void;
        auto SetOcclusionCullingEnabled( bool enabled ) -> void;
        auto SetMeshesVisible( bool visible ) -> void;

        auto SetCullingDebugCamera( const scene::Camera *camera ) -> void;

        // Draw-level metadata, not an instance traversal. Valid until the next geometry preparation.
        MKT_NODISCARD auto GetMeshletDebugDraws() const -> eastl::vector<MeshletDebugDraw>;
        MKT_NODISCARD auto GetMeshletCullFrame( CommandContext &context, const GeometryCullModuleInfo &info, bool allowHiZ ) const -> GeometryMeshCullFrame;
        /** Changes with command membership/order, classification and arena repacking, not with
         *  camera motion or GPU visibility. Consumers can cache their job layout.
         */
        MKT_NODISCARD auto GetMeshDrawRevision() const -> core::u64;
        MKT_NODISCARD auto GetMeshDrawCommands() const -> std::span<const DrawIndexedIndirectCommand>;
        MKT_NODISCARD auto GetMeshAllocation( core::u32 firstInstance ) const -> const MeshAllocation &;
        MKT_NODISCARD auto IsMeshDrawBlended( core::u32 firstInstance ) const -> bool;
        MKT_NODISCARD auto IsMeshDrawCullable( core::u32 firstInstance ) const -> bool;

        MKT_NODISCARD auto HasStylizedContours() const -> bool;

        /** Appends conservative light/capture-view instance runs with stable packed IDs.
         * @param viewProjection View's clip transform; main-camera occlusion is never used.
         * @param commands Destination command arena; its existing prefix is preserved.
         * @param capacity Maximum total commands, including the existing prefix.
         * @param testedInstances Receives the number of tested instances.
         * @param culledInstances Receives the number rejected by conservative bounds.
         * @param paths Optional parallel classification output for position-only shadow shaders.
         * @param options Additional clip plane, position-only filtering and shadow LOD budget.
         * @return True on success. False rolls back this view's suffix for an unculled fallback.
         */
        auto AppendViewDraws(
            const core::float4x4 &viewProjection,
            eastl::vector<DrawIndexedIndirectCommand> &commands, core::usize capacity,
            core::u32 &testedInstances, core::u32 &culledInstances,
            eastl::vector<GeometryShadowDrawPath> *paths = nullptr,
            const GeometryViewDrawOptions &options = {} ) const -> bool;

        auto AppendHighlightedDraws( eastl::vector<DrawIndexedIndirectCommand> &commands ) const -> void;

        MKT_NODISCARD auto GetSharedMaterialCount() const -> core::usize;
        MKT_NODISCARD auto GetShadowCasterBatchCount() const -> core::u32;

        MKT_NODISCARD auto GetShadowCasterRevision() const -> core::u64;
        MKT_NODISCARD auto GetInstanceUploadStatistics() const -> const SceneUploadStatistics &;
        MKT_NODISCARD auto GetMaterialUploadStatistics() const -> const SceneUploadStatistics &;

    private:
        auto RegisterDrawCompactionPasses( FrameGraph &graph ) -> void;
        auto BuildDrawCommands() -> void;
        auto SortTransparentDraws( bool force ) -> core::u32;
        auto UpdateDrawBounds( CommandContext &context, FGBufferHandle buffer, core::u32 firstReordered ) -> void;
        auto UpdateDrawDebugFlags() -> void;
        auto UpdateStreamOffsets( core::u32 slot ) -> void;

        MKT_NODISCARD auto IsSceneUploadRequired() const -> bool;
        MKT_NODISCARD auto IsSkinningRequired() const -> bool;
        /** Selects shared draw storage or a private view override, invalidating changed selections.
         *
         * @return Retained backing for this view's imported draw records.
         */
        MKT_NODISCARD auto GetDrawGeometryStorage() -> eastl::shared_ptr<FGSharedBufferStorage>;
        auto ResetGeometryData() -> void;
        auto InitGeometryData( CommandContext &ctx, core::Blackboard &b ) -> void;
        auto PrepareSceneGeometry( FGResourcePreparationContext &ctx, core::Blackboard &b ) -> void;

        auto UpdateMaterialClassification( core::u32 slot ) -> void;
        auto PrepareCaptureMaterials() -> void;
        /** Selects parameter storage without changing the world's material identity.
         *
         * @return Shared parameters, or private fallback parameters during self-capture.
         */
        MKT_NODISCARD auto GetViewMaterialState( core::u32 slot ) -> WorldGeometryData::MaterialSlot &;
        auto UpdateMaterials( CommandContext &ctx, core::Blackboard& blackboard ) -> void;
        auto UpdateInstance( core::u32 slot, const SceneGeometryCache::Entry &derived,
            core::u32 objectID, bool highlighted, core::i32 skinningPalette ) -> void;

        MKT_NODISCARD auto IsInstanceUpdateRequired( core::u32 slot, const SceneGeometryCache::Entry &derived,
            core::u32 objectID, bool highlighted, core::i32 skinningPalette ) const -> bool;

        auto RetireUnusedSlots() -> void;
        auto RebuildInstanceMembership() -> void;
        auto ProcessInstance( entt::entity entity, bool rebuildMembership ) -> void;
        auto QueueInstanceChange( entt::entity entity ) -> void;
        auto ResolveMesh( core::u32 instanceSlot, const MeshRenderDataHandle &mesh ) -> void;

        auto CacheSkinning( MeshGeometryInfo &geometry, const MeshRenderData &mesh, core::u32 geometryIndex ) -> void;
        auto PrepareSkinningData( FGResourcePreparationContext &context, core::Blackboard &b ) -> void;
        auto UploadSkinningData( CommandContext &context, core::Blackboard &b ) -> void;
        auto RetireSkinningSlots() -> void;

        auto PrepareIndirectDraw( CommandContext &context, core::Blackboard &b ) -> void;
        auto UploadIndirectDraw( CommandContext &context, core::Blackboard &b ) -> void;

        MKT_NODISCARD auto ResolveInstance( entt::entity entity ) -> core::u32;
        MKT_NODISCARD auto FindInstance( entt::entity entity ) const -> core::u32;
        MKT_NODISCARD auto ResolveMaterial( const material::MaterialHandle &material, core::u32 cachedSlot ) -> core::u32;
        MKT_NODISCARD auto PushTextureID( CommandContext &ctx, renderer::rhi::TextureHandle handle ) -> core::i32;
        MKT_NODISCARD auto ResolveSkinningPalette( core::u64 animatorID, const asset::MeshNode &mesh, core::RefConst<asset::Model> model ) -> core::i32;

    private:
        bool mFoliageWindEnabled{ true };

        using SkinningPalette = WorldGeometryData::SkinningPalette;
        using SkinningSlot = WorldGeometryData::SkinningSlot;
        using SkinningJob = WorldGeometryData::SkinningJob;
        using TransparentDraw = WorldGeometryData::TransparentDraw;
        using InstanceBounds = WorldGeometryData::InstanceBounds;
        using MeshBatchInfo = WorldGeometryData::MeshBatchInfo;
        using MaterialSlot = WorldGeometryData::MaterialSlot;
        using InstanceSlot = WorldGeometryData::InstanceSlot;
        using DrawInstance = WorldGeometryData::DrawInstance;
        using DrawBounds = WorldGeometryData::DrawBounds;

        // Draw commands index the packed draw-instance list, not persistent slots.
        MKT_NODISCARD auto GetInstanceBounds( core::u32 drawInstance ) const -> const InstanceBounds &;

    private:
        static constexpr core::u32 kInvalidSlot{ ~core::u32{} };
        // Positions and normals share this budget. Cache overflow repeats
        // bone blending in shadow, depth, picking and shading vertex passes.
        // Storage still grows with the active payload rather than reserving the full budget.
        static constexpr core::usize kSkinningCacheSizeMB{ 512 };

        core::Ref<WorldRenderState> mWorldState{};
        WorldGeometryData *mShared{};
        core::u64 mSeenMembershipRevision{ ~core::u64{} };
        core::u64 mSeenContentRevision{ ~core::u64{} };
        core::u64 mSeenBoundsRevision{ ~core::u64{} };
        bool mUploadShared{};
        bool mSkinShared{};
        bool mUsingSharedDrawRecords{};
        eastl::shared_ptr<FGSharedBufferStorage> mPrivateDrawGeometry{ eastl::make_shared<FGSharedBufferStorage>() };
        eastl::shared_ptr<FGSharedBufferStorage> mActiveDrawGeometry{};
        eastl::vector<core::u32> mInstanceDrawIndices{};

        struct MaterialBinding {
            material::MaterialHandle mSource{};
            core::u64 mRevision{};
        };
        eastl::vector<MaterialBinding> mMaterialBindings{};

        struct CaptureMaterialState {
            WorldGeometryData::MaterialSlot mMaterial{};
            bool mActive{};
        };
        // Only self-captures need private parameter caches. World material slots
        // and instance indices remain identical for every view.
        ankerl::unordered_dense::map<core::u32, CaptureMaterialState> mCaptureMaterials{};

        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        SheenModule mSheenModule{};
        FGTextureHandle mSheenAlbedo{};
        // Deduplicate bounds uploads for this view's command ordering.
        eastl::vector<core::u8> mQueuedBounds{};

        eastl::vector<DrawInstance> mDrawInstances{};

        SparseBufferUpload<MeshMaterialInfo> mMaterialUpload{};
        SparseBufferUpload<material::SubsurfaceKernel> mSubsurfaceUpload{};

        FGBufferHandle mSubsurfaceScratch{};
        eastl::vector<material::SubsurfaceKernel> mSubsurfaceKernels{};
        SparseBufferUpload<DrawInstance> mDrawInstanceUpload{};

        FGBufferHandle mInstanceScratch{};
        FGBufferHandle mMaterialScratch{};
        FGBufferHandle mDrawInstanceScratch{};

        bool mHasStylizedContours{};
        eastl::vector<MeshMaterialInfo> mMaterialsList{};
        MaterialGraphPayload mGraphPayload{};
        eastl::vector<material::MaterialGraphBinding> mGraphBindings{};

        // Indirect draw
        core::u32 mOpaqueDrawCount{};
        bool mUseIndirectCount{};
        bool mOcclusionCullingEnabled{};
        bool mOcclusionHistoryReady{};
        // Rebuild prepared records after metadata/mapping edits or storage replacement.
        // Animated cache contents can change while these record addresses stay valid.
        bool mDrawRecordsDirty{ true };
        eastl::vector<TransparentDraw> mTransparentDraws{};

        bool mMeshesVisible{ true };
        bool mMeshletViewEnabled{};
        bool mFrustumCullingEnabled{ true };
        const scene::Camera *mCullingDebugCamera{};

        eastl::vector<DrawBounds> mDrawBounds{};
        eastl::vector<core::u32> mDirtyDrawBounds{};
        eastl::vector<DrawIndexedIndirectCommand> mIndirectCmds{};

        core::u32 mFirstChangedDraw{};

        // Membership/alpha edits rebuild commands; movement dirties only its mesh batch.
        core::u64 mMeshDrawRevision{};
        core::u64 mShadowCasterRevision{};
        bool mCommandsDirty{ true };
        bool mHadCullingDebugCamera{};

    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_GEOMETRY_CULL_MODULE_HH
