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

#ifndef MIKOTO_GRAPHICS_CAPTURE_MODULE_HH
#define MIKOTO_GRAPHICS_CAPTURE_MODULE_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Core/SceneRenderer.hh>

#include <Rhi/Types.hh>

namespace mikoto::graphics {

    // =================================================
    // Pictures for files
    // =================================================

    /**
     * Saves the presented image to a PNG file, once per request.
     *
     * The copy pass sits after presentation and before the info overlay, so the file shows the
     * scene without the statistics panel. It records nothing until a request is armed: arming
     * happens on the render thread before the graph executes, and registers a one-shot readback
     * that runs when that frame's submission has finished on the GPU.
     */
    class CaptureModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Capture" };

        explicit CaptureModule( rhi::RenderResolution resolution );

        auto RegisterCapture( FrameGraph &graph ) -> void;

        /** Arms the copy of the next executed frame. False while a capture is in flight. */
        MKT_NODISCARD auto Arm( FrameGraph &graph, const CaptureRequest &request ) -> bool;

    private:
        // [Internal constants]

        // The presented image is BGRA8.
        static constexpr core::u32 kBytesPerPixel{ 4 };

    private:
        // [Internal usage]
        auto WriteFile( const FGResources &resources ) -> void;

    private:
        CaptureRequest mRequest{};

        FGTextureHandle mSource{};
        FGBufferHandle mReadback{};

        rhi::RenderResolution mResolution{};

        bool mArmed{};
        bool mInFlight{};
    };

    // =================================================
    // Reference pictures
    // =================================================

    /** Every pixel's first surface, for reference renders and as OIDN's guides: RGBA32F at the trace size, running means like the
     *  accumulation ( RenderPathAovs in PathTracing_Pixel.slang ). Empty handles when not traced. */
    struct PathAovs {
        FGTextureHandle mAlbedoDepth{}; /**< diffuse albedo; alpha the hit distance times coverage */
        FGTextureHandle mNormal{};     /**< world shading normal; alpha the coverage */
        FGTextureHandle mSpecular{};   /**< specular albedo */
    };

    /** The pixel formats a reference capture reads back: the accumulation's, and raster's HDR colour's. */
    enum class ReferenceCaptureFormat : core::u8 {
        eRgba32Float,
        eRgba16Float,
    };

    /**
     * Reads a view's scene-linear radiance back to the CPU, once per request.
     *
     * A path-traced view reads its accumulation, the running mean of every path sample per pixel
     * before denoising, exposure and tone mapping: the image a reference render compares, with the
     * first-hit AOVs when the path tracer writes them. A raster view reads its HDR scene colour at
     * the same point, before post effects and tone mapping, so raster can be compared with a
     * path-traced golden. The copy follows CaptureModule: nothing is recorded until a request is armed
     * on the render thread before the graph executes, and a one-shot readback runs once that
     * frame's submission has finished on the GPU, inside a later Render().
     */
    class ReferenceCaptureModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Capture" };

        /** Adds the copy of @p source, @p dimensions texels of @p format, to the graph, and of the
         *  AOVs ( RGBA32F, the same size ) that @p aovs names. */
        auto RegisterCapture( FrameGraph &graph, FGTextureHandle source, core::uint2 dimensions, ReferenceCaptureFormat format,
            const PathAovs &aovs = {} ) -> void;

        /** Arms the copy of the next executed frame. False while a capture is in flight or without a registered copy. */
        MKT_NODISCARD auto Arm( FrameGraph &graph ) -> bool;

        /** The finished capture, once; empty until it is read back. */
        MKT_NODISCARD auto Take() -> eastl::optional<ReferenceImage>;

    private:
        // [Internal types]

        // One image read back: the radiance, or an AOV.
        struct Copy {
            FGTextureHandle mSource{};
            FGBufferHandle mReadback{};
        };

        // The copies' order in mCopies.
        enum CopyIndex : core::u32 {
            eRadianceCopy,
            eAlbedoDepthCopy,
            eNormalCopy,
            eSpecularCopy,

            eCopyCount,
        };

        // RGBA, alpha unused.
        static constexpr core::u32 kChannels{ 4 };

    private:
        // [Internal usage]
        auto Read( const FGResources &resources ) -> void;
        auto ReadAovs( const FGResources &resources, ReferenceImage &image ) const -> void;

        MKT_NODISCARD auto GetBytesPerPixel() const -> core::u32;

    private:
        core::uint2 mDimensions{};
        ReferenceCaptureFormat mFormat{};

        // The radiance always; the AOVs only when the path tracer writes them.
        eastl::fixed_vector<Copy, eCopyCount, false> mCopies{};

        eastl::optional<ReferenceImage> mResult{};

        bool mArmed{};
        bool mInFlight{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CAPTURE_MODULE_HH
