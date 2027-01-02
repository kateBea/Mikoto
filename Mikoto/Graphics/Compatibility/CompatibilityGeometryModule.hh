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

#ifndef MIKOTO_GRAPHICS_COMPATIBILITY_GEOMETRY_MODULE_HH
#define MIKOTO_GRAPHICS_COMPATIBILITY_GEOMETRY_MODULE_HH

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/GroomCards.hh>

#include <Core/Types.hh>

#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGTypes.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Compatibility/CompatibilityFrameModule.hh>
#include <Graphics/Core/MeshRenderData.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>
#include <Graphics/Modules/Overlays/SelectionModule.hh>

#include <Material/SurfaceMaterial.hh>

#include <Rhi/Texture.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::animation {
    class AnimationWorld;
}// namespace mikoto::animation

namespace mikoto::asset {
    class MeshNode;
}// namespace mikoto::asset

namespace mikoto::material {
    class SurfaceMaterial;
}// namespace mikoto::material

namespace mikoto::rhi {
    class IGpuDevice;
}// namespace mikoto::rhi

namespace mikoto::graphics {

    class CompatibilityEnvironmentModule;
    struct CompatibilityFrameConstants;
    class CompatibilityFrameModule;
    class CompatibilityGeometryModule;
    class CompatibilityMeshArena;
    struct CompatibilityTargets;
    class FGTask;
    class FrameGraph;
    class OutlineSet;
    class RasterContext;
    struct SceneRenderSettings;
    class TransferContext;

    // =================================================
    // Meshes
    // =================================================

    /** Where one mesh lives in the arena: its packed MeshRenderData attributes and indices. */
    struct CompatibilityMeshRange {
        core::usize mAttributeOffset{}; /**< Bytes; each stream starts at this plus MeshRenderData::GetOffsets(). */
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mFirstLodIndex{}; /**< Those of the levels of detail ( MeshRenderData::GetLods() ). */
        core::u32 mLodIndexCount{};
    };

    /** The meshes the compatibility renderer draws, in two graph-owned buffers bound as
     * conventional vertex streams and an index buffer. Meshes are uploaded from their
     * CPU MeshRenderData when first drawn or changed, and dropped after going unused.
     */
    class CompatibilityMeshArena {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Geometry" };

        static constexpr eastl::string_view kUploadPass{ "Compatibility.MeshUpload" };

        /** The streams the compatibility vertex shader reads, in MeshStream order; a skin adds its joints and weights. */
        static constexpr core::u32 kStreamCount{ static_cast<core::u32>( MeshStream::Joints0 ) };
        static constexpr core::u32 kSkinnedStreamCount{ static_cast<core::u32>( MeshStream::Count ) };

        /** Element sizes of those streams as MeshRenderData packs them ( float3 streams are 12 bytes ). */
        static constexpr eastl::array<core::u32, kSkinnedStreamCount> kStreamStrides{ 12, 12, 16, 8, 8, 16, 16, 16, 16 };

        /** Creates the arena buffers and the upload pass. A new graph starts empty. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Marks the mesh drawn this frame; Find returns its range once Prepare has run. */
        auto Acquire( const MeshRenderDataHandle &mesh ) -> void;

        /** Evicts unused meshes, places new ones, sizes the buffers and schedules the uploads. */
        auto Prepare( FrameGraph &graph ) -> void;

        /** Binds the arena's index buffer ( once per pipeline ). */
        auto BindIndices( RasterContext &context ) const -> void;

        /** Binds the mesh's streams to the vertex slots of its MeshStream.
         * @param skinned also binds the joints and weights, which only skinned meshes have.
         */
        auto BindStreams( RasterContext &context, const MeshRenderData &mesh, const CompatibilityMeshRange &range, bool skinned ) const -> void;

        MKT_NODISCARD auto Find( const MeshRenderData *mesh ) const -> const CompatibilityMeshRange *;

        MKT_NODISCARD auto GetIndices() const -> FGBufferHandle { return mIndices; }
        MKT_NODISCARD auto GetAttributes() const -> FGBufferHandle { return mAttributes; }

    private:
        // [Internal types]
        struct Entry {
            MeshRenderDataHandle mSource{};
            CompatibilityMeshRange mRange{};
            core::u64 mLastFrame{};
            core::u64 mUploadedRevision{};
            bool mPlaced{};
            bool mUploaded{};
        };

    private:
        // [Internal usage]
        auto Repack() -> void;
        auto Place( Entry &entry ) -> void;
        auto Upload( TransferContext &context ) -> void;

    private:
        ankerl::unordered_dense::map<const MeshRenderData *, Entry> mEntries{};
        eastl::vector<const MeshRenderData *> mPending{};// Uploads this frame.

        core::usize mAttributeEnd{};
        core::usize mIndexEnd{};
        core::usize mLiveAttributeBytes{};
        core::usize mLiveIndices{};
        core::u64 mFrame{};

        FGBufferHandle mAttributes{};
        FGBufferHandle mIndices{};
    };

    // =================================================
    // Shadows
    // =================================================

    /** One directional shadow in cascades fitted to the camera, from the first shadow-casting sun.
     * The cascades are tiles of one map ( CompatibilityPBR_Frag.slang ).
     */
    class CompatibilityShadowModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Shadows" };

        static constexpr eastl::string_view kPass{ "Compatibility.Shadows" };

        /** Creates the shadow targets and registers the shadow pass. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets, const CompatibilityGeometryModule &geometry,
            const CompatibilityEnvironmentModule &environment ) -> void;

        /** Picks this frame's shadow light and fits the map; returns whether there is one. */
        auto Prepare( const scene::World &scene, const scene::Camera &camera, core::usize casters,
            const SceneRenderSettings &settings, core::u32 resolution ) -> bool;
        auto Clear() -> void;

        MKT_NODISCARD auto GetLightIndex() const -> core::u32 { return mLightIndex; }
        MKT_NODISCARD auto GetDiagnostics() const -> const ShadowDiagnostics & { return mDiagnostics; }
        MKT_NODISCARD auto GetMatrices() const -> const CompatibilityShadowMatrices & { return mMatrices; }

        /** Texels per side of one cascade. */
        MKT_NODISCARD static auto GetResolution( ShadowMapQuality quality ) -> core::u32;

    private:
        CompatibilityShadowMatrices mMatrices{};
        core::u32 mLightIndex{};// 1-based index in the frame's lights; 0 without a shadow.
        ShadowDiagnostics mDiagnostics{};
    };

    // =================================================
    // Geometry
    // =================================================

    /** As many joints as a skeleton can have, which still fit into a constant buffer. Matches CompatibilityPBR_Vert.slang. */
    inline constexpr core::usize kCompatibilityMaxJoints{ 1024 };

    /** The joints' constant buffer: the three rows of each joint's matrix. */
    struct alignas( 16 ) CompatibilityJointPalette {
        static constexpr core::usize kRows{ 3 };

        eastl::array<core::float4, kCompatibilityMaxJoints * kRows> mRows{};
    };

    /** Visible meshes with conventional vertex input and fixed material slots. The scene,
     * selection and shadow passes draw the same lists with their own pipelines.
     */
    class CompatibilityGeometryModule {
    public:
        /** Creates the mesh pipelines in the graph; draws read their meshes from @p meshes. */
        auto Register( FrameGraph &graph, const CompatibilityMeshArena &meshes ) -> void;

        /** The stages that skinned meshes have on their own, for games that bring their shaders along ( GameShaders.hh ). */
        MKT_NODISCARD static auto GetSkinnedStages() -> eastl::vector<ShaderStageRequest>;

        /** Gathers this frame's opaque and blended draws and marks their meshes in the arena.
         * @param tintedID is outlined with @p highlights.
         */
        /** Which levels of detail the next Prepare chooses.
         * @param maximumError Of a simpler mesh, in pixels; zero draws full meshes.
         * @param forced The level that all of them take instead. */
        auto SetLevelsOfDetail( core::f32 maximumError, core::uint2 size, eastl::optional<core::u32> forced ) -> void;

        auto Prepare( const scene::World &scene, const scene::Camera &camera, core::u32 tintedID, const OutlineSet &highlights,
            const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void;

        /** Declares the arena buffers a pass that draws meshes reads. */
        auto DeclareMeshReads( FGTask &task ) const -> void;
        auto Clear() -> void;

        /** Hair as its cards in the pose it was made in: this renderer has no strands and no simulation. */
        auto PrepareHair( const scene::World &scene, core::u32 tintedID, const OutlineSet &highlights, const OutlineSet &outlines,
            CompatibilityMeshArena &meshes ) -> void;

        /** Opaque, then blended draws over their depth-writing pre-pass, sorted back to front. */
        auto DrawScene( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameConstants &frame, bool shadowed ) const -> void;
        auto DrawSelection( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameConstants &frame ) const -> void;
        /** Draws what one shadow cascade sees: @p frame holds the light's view. */
        auto DrawShadows( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameConstants &frame ) const -> void;

        MKT_NODISCARD auto HasOutlines() const -> bool { return mHasOutlines; }
        MKT_NODISCARD auto GetDrawCount() const -> core::usize { return mOpaque.size() + mTransparent.size(); }

    private:
        // [Internal types]
        static constexpr core::u32 kNoPalette{ ~0u };

        struct Draw {
            MeshRenderDataHandle mMesh{};
            const material::SurfaceMaterial *mSurface{};

            core::float4x4 mWorld{ 1.0f };
            core::float4x4 mNormalMatrix{ 1.0f };

            core::u32 mID{};
            core::f32 mDepth{};// View-space depth of the mesh's sort center.
            core::u32 mOutline{};// PackCompatibilityOutline
            core::u32 mPalette{ kNoPalette };// Index in mPalettes for a posed skin.
            core::u32 mLevel{};// Of detail; 0 is the full mesh.
            core::u32 mFadeBits{};// GetGeometryFadeBits

            MKT_NODISCARD auto IsSkinned() const -> bool { return mPalette != kNoPalette; }
        };

        /** One pass's pipeline for rigid meshes and the same one for posed skins. */
        struct Pipelines {
            FGPipelineHandle mRigid{};
            FGPipelineHandle mSkinned{};
        };

        /** What every draw of a pass shares. */
        struct PassInputs {
            const Pipelines *mPipelines{};
            const CompatibilityTargets *mTargets{};
            const CompatibilityEnvironmentModule *mEnvironment{};
            const CompatibilityFrameConstants *mFrame{};
            FGTextureHandle mShadowMap{};

            bool mIsBlendPass{};
            bool mIsShadowView{};// Skips meshes outside the orthographic view of mFrame.
        };

        /** A copy of a mesh in the shape its morph targets make: these backends pose nothing in a compute shader. */
        struct MorphedMesh {
            MeshRenderDataHandle mSource{};
            core::Ref<MeshRenderData> mMesh{};
            core::u64 mRevision{};// of the weights it shows
            core::u64 mLastFrame{};
        };

    private:
        // [Internal usage]

        MKT_NODISCARD static auto CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> Pipelines;

        // Takes this frame's pose of the mesh's skin; kNoPalette leaves it in its bind pose.
        MKT_NODISCARD auto AddPalette( const animation::AnimationWorld &animations, core::u64 animator, const asset::MeshNode &node ) -> core::u32;

        // The mesh as its actor's morph targets have it, or the mesh itself while they rest.
        MKT_NODISCARD auto GetMorphedMesh( const entt::registry &registry, entt::entity entity, const MeshRenderDataHandle &mesh ) -> MeshRenderDataHandle;

        // Binds a pipeline with the slots every draw of the pass shares.
        auto BeginPipeline( RasterContext &context, FGPipelineHandle pipeline, const PassInputs &pass ) const -> void;
        auto DrawList( RasterContext &context, eastl::span<const Draw> draws, const PassInputs &pass ) const -> void;
        auto DrawEverything( RasterContext &context, const PassInputs &pass ) const -> void;

    private:
        const CompatibilityMeshArena *mMeshes{};
        Pipelines mOpaquePipelines{};
        Pipelines mBlendPipelines{};
        Pipelines mSelectionPipelines{};
        Pipelines mShadowPipelines{};

        // A groom's cards as a mesh, for as long as it has the same ones.
        struct HairMesh {
            asset::GroomCardsHandle mCards{};
            core::u64 mRevision{};
            MeshRenderDataHandle mMesh{};
            material::SurfaceMaterialHandle mSurface{};
        };
        ankerl::unordered_dense::map<core::u64, HairMesh> mHair{};
        ankerl::unordered_dense::map<entt::entity, MorphedMesh> mMorphed{}; /**< only meshes whose morph targets show */
        core::u64 mFrame{};

        eastl::vector<Draw> mOpaque{};
        eastl::vector<Draw> mTransparent{};// Sorted back to front.
        eastl::vector<CompatibilityJointPalette> mPalettes{};
        bool mHasOutlines{};
        core::f32 mLodError{};
        core::uint2 mLodSize{};
        eastl::optional<core::u32> mForcedLevel{};
    };

    // =================================================
    // Selection
    // =================================================

    /** Visible entity IDs ( picking, rectangle selection ), the scene's outlines and the view's own. */
    class CompatibilitySelectionModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Selection" };

        static constexpr eastl::string_view kSelectionPass{ "Compatibility.Selection" };
        static constexpr eastl::string_view kOutlinePass{ "Compatibility.Outline" };


        /** Creates the ID targets and registers the ID and outline passes; the outline reads @p display. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets, FGTextureHandle display,
            const CompatibilityGeometryModule &geometry, const CompatibilityEnvironmentModule &environment,
            const CompatibilityFrameModule &frame ) -> void;

        auto SetDevice( rhi::IGpuDevice *device ) -> void { mDevice = device; }

        /** What the outline pass draws around; filled before every frame. */
        MKT_NODISCARD auto GetHighlights() -> OutlineSet & { return mHighlights; }
        MKT_NODISCARD auto GetSceneOutlines() -> OutlineSet & { return mSceneOutlines; }

        /** The executed graph's ID image, read back on the CPU after submission. */
        auto SetImage( rhi::TextureHandle image ) -> void;

        auto Cancel() -> void;

        MKT_NODISCARD auto NeedsIds() const -> bool { return mPending.has_value(); }
        MKT_NODISCARD auto Request( const ReadPixelViewportInfo &viewport, rhi::Extent2D size ) -> bool;

        /** Returns the completed pick result and clears the pending request. */
        MKT_NODISCARD auto GetPickResult() -> eastl::optional<core::u32>;
        MKT_NODISCARD auto ReadRectangle( const ReadPixelViewportInfo &first, const ReadPixelViewportInfo &last ) const -> eastl::vector<core::u32>;

    private:
        // [Internal usage]
        auto ReadRegion( core::uint2 offset, rhi::Extent2D size, eastl::span<core::uint2> pixels ) const -> bool;

    private:
        rhi::IGpuDevice *mDevice{};
        rhi::TextureHandle mImage{};
        FGPipelineHandle mOutlinePipeline{};
        OutlineSet mHighlights{};
        OutlineSet mSceneOutlines{};
        eastl::optional<ReadPixelViewportInfo> mPending{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_COMPATIBILITY_GEOMETRY_MODULE_HH
