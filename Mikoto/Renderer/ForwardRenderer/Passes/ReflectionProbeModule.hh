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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_REFLECTION_PROBE_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_REFLECTION_PROBE_MODULE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    // ReflectionProbeRecord::mFlags. Mirrored by base/ReflectionProbe_Helpers.slang.
    inline constexpr core::u32 kReflectionProbeSphereBit{ 1u << 0 };
    inline constexpr core::u32 kReflectionProbeBoxProjectionBit{ 1u << 1 };

    /**
     * The most probes a view shades with: those beyond are left out, lowest priority first. A
     * cluster keeps a bit for each ( base/ReflectionProbe_Helpers.slang ).
     */
    inline constexpr core::u32 kMaxReflectionProbes{ 64 };

    /** What the probes' debug overlay replaces the image with ( ReflectionProbeDebug_Frag ). */
    enum class ReflectionProbeDebugView : core::u32 {
        eNone,
        eReflections,
        eCoverage,
    };

    /** The float4s lead: glm's float4 aligns to 4 bytes, std430 to 16, so they sit where both agree. */
    struct alignas( 16 ) ReflectionProbeRecord {
        // Box or sphere the probe acts in.
        core::float4 mInfluenceRows[3]{}; /**< world to the influence frame: rotation rows, w the translation */
        core::float4 mInfluenceExtents{}; /**< half extents in metres; w the sphere radius */

        // Box its reflections are corrected to.
        core::float4 mProxyRows[3]{};
        core::float4 mProxyExtents{};

        core::float4 mCapture{};         /**< the capture position; w the intensity */

        core::u32 mCube{};               /**< bindless index of the prefiltered cube */
        core::u32 mMipCount{};
        core::u32 mFlags{};

        core::f32 mBlendDistance{};
    };

    /** A view's probes as shaders read them. */
    struct alignas( 16 ) ReflectionProbeFrame {
        core::uint4 mGrid{}; /**< the view's clusters across, down and in depth, and all of them; 0 without a grid */

        // Buffer addresses.
        core::u64 mRecords{};
        core::u64 mClusters{};

        core::u32 mCount{};
        core::u32 mPadding[3]{};
    };

    /** The probes' buffers in the graph. */
    struct ReflectionProbeModuleInfo {
        FGBufferHandle mFrame{};  /**< ReflectionProbeFrame; CameraData::mReflectionProbes points at it */
        FGBufferHandle mRecords{}; /**< ReflectionProbeRecord per probe, in priority order */
        FGBufferHandle mClusters{}; /**< a mask of kMaxReflectionProbes bits per view cluster */
    };

    /** Declares that a task reads the reflection probes: it then runs after their upload. */
    auto ReadReflectionProbes( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /**
     * A view's reflection probes: each captured probe of the world ( ReflectionProbeWorld ) becomes a
     * record with its influence and proxy frames, sorted by priority, then by volume, smaller first.
     * Shading applies them through base/ReflectionProbe_Helpers.slang.
     */
    class ReflectionProbeModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Reflection probes" };

        explicit ReflectionProbeModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;

        /** The debug overlay: @p view over the image, and a mirror ball at the capture point of the
         * first probe among @p selection. */
        auto SetDebug( ReflectionProbeDebugView view, eastl::span<const core::u64> selection ) -> void;

        /** The records' buffers and their upload. Before the camera, which hands the frame to shading. */
        auto RegisterResources( FrameGraph &graph ) -> void;

        /** Which probes each view cluster touches. After the clusters are built. */
        auto RegisterCulling( FrameGraph &graph ) -> void;

        /** The debug overlay, over the presented image. */
        auto RegisterDebugOverlay( FrameGraph &graph ) -> void;

    private:
        // [Internal types]
        struct MirrorBall {
            core::float3 mCenter{};
            core::u32 mCube{};// bindless index
        };

        struct Gathered {
            ReflectionProbeRecord mRecord{};
            core::i32 mPriority{};
            core::f32 mVolume{};
        };

    private:
        // [Internal usage]
        auto Gather( TransferContext &ctx ) -> void;

    private:
        rhi::RenderResolution mResolution{};
        const scene::World *mScene{};

        // The debug overlay.
        ReflectionProbeDebugView mDebugView{};
        core::u64 mBallProbe{};
        eastl::optional<MirrorBall> mBall{};

        eastl::vector<Gathered> mGathered{};
        eastl::vector<ReflectionProbeRecord> mRecords{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_REFLECTION_PROBE_MODULE_HH
