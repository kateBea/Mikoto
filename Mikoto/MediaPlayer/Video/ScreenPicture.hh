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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_SCREEN_PICTURE_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_SCREEN_PICTURE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <MediaPlayer/Types.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::mediaplayer {

    /** What the images behind a picture hold: decoded video in YCbCr planes, or RGB. */
    struct PictureSource {
        /** The part that shows, in pixels. */
        core::uint2 mSize{};

        /** From that part's UV to the image's: xy scale, zw offset ( a decoder's image can be larger ). */
        core::float4 mUvRect{ 1.0f, 1.0f, 0.0f, 0.0f };
        /** Where chroma samples sit, in the image's UV. */
        core::float2 mChromaOffset{};

        /** H.273 code points; the matrix and the range only matter for YCbCr. */
        core::u32 mTransfer{};
        core::u32 mMatrix{};
        bool mFullRange{};

        bool mIsRgb{};

        auto operator==( const PictureSource &other ) const -> bool = default;
    };

    /** One frame to compose. */
    struct PictureFrame {
        /** RGB, or the luma plane. */
        renderer::rhi::TextureHandle mColor{};

        /** Only decoded video has these: the chroma plane, and the image both planes are views of. */
        renderer::rhi::TextureHandle mChroma{};
        renderer::rhi::TextureHandle mStorage{};

        /** Different for every frame, and never zero. */
        core::u64 mGeneration{};
    };

    /** Push constants of VideoPresent_Comp.slang, which composes a frame into the picture. */
    struct alignas( 16 ) PictureParameters {
        // Which part of the frame shows, and where.
        core::float4 mUvRect{};      /**< xy scale, zw offset from frame UV to the image's UV */
        core::float4 mSourceRect{};  /**< the picture's crop in frame UV: xy corner, zw size */
        core::float4 mBorder{};      /**< rgb border colour ( linear ), w saturation */

        // Look.
        core::float4 mTint{};        /**< rgb tint times 2^exposure, w contrast */
        core::float4 mCrt{};         /**< x curvature, y scanline strength, z vignette, w scanline count */

        core::float2 mChromaOffset{}; /**< chroma siting, in the image's UV */
        core::float2 mFitScale{};    /**< output UV to picture UV around the centre: above 1 shows borders */

        // Output size, and bindless descriptors.
        core::u32 mSize{};           /**< output width ( low 16 bits ), height ( high 16 bits ) */
        core::u32 mColor{};          /**< bindless SRV of the RGB image or the R8 luma plane */
        core::u32 mChroma{};         /**< bindless SRV of the R8G8 chroma plane */
        core::u32 mOutput{};         /**< bindless UAV of the picture ( its mip 0 ) */
        core::u32 mSampler{};        /**< bindless linear clamp sampler */
        core::u32 mFlags{};          /**< transfer, matrix, range, orientation, CRT, RGB ( VideoPresent_Comp ) */
        core::u32 mPadding[2]{};
    };

    /** Push constants of VideoMip_Comp.slang, which builds one level of the picture's mip chain. */
    struct alignas( 16 ) PictureMipParameters {
        core::float2 mInverseSize{};
        core::u32 mSource{}; /**< bindless SRV of the level above */
        core::u32 mTarget{}; /**< bindless UAV of this level's scratch texture */
        core::u32 mSampler{};
        core::u32 mPadding[3]{};
    };

    /**
     * The RGB picture a screen shows, composed from a decoded video frame or a camera's image: the
     * part shown, how it fits the screen, its colour and the CRT look, with a mip chain.
     * It needs only the RHI and records nothing itself. For a frame that NeedsComposing():
     * one dispatch of VideoPresent_Comp with MakeParameters, reading GetFrame() and writing
     * GetTexture(). With mip maps, each level 1..n-1 is then built into its own scratch texture
     * ( VideoMip_Comp with MakeMipParameters, reading the level above: GetTexture() for level 1 ) and
     * copied into GetTexture()'s mip of the same level. MarkComposed() ends it.
     */
    class ScreenPicture final : public core::ReferenceCounted<ScreenPicture> {
    public:
        /** The longest mip chain a picture gets. */
        static constexpr core::u32 kMaxMipCount{ 10 };

    public:
        explicit ScreenPicture( renderer::rhi::IGpuDevice &device );

        auto SetSource( const PictureSource &source ) -> void;
        /** The frame to show; an empty one keeps the last picture. */
        auto SetFrame( const PictureFrame &frame ) -> void;
        /** The mapping, colour and look; the frame is composed again on change. */
        auto SetSettings( const VideoPictureSettings &settings ) -> void;

        auto MarkComposed() -> void;

        MKT_NODISCARD auto GetFrame() const -> const PictureFrame &;

        /** The picture, gamma-2.2 encoded like any colour map ( RGBA8, or RGBA16F for HDR video ), with
         * its mip chain. Empty until the source is known. */
        MKT_NODISCARD auto GetTexture() const -> renderer::rhi::TextureHandle;

        /** Changes with the frame, the settings and the texture. */
        MKT_NODISCARD auto GetRevision() const -> core::u64;

        /** Whether the texture holds any picture yet ( it may be the previous frame ). */
        MKT_NODISCARD auto HasPicture() const -> bool;
        /** Whether the frame to show still has to be composed. */
        MKT_NODISCARD auto NeedsComposing() const -> bool;

        /** Thread groups of VideoPresent_Comp. */
        MKT_NODISCARD auto GetGroups() const -> core::uint3;
        MKT_NODISCARD auto MakeParameters( core::u32 color, core::u32 chroma, core::u32 output, core::u32 sampler ) const -> PictureParameters;

        /** Levels of GetTexture(); 1 without mip maps. */
        MKT_NODISCARD auto GetMipCount() const -> core::u32;
        MKT_NODISCARD auto GetMipSize( core::u32 level ) const -> core::uint2;
        MKT_NODISCARD auto GetMipGroups( core::u32 level ) const -> core::uint3;
        /** The scratch texture level @p level ( 1..GetMipCount()-1 ) is built into before its copy. */
        MKT_NODISCARD auto GetMipScratch( core::u32 level ) const -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto MakeMipParameters( core::u32 level, core::u32 source, core::u32 target, core::u32 sampler ) const -> PictureMipParameters;

    private:
        // [Internal usage]
        auto CreateTextures() -> void;

        /** The frame after the crop and rotation, in pixels. */
        MKT_NODISCARD auto GetShownSize() const -> core::float2;

    private:
        renderer::rhi::IGpuDevice *mDevice{};

        PictureSource mSource{};
        PictureFrame mFrame{};
        VideoPictureSettings mSettings{};

        renderer::rhi::TextureHandle mTexture{};
        eastl::vector<renderer::rhi::TextureHandle> mMipScratch{};

        core::u64 mRevision{};
        core::u64 mComposedGeneration{};

        bool mHasPicture{};
    };

    using ScreenPictureHandle = core::Ref<ScreenPicture>;
}// namespace mikoto::mediaplayer

#endif// MIKOTO_MEDIAPLAYER_VIDEO_SCREEN_PICTURE_HH
