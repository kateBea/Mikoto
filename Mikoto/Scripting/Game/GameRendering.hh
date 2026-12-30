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


#ifndef MIKOTO_SCRIPTING_GAME_RENDERING_HH
#define MIKOTO_SCRIPTING_GAME_RENDERING_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {
    struct SceneRenderSettings;
}

namespace mikoto::scripting {

    /** What cleans the noise of traced light. */
    enum class GameDenoiser : core::u8 {
        eOff,
        eAutomatic, /**< DLSS where it runs, else NRD */
        eNrd,
        eOidn,
        eDlss,
    };

    /** Where light that bounced comes from. */
    enum class GameIndirectLight : core::u8 {
        eEnvironment,  /**< the sky and reflection probes */
        eProbeVolumes, /**< baked beforehand */
        eRayTraced,    /**< live */
    };

    enum class GameTemporalQuality : core::u8 {
        eMedium,
        eHigh,
        eUltra,
    };

    enum class GameFogQuality : core::u8 {
        eLow,
        eMedium,
        eHigh,
        eEpic,
    };

    /** The picture, or how it is made. */
    enum class GameRenderView : core::u8 {
        ePicture,
        eTriangles,      /**< a color per object, a shade per triangle */
        eLevelsOfDetail, /**< the level each mesh is drawn at */
        eClusters,       /**< of virtual geometry, a color each */
        eClusterLevels,
        eTriangleSize,   /**< pixels per triangle */
        eShadowPages,    /**< of the sun's virtual shadow map */
        eLights,         /**< how many reach each pixel */
        eBouncedLight,
        eNoise,          /**< the traced picture before it is cleaned */
        eMotion,
        eShadowTexels,   /**< how large a shadow map's texels look */
        eKeptShadows,    /**< which shadow maps this frame drew and which it kept */
        eLampShadows,    /**< the maps of all lamps */
        eExposureColors, /**< a color per stop around middle grey */
        eDepthOfField,   /**< black in focus, green before it, blue behind it */
    };

    /** How a running game draws its picture. */
    struct GameRenderingValues {
        // The renderer.
        bool mPathTracing{};
        bool mDeferredShading{ true };
        bool mVirtualGeometry{ true };
        core::f32 mLodError{ 1.0f }; /**< in pixels */

        // Light.
        bool mVirtualShadowMaps{};
        bool mContactShadows{ true };
        bool mSampledLamps{};
        bool mRayTracedReflections{};
        GameIndirectLight mIndirectLight{ GameIndirectLight::eEnvironment };
        GameFogQuality mFogQuality{ GameFogQuality::eMedium };

        // Traced light.
        core::i32 mPathSamples{ 1 }; /**< per pixel and frame */
        GameDenoiser mDenoiser{ GameDenoiser::eOff };

        GameTemporalQuality mTemporalQuality{ GameTemporalQuality::eHigh };
        core::f32 mMotionBlur{}; /**< degrees of the shutter, 0 for none */
        GameRenderView mView{ GameRenderView::ePicture };

        auto operator==( const GameRenderingValues & ) const -> bool = default;
    };

    /**
     * What scripts change about the renderer while the game runs, over its project's settings: a path-traced photo mode, a
     * cutscene with more samples, a demo that compares two ways to draw. It ends with the game and is never saved. What a player
     * chooses in a menu is in GameSettings.
     */
    class GameRendering final {
    public:
        MKT_NODISCARD static auto Get() -> const GameRenderingValues &;

        /** Takes the project's settings, and forgets what scripts changed. */
        static auto SetProject( const renderer::SceneRenderSettings &project ) -> void;

        static auto Set( const GameRenderingValues &values ) -> void;

        /** Back to the project's settings. */
        static auto Reset() -> void;

        /** Counts every change, so renderers know to apply the settings again. */
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        /** Writes the values scripts changed into @p settings, which are the project's with the player's over them. */
        static auto ApplyTo( renderer::SceneRenderSettings &settings ) -> void;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_RENDERING_HH
