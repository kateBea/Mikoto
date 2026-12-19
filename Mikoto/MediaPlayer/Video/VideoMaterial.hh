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

#ifndef MIKOTO_MEDIAPLAYER_VIDEO_MATERIAL_HH
#define MIKOTO_MEDIAPLAYER_VIDEO_MATERIAL_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::mediaplayer {

    /** Where the picture goes on the surface material. */
    enum class VideoOutputMode : core::u32 {
        eEmissive,  // a display: the picture glows under the surface's coat
        eBaseColor, // a projection or a print: the picture is lit like paint
        eBoth,      // both at once
    };

    /** How the picture fills a screen whose aspect differs from the video's. */
    enum class VideoFit : core::u32 {
        eStretch,// fills the screen, distorting the picture
        eFit,    // the whole picture, with borders ( letterbox, pillarbox )
        eFill,   // fills the screen, cropping the picture
    };

    enum class VideoRotation : core::u32 { e0, e90, e180, e270 };

    /** What a stopped or not yet decoded video shows. */
    enum class VideoOffState : core::u32 {
        eOffColor,   // the off colour ( a dark screen )
        ePosterFrame,// the clip's first frame
        eLastFrame,  // the last frame shown
    };

    /** The display's own structure, added on top of the picture. */
    enum class VideoDisplayLook : core::u32 {
        eNone,
        eLcd,    // RGB subpixel stripes
        eLedWall,// round emitters on a dark board
        eCrt,    // curvature, scanlines and vignette
    };

    /**
     * How a video shows on a surface, beside the surface material of the screen itself.
     * @details Mapping, colour and the CRT look are applied once per decoded frame when the
     * frame is converted to RGB; brightness, the output mode, the pixel grid and the
     * viewing-angle falloff are applied where the surface is shaded.
     */
    struct VideoMaterialDescription {
        VideoOutputMode mMode{ VideoOutputMode::eEmissive };
        /** Luminance of full white in the emissive modes, in nits ( cd/m² ). */
        core::f32 mLuminance{ 200.0f };
        core::float3 mTint{ 1.0f };
        /** Exposure in stops, applied to the linear picture. */
        core::f32 mExposure{};
        core::f32 mContrast{ 1.0f };
        core::f32 mSaturation{ 1.0f };

        /** Part of the video shown, in video UV: xy the top-left corner, zw the size. */
        core::float4 mCrop{ 0.0f, 0.0f, 1.0f, 1.0f };
        VideoRotation mRotation{ VideoRotation::e0 };
        bool mFlipX{};
        bool mFlipY{};
        VideoFit mFit{ VideoFit::eStretch };
        /** Width over height of the screen surface; the fit modes compare it with the video's. */
        core::f32 mScreenAspect{ 16.0f / 9.0f };
        core::float3 mBorderColor{ 0.0f };

        /** A mip chain per frame avoids shimmer at a distance. */
        bool mMipmaps{ true };

        VideoOffState mOffState{ VideoOffState::ePosterFrame };
        core::float3 mOffColor{ 0.0f };
        /** Seconds to fade between the off state and the picture. */
        core::f32 mFadeSeconds{ 0.25f };

        VideoDisplayLook mLook{ VideoDisplayLook::eNone };
        /** Strength of the pixel structure up close ( LCD, LED wall, CRT scanlines ). */
        core::f32 mLookStrength{ 0.6f };
        /** CRT only: barrel curvature and edge darkening. */
        core::f32 mCurvature{ 0.08f };
        core::f32 mVignette{ 0.3f };
        /** How much brightness drops at grazing angles: 0 none, 1 a cheap panel. */
        core::f32 mViewAngleFalloff{};

        auto operator==( const VideoMaterialDescription &other ) const -> bool = default;
    };

    /** The built-in starting points ( Content Browser > Create > Video material, and the Inspector ). */
    enum class VideoMaterialPreset : core::u32 { eMonitor, eTelevision, eLedBillboard, eProjector, eCrt, eCount };

    MKT_NODISCARD auto MakeVideoMaterialPreset( VideoMaterialPreset preset ) -> VideoMaterialDescription;
    MKT_NODISCARD auto GetVideoMaterialPresetName( VideoMaterialPreset preset ) -> eastl::string_view;

    /**
     * A video material asset ( .mktvmat, YAML ). Read once per file and shared; Save makes every
     * user read it again ( GetRevision ).
     */
    class VideoMaterialAsset final {
    public:
        static constexpr const char *kExtension{ ".mktvmat" };

        /** The asset at @p path; null when it cannot be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const VideoMaterialAsset>;
        /** Writes @p description to @p path; false on failure. */
        static auto Save( const filesystem::Path &path, const VideoMaterialDescription &description ) -> bool;
        /** Counts saves, so holders of an asset know to read it again. */
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        MKT_NODISCARD auto GetDescription() const -> const VideoMaterialDescription &;
        MKT_NODISCARD auto GetPath() const -> const filesystem::Path &;

    private:
        filesystem::Path mPath{};
        VideoMaterialDescription mDescription{};
    };
}// namespace mikoto::mediaplayer

#endif
