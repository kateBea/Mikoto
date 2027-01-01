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

#ifndef MIKOTO_MATERIAL_VIDEO_MATERIAL_HH
#define MIKOTO_MATERIAL_VIDEO_MATERIAL_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Material/Material.hh>
#include <Material/Graph/MaterialGraphState.hh>

#include <MediaPlayer/Types.hh>

namespace mikoto::material {

    /** Where the picture goes on the surface material. */
    enum class VideoOutputMode : core::u32 {
        eEmissive,  /**< a display: the picture glows under the surface's coat */
        eBaseColor, /**< a projection or a print: the picture is lit like paint */
        eBoth,      /**< both at once */
        eCount,
    };

    /** What a stopped or not yet decoded video shows. */
    enum class VideoOffState : core::u32 {
        eOffColor,   /**< the off colour ( a dark screen ) */
        ePosterFrame, /**< the clip's first frame */
        eLastFrame,  /**< the last frame shown */
        eCount,
    };

    /** The display's own structure, added on top of the picture. */
    enum class VideoDisplayLook : core::u32 {
        eNone,
        eLcd,    /**< RGB subpixel stripes */
        eLedWall, /**< round emitters on a dark board */
        eCrt,    /**< curvature, scanlines and vignette */
        eCount,
    };

    /**
     * How a video shows on a surface, beside the surface material of the screen itself. A
     * VideoMaterial holds one as its authored settings.
     * Mapping, colour and the CRT look are applied once per decoded frame when the player
     * converts it to RGB ( GetPicture ); brightness, the output mode, the pixel grid and the
     * viewing-angle falloff are applied where the surface is shaded ( graphics::ApplyVideoMaterial ).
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
        mediaplayer::VideoRotation mRotation{ mediaplayer::VideoRotation::e0 };
        
        bool mFlipX{};
        bool mFlipY{};
        mediaplayer::VideoFit mFit{ mediaplayer::VideoFit::eStretch };
        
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

        /** What the video player converts each frame with: the mapping, the colour and the CRT look. */
        MKT_NODISCARD auto GetPicture() const -> mediaplayer::VideoPictureSettings;

        auto operator==( const VideoMaterialDescription &other ) const -> bool = default;
    };

    /** The built-in starting points ( Content Browser > Create > Video material, and the Inspector ). */
    enum class VideoMaterialPreset : core::u32 { eMonitor, eTelevision, eLedBillboard, eProjector, eCrt, eCount };

    MKT_NODISCARD auto MakeVideoMaterialPreset( VideoMaterialPreset preset ) -> VideoMaterialDescription;
    MKT_NODISCARD auto GetVideoMaterialPresetName( VideoMaterialPreset preset ) -> eastl::string_view;

    /** The settings a video material's graph can set ( its Video Output node's pins ). */
    enum class VideoGraphSetting : core::u32 { eTint, eLuminance };

    /**
     * A video material file ( .mktmtl, Type VideoMaterial ). It holds authored settings and a
     * graph in the Video domain; a linked Tint or Luminance pin replaces that setting.
     * The graph decides one value per material, so it may use constants and parameters
     * ( scripts and material instances change those ), not surface inputs, textures or time.
     * Screens share one loaded material and edit it in place, like any other material.
     */
    class VideoMaterial final : public IMaterial, public core::RevisionTracked {
    public:
        static constexpr core::cstr kType{ "VideoMaterial" };

    public:
        explicit VideoMaterial( eastl::string_view name = "VideoMaterial", const VideoMaterialDescription &settings = {} );
        VideoMaterial( const VideoMaterial &other );

        auto ApplyGraph() -> void override;

        auto SetCompressionEnabled( bool enabled ) -> void override;

        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;
        auto Deserialize( const filesystem::Path &filename ) -> void override;
        auto Serialize( const filesystem::Path &filename ) const -> void override;

        auto SetName( eastl::string_view newName ) -> void override;

        /** The settings as authored and saved. */
        auto SetAuthored( const VideoMaterialDescription &settings ) -> void;

        MKT_NODISCARD auto GetGraph() -> graph::MaterialGraphState * override;
        MKT_NODISCARD auto GetGraph() const -> const graph::MaterialGraphState * override;

        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        MKT_NODISCARD auto GetName() const -> const eastl::string & override;
        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path &;

        MKT_NODISCARD auto GetAuthored() const -> const VideoMaterialDescription &;

        /** What screens use: the authored settings with the graph's linked settings applied. */
        MKT_NODISCARD auto GetSettings() const -> const VideoMaterialDescription &;
        /** Whether the graph sets @p setting, so editors show the authored value as overridden. */
        MKT_NODISCARD auto IsSetByGraph( VideoGraphSetting setting ) const -> bool;
        /** Changes whenever GetSettings may have changed: an edit, or a graph or parameter change. */
        MKT_NODISCARD auto GetSettingsRevision() const -> core::u64;

        ~VideoMaterial() override;

    private:
        // [Internal usage]

        /** Applies the graph's linked settings over the authored ones.
         * @return Why a linked setting was left authored ( it varies per pixel or over time ), or empty.
         */
        auto ResolveSettings() const -> eastl::string;
        auto RestoreProperties( const yaml::Node &node ) -> void;

        MKT_NODISCARD auto SerializeProperties() const -> yaml::Node;

    private:
        graph::MaterialGraphState mGraph{ graph::MaterialDomain::eVideo };
        eastl::string mName{};
        VideoMaterialDescription mAuthored{};

        // GetSettings resolves again when the material or its graph changed since.
        mutable VideoMaterialDescription mSettings{};
        mutable core::u64 mResolvedRevision{ ~core::u64{} };
        mutable bool mTintFromGraph{};
        mutable bool mLuminanceFromGraph{};

        mutable filesystem::Path mSourcePath{};
    };

    using VideoMaterialHandle = core::Ref<VideoMaterial>;
}// namespace mikoto::material

#endif// MIKOTO_MATERIAL_VIDEO_MATERIAL_HH
