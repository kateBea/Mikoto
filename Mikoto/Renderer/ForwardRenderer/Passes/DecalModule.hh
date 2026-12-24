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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_DECAL_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_DECAL_MODULE_HH

#include <string>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetMaterial.hh>
#include <Assets/AssetTexture.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/Core/MeshMaterialInfo.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

    // Mirrors base/Decal_Helpers.slang.
    inline constexpr core::u32 kDecalMaxPerCluster{ 32 };
    inline constexpr core::u32 kDecalInvalidTexture{ 0xFFFFFFFFu };
    inline constexpr core::u32 kDecalAffectsTransparentBit{ 1u << 8 };
    inline constexpr core::u32 kDecalDecodeBaseColorBit{ 1u << 9 };
    inline constexpr core::u32 kDecalDecodeEmissionBit{ 1u << 10 };
    inline constexpr core::u32 kDecalEncodeNormalBit{ 1u << 11 };
    inline constexpr core::u32 kDecalEncodeOrmBit{ 1u << 12 };
    inline constexpr core::u32 kDecalFrameBit{ 1u << 13 };
    inline constexpr core::u32 kDecalMaterialBit{ 1u << 14 };

    /** The DBuffer ( base/DecalBuffer_Helpers.slang ): four planes of one entry per pixel, in bytes. */
    inline constexpr core::u32 kDecalBufferPlaneCount{ 4 };
    inline constexpr eastl::array<core::u32, kDecalBufferPlaneCount> kDecalBufferPlaneBytes{ 4, 8, 8, 8 };
    inline constexpr core::u32 kDecalBufferGroupSize{ 8 };

    /**
     * The most decals a view draws: the nearest are kept. Matches kDecalMaxCount in
     * base/DecalCulling_Helpers.slang, which sizes the binning's per-cluster masks.
     */
    inline constexpr core::u32 kMaxDecals{ 4096 };
    inline constexpr core::u32 kDecalMaskBits{ 32 };
    inline constexpr core::u32 kDecalMaskWords{ ( kMaxDecals + kDecalMaskBits - 1 ) / kDecalMaskBits };
    /** Leaves of the rays' decal BVH hold at most this many boxes. */
    inline constexpr core::u32 kDecalBvhLeafSize{ 4 };
    /** The binning passes' group size ( base/DecalCulling_Helpers.slang ). */
    inline constexpr core::u32 kDecalCullingGroupSize{ 64 };

    /** The binning's statistics, one word each ( kDecalStat* in base/DecalCulling_Helpers.slang ). */
    enum class DecalClusterStatistic : core::u32 {
        eMostInCluster, /**< the most decals that touched one cluster */
        eFullClusters, /**< clusters that touched more than kDecalMaxPerCluster: the rest are not drawn there */
        eCount,
    };

    /** The decals of the last frame read back, for the Stats panel. */
    struct DecalDiagnostics {
        core::u32 mDecals{};       /**< decals drawn */
        core::u32 mMostInCluster{}; /**< the most that touched one cluster */
        core::u32 mFullClusters{}; /**< clusters that dropped decals past kDecalMaxPerCluster */
        core::u32 mClusterCapacity{ kDecalMaxPerCluster };
        bool mValid{};             /**< a raster frame's binning has been read back */
    };

    /** A decal as shaders read it. */
    struct alignas( 16 ) DecalRecord {
        // Placement.
        core::float4 mWorldToDecal[3]{};
        core::float4 mCenter{};
        core::float4 mHalfAxes[3]{};

        // Look.
        core::float4 mTint{ 1.0f };
        core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        core::float4 mFrameRect{ 1.0f, 1.0f, 0.0f, 0.0f };
        core::float4 mFactors{};

        core::float4 mFade{};
        core::float4 mDistanceFade{};

        // Bindless descriptors.
        glm::uvec4 mTextures{ kDecalInvalidTexture };
        core::u32 mSampler{};

        core::u32 mFlags{};
        core::u32 mLayers{};
        core::u32 mMaterial{}; /**< kDecalMaterialBit: its row of DecalFrame::mMaterials */
    };

    /** The float4 leads: glm's float4 aligns to 4 bytes, std430 to 16, so it sits where both agree. */
    struct alignas( 16 ) DecalFrame {
        core::float4 mGridSize{};

        // Buffer addresses.
        core::u64 mRecords{};
        core::u64 mClusters{};
        core::u64 mBvh{};
        core::u64 mMaterials{};     /**< MeshMaterialInfo per decal material, then their graph programs */
        core::u64 mDecalBuffer{};   /**< the DBuffer's planes, one after another */

        core::u32 mCount{};
        core::u32 mClusterCount{};
        core::u32 mBvhNodes{};

        // The DBuffer.
        core::u32 mMaterialDecals{}; /**< decals drawn through the DBuffer, boxes and meshes; 0 skips it */
        core::u32 mBufferWidth{};
        core::u32 mBufferHeight{};
        core::u32 mMeshDecals{};    /**< DBuffer mesh decals ( DecalMeshId_Frag ); 0 skips their IDs */

        core::u32 mPadding{};
    };

    /** A node of the tree over decals, for ray tracing. */
    struct DecalBvhNode {
        core::float4 mMin{};
        core::float4 mMax{};
    };

    /** The decals' resources in the graph. */
    struct DecalModuleInfo {
        FGBufferHandle mFrame{};   /**< DecalFrame; CameraData::mDecals points at it */
        FGBufferHandle mRecords{};

        // Binning into clusters.
        FGBufferHandle mClusters{}; /**< per-cluster lists, written by the binning */
        FGBufferHandle mMasks{};   /**< the binning's per-cluster decal bitmasks, kDecalMaskWords each */

        FGBufferHandle mClusterStats{};        /**< DecalClusterStatistic words, written by the binning */
        FGBufferHandle mClusterStatsReadback{}; /**< their copy for the CPU */

        FGBufferHandle mBvh{};     /**< nodes, then record indices */
        FGBufferHandle mMaterials{}; /**< the decal materials ( DecalFrame::mMaterials ) */

        // The DBuffer.
        FGBufferHandle mDecalBuffer{}; /**< the DBuffer, written by DecalBuffer_Comp */
        FGTextureHandle mMeshDecalIds{}; /**< the DBuffer mesh decal over each pixel: ( slot + 1, triangle ), 0 for none */

        FGSamplerHandle mSampler{};

        // DBuffer passes.
        FGPipelineHandle mDecalBufferPipeline{};
        FGPipelineHandle mMeshDecalPipeline{};
        FGPipelineHandle mClearPipeline{};

        FGPipelineHandle mCullingPipeline{};
        FGPipelineHandle mCompactPipeline{};
    };

    /** Declares that a task reads the decals: it then runs after their upload and binning. */
    auto ReadDecals( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /**
     * Projected decals for one view ( scene::DecalComponent, scene::DecalPool ). Each frame the
     * visible decals become records sorted by sort order; raster binning puts them into the light
     * clusters, and a BVH over their boxes serves ray hits. Shading applies them through
     * base/Decal_Helpers.slang.
     */
    class DecalModule {
    public:
        auto SetScene( const scene::World *scene ) -> void;

        /** The view's camera: the nearest kMaxDecals to it are drawn. */
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** The decal buffers and their upload. Before the camera, which hands the frame to every
         * surface pass. */
        auto RegisterResources( FrameGraph &graph ) -> void;

        /** Bins the decals into the clusters; after the clusters' bounds ( PrepassModule::RegisterAabb ). */
        auto RegisterCulling( FrameGraph &graph ) -> void;

        /** The DBuffer pass: the DBuffer mesh decals' IDs drawn over the depth prepass, then material
         * decals and those meshes evaluated on the prepass's surfaces, before opaque shading reads
         * them. After every pass that writes the prepass depth ( terrain's too ). */
        auto RegisterDecalBuffer( FrameGraph &graph, rhi::RenderResolution resolution ) -> void;

        MKT_NODISCARD auto GetDecalCount() const -> core::u32;
        MKT_NODISCARD auto GetDiagnostics() const -> const DecalDiagnostics &;

    private:
        // [Internal types]
        struct Gathered {
            DecalRecord mRecord{};
            core::i32 mOrder{};
            core::f32 mDistance{};
            core::u32 mSequence{};
        };

    private:
        // [Internal usage]
        auto BuildBvh() -> void;
        auto RegisterMeshDecalIds( FrameGraph &graph ) -> void;
        /** Whether the world has decals at all; what draws is only known once they are gathered. */
        MKT_NODISCARD auto HasDecals() const -> bool;

        auto Gather( TransferContext &ctx, FGSamplerHandle sampler ) -> void;

        /** The row of a decal material, added on first use this frame; kDecalInvalidTexture when the
         * path names no surface material. */
        auto GetMaterialRow( const filesystem::Path &path ) -> core::u32;

        /** A decal texture, loaded in the background on first use and shared by every decal using
         * the file; empty until it has loaded, or when it cannot. */
        auto GetTexture( const filesystem::Path &path ) -> rhi::TextureHandle;

        /** Packs this frame's decal materials and their graph programs into the material buffer. */
        auto UploadMaterials( TransferContext &ctx, FGBufferHandle buffer ) -> core::u64;

    private:
        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        // This frame's decals, and the tree ray tracing finds them with.
        eastl::vector<Gathered> mGathered{};
        eastl::vector<DecalRecord> mRecords{};
        eastl::vector<DecalBvhNode> mNodes{};
        eastl::vector<core::u32> mIndices{};
        eastl::vector<core::u8> mBvhBytes{};

        // Decal textures by path. The view owns them, so they are released before the device.
        ankerl::unordered_dense::map<std::string, asset::AssetHandle<asset::Texture>> mTextures{};

        // Decal materials: loaded once per path, packed each frame for the ones in use.
        eastl::vector<filesystem::Path> mMaterialPaths{};
        eastl::vector<asset::AssetHandle<asset::Material>> mMaterialAssets{};
        eastl::vector<material::SurfaceMaterialHandle> mMaterialSources{};

        eastl::vector<MeshMaterialInfo> mMaterialRows{};
        eastl::vector<core::u32> mMaterialRowSources{};// the row's index into mMaterialSources
        MaterialGraphPayload mGraphPayload{};

        core::u32 mMaterialDecals{};
        core::u32 mMeshDecals{};

        DecalDiagnostics mDiagnostics{};

        core::u32 mBufferWidth{};
        core::u32 mBufferHeight{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_DECAL_MODULE_HH
