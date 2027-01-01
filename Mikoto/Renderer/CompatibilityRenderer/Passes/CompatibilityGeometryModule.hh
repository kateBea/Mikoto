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
#ifndef MIKOTO_RENDERER_COMPATIBILITY_RENDERER_GEOMETRY_MODULE_HH
#define MIKOTO_RENDERER_COMPATIBILITY_RENDERER_GEOMETRY_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <Assets/GroomCards.hh>

#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/ShaderLibrary.hh>

namespace mikoto::animation {
    class AnimationWorld;
}

namespace mikoto::asset {
    class MeshNode;
}

namespace mikoto::material {
    class SurfaceMaterial;
}

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FGTask;
    class FrameGraph;
    class RasterContext;
    class CompatibilityEnvironmentModule;
    class CompatibilityMeshArena;
    class OutlineSet;
    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;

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
         * @param hoverID is outlined with @p selection.
         */
        /** Which levels of detail the next Prepare chooses.
         * @param maximumError Of a simpler mesh, in pixels; zero draws full meshes.
         * @param forced The level that all of them take instead. */
        auto SetLevelsOfDetail( core::f32 maximumError, core::uint2 size, eastl::optional<core::u32> forced ) -> void;

        auto Prepare( const scene::World &scene, const scene::Camera &camera, core::u32 hoverID, const OutlineSet &selection,
            const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void;

        /** Declares the arena buffers a pass that draws meshes reads. */
        auto DeclareMeshReads( FGTask &task ) const -> void;
        auto Clear() -> void;

        /** Hair as its cards in the pose it was made in: this renderer has no strands and no simulation. */
        auto PrepareHair( const scene::World &scene, core::u32 hoverID, const OutlineSet &selection, const OutlineSet &outlines,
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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_COMPATIBILITY_RENDERER_GEOMETRY_MODULE_HH
