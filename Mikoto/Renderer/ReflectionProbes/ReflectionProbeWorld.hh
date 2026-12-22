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

#ifndef MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_PROBE_WORLD_HH
#define MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_PROBE_WORLD_HH

// A world's reflection probe cubes, shared by every view of the world. Capture views hand over faces
// ( SubmitFace: one per frame, or all six at once ); the world graph copies them into a source cube
// of the probe's size, and once the source holds all six faces box-filters its mips and
// GGX-prefilters them into the probe's own cube ( split-sum, Karis, "Real Shading in Unreal Engine 4",
// SIGGRAPH 2013 ). Each probe owns a TextureCube with one roughness per mip, which shading samples
// through its bindless index. Source cubes are shared per face size, except for probes refiltered
// after every face, which keep their own so their other five faces stay.

#include <mutex>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {
    class FrameGraph;
    class FGNodeBuilder;
    class RasterContext;
    class WorldRenderGraph;

    // The cube faces in sampling order: +X, -X, +Y, -Y, +Z, -Z.
    inline constexpr core::u32 kReflectionProbeFaceCount{ 6 };

    // The largest face size ( scene::ReflectionProbeResolution::e512 ) and its mip count.
    inline constexpr core::u32 kReflectionProbeMaxFaceSize{ 512 };
    inline constexpr core::u32 kReflectionProbeMaxMips{ 10 };

    /** One captured face, handed over by a capture view ( its HDR radiance image ). */
    struct ReflectionProbeFace {
        core::u64 mProbe{};// the probe's actor ID
        core::u32 mFace{}; // kReflectionProbeFaceCount order
        core::u32 mSize{}; // face size in pixels

        core::float4x4 mViewProjection{};

        rhi::TextureHandle mImage{};// the face target of mSlot ( AcquireFaceTarget ), sampled-ready
        core::u32 mSlot{};          // which face target of its size it was copied into

        bool mRefilterEachFace{};   // filter after this face, from the probe's own source cube
    };

    /** Where a capture view copies a face ( ViewInputs::mRadianceTarget ). */
    struct ReflectionProbeFaceTarget {
        rhi::TextureHandle mTexture{};
        bool mInitialized{};// a submitted face left it sampled-ready
    };

    // The faces handed over for one frame: those of one probe, from different capture views.
    using ReflectionProbeFaces = eastl::fixed_vector<ReflectionProbeFace, kReflectionProbeFaceCount, false>;

    class ReflectionProbeWorld final : public core::INonCopyable {
    public:
        /** Adds a face for the next world graph; the faces of one frame belong to one probe. */
        auto SubmitFace( const ReflectionProbeFace &face ) -> void;

        /** Releases the cubes of probes not in @p probes ( removed actors ). */
        auto Retain( eastl::span<const core::u64> probes ) -> void;

        /** Adds the processing to the world graph, once. */
        auto RegisterWork( WorldRenderGraph &graph ) -> void;

        /** False while submitted faces wait for the world graph: capture views reuse their images. */
        MKT_NODISCARD auto CanSubmitFace() const -> bool;

        /** The texture face @p slot of a @p size capture is copied into: one per face of a frame. */
        MKT_NODISCARD auto AcquireFaceTarget( core::u32 size, core::u32 slot ) -> ReflectionProbeFaceTarget;

        /** The probe's prefiltered cube once its first capture finished; empty before. */
        MKT_NODISCARD auto FindCube( core::u64 probe ) const -> rhi::TextureHandle;

    private:
        // [Internal types]

        // A finished cube; mPublished once the world graph left it sampled-ready.
        struct ProbeCube {
            rhi::TextureHandle mCube{};
            core::u32 mSize{};
            bool mPublished{};
        };

        // A source cube: the faces of the probe being captured, with box-filtered mips.
        struct SourceCube {
            rhi::TextureHandle mCube{};
            core::u32 mSize{};
            core::u64 mProbe{};
            core::u32 mFaces{};// bit per face received
            bool mInitialized{};// imported once: its history continues in sampled layout
        };

        // What the world graph does this frame, decided in its preparation.
        struct FrameWork {
            // The face that arrived.
            ReflectionProbeFaces mFaces{};
            SourceCube mSource{};

            core::u32 mSize{};
            core::u32 mMips{};

            bool mFilter{};// the sixth face arrived: build the mips and prefilter

            core::u64 mProbe{};
            rhi::TextureHandle mTarget{};

            eastl::array<FGTextureHandle, kReflectionProbeFaceCount> mImageHandles{};
            FGTextureHandle mSourceHandle{};
            FGTextureHandle mTargetHandle{};
        };

    private:
        // [Internal usage]
        auto Prepare() -> void;
        auto Register( FrameGraph &graph ) -> void;
        auto GetSource( core::u32 size ) -> SourceCube &;
        auto ImportSource( FGNodeBuilder &builder ) -> FGTextureHandle;
        auto GetProbeSource( core::u64 probe, core::u32 size ) -> SourceCube &;

        auto RecordFace( RasterContext &ctx ) -> void;
        auto RecordPrefilter( RasterContext &ctx ) -> void;
        auto RecordMip( RasterContext &ctx, core::u32 mip ) -> void;

    private:
        // Faces waiting for the next world graph.
        mutable std::mutex mMutex{};
        ReflectionProbeFaces mPending{};

        // Cube maps.
        ankerl::unordered_dense::map<core::u64, ProbeCube> mCubes{};
        ankerl::unordered_dense::map<core::u32, SourceCube> mSources{};     // shared, by face size
        ankerl::unordered_dense::map<core::u64, SourceCube> mProbeSources{};// own, by probe ( refiltered each face )

        ankerl::unordered_dense::map<core::u64, ReflectionProbeFaceTarget> mFaceTargets{};// by size and slot

        FrameWork mFrame{};

        FGTextureHandle mScratch{};// one mip level, half the largest size: a source mip before its copy
        FGPipelineHandle mFacePipeline{};
        FGPipelineHandle mMipPipeline{};
        FGPipelineHandle mPrefilterPipeline{};
        FGSamplerHandle mSampler{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_PROBE_WORLD_HH
