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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_AIR_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_AIR_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

    class TransferContext;
    class VolumeModule;

    /** How fine the fog's grid is and how far it reaches; more shows sharper light shafts and costs time and memory. */
    enum class FogQuality : core::u8 {
        eLow,
        eMedium,
        eHigh,
        eEpic,
    };

    /** What lies between the camera and things, for everyone who asks ( base/AirLight.slang ). */
    struct AirFrame {
        core::uint4 mGrid{};  /**< cells across, down and in depth; how many of those lie in the near part */
        core::float4 mRange{}; /**< where the near part ends, and the whole grid, in metres */

        core::u64 mAtmosphere{}; /**< 0 without haze */
        core::u32 mHazeRadiance{};
        core::u32 mHazeTransmittance{};
        core::u32 mHazeSampler{};

        core::u32 mFogRadiance{};
        core::u32 mFogTransmittance{};
        core::u32 mSampler{};
        core::u32 mHasFog{};
        core::u32 mShafts{};
        core::u32 mSmoke{};
        core::u32 mSmokeRange{};
    };

    /** The fog's own passes also need the last frame, to find what a cell held then ( Fog_Common.slang ). */
    struct FogFrame {
        AirFrame mAir{};

        core::float4x4 mPreviousViewProjection{ 1.0f };
        core::float4 mPreviousCamera{};  /**< w: 1 for orthographic cameras */
        core::float4 mPreviousForward{}; /**< w: where its grid ended */

        core::f32 mHistoryWeight{};
        core::u32 mFrameIndex{};
        core::u32 mAnimatesNoise{};
        core::u32 mPadding{};
    };

    inline constexpr core::usize kFogShadowCascades{ 3 };

    /** The boxes along the sunlight that hold how much fog and smoke stands in its way ( base/FogShadow.slang ). */
    struct FogShadowFrame {
        eastl::array<core::float4, kFogShadowCascades> mCascades{}; /**< xyz: centre; w: half width in metres */
        core::float4 mRight{};
        core::float4 mUp{};
        core::float4 mToSun{};

        core::u32 mOpticalDepth{};
        core::u32 mOutput{};
        core::u32 mSampler{};
        core::u32 mIsEnabled{};
    };

    /** The air in the graph. Handles of fog and of smoke are empty without them in the scene. */
    struct AirInfo {
        FGBufferHandle mFrame{};       /**< FogFrame; CameraData::mAir points at it */
        FGBufferHandle mShadowFrame{}; /**< FogShadowFrame; CameraData::mFogShadow points at it */
        FGTextureHandle mShadowDepth{};

        // The grid, and the last frame's.
        FGTextureHandle mLighting{};
        FGTextureHandle mExtinction{};
        FGTextureHandle mSun{}; /**< with sharp shafts */
        FGTextureHandle mLightingHistory{};
        FGTextureHandle mExtinctionHistory{};
        FGTextureHandle mSunHistory{};

        // Summed up along the view, haze included.
        FGTextureHandle mRadiance{};
        FGTextureHandle mTransmittance{};

        FGTextureHandle mShafts{};

        // Smoke at half resolution: what it sends to the camera and lets through, and where it stands.
        FGTextureHandle mSmoke{};
        FGTextureHandle mSmokeRange{};
        bool mIsDrawingSmoke{}; /**< while the pass that draws it is registered */

        FGTextureHandle mSceneCopy{};
        FGSamplerHandle mSampler{};
    };

    /** Declares that a task draws something behind the air ( GetAirLight ). */
    auto ReadAirLight( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** The same for the passes that lay the air over the finished picture, which add the sharp shafts. */
    auto ReadLightShafts( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** Declares that a task lights something through clouds, fog and smoke ( GetSunTransmittance, GetFogTransmittance ). */
    auto ReadAirShadow( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /** A frame's air. */
    struct AirInputs {
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        const VolumeModule *mVolumes{};

        eastl::optional<core::float3> mToSun{};
        core::f32 mAmbientScale{};
        bool mHasHaze{};         /**< an atmosphere with aerial perspective */
        bool mIsAtmosphere{};    /**< an atmosphere draws the sky, and with it the air */
        bool mAveragesFrames{};  /**< temporal anti-aliasing follows */
        bool mVolumesChanged{};
    };

    /**
     * The air between the camera and things: the atmosphere's haze, fog, smoke and rain in one result.
     *
     *   Fog_Shadow      marches the sun through uneven volumes, once for everything it lights
     *   Fog_Lighting    adds all volumes up in a grid along the view, and lights the sum
     *   Fog_Integration sums the cells up from the camera on, together with the haze
     *   Smoke_Render    marches through smoke, which is too fine for the grid, up to what is behind it
     *   Fog_Shafts      sharpens the sun's shafts from its shadow map
     *
     * Without fog only the haze is there. Whoever draws something asks GetAirLight.
     */
    class AirModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Fog" };

        AirModule( rhi::RenderResolution resolution, FogQuality quality );

        /** Forgets the last frame's fog ( the world's origin moved ). */
        auto ResetHistory() -> void;

        auto Prepare( const AirInputs &inputs ) -> void;

        /** The records. Before the camera, which hands them to every shader. */
        auto RegisterResources( FrameGraph &graph, bool hasFog, bool hasSmoke ) -> void;

        /** The sun's way through uneven volumes; before anything is lit. */
        auto RegisterShadow( FrameGraph &graph ) -> void;

        /** The fog's grid. Needs shadow maps, the haze and the light of the place. */
        auto RegisterGrid( FrameGraph &graph ) -> void;

        /** Smoke, once the depth of everything opaque is there. */
        auto RegisterSmoke( FrameGraph &graph ) -> void;

        /** Once the depth of everything opaque is there. */
        auto RegisterShafts( FrameGraph &graph ) -> void;

        /** Lays the air over the picture where no atmosphere does it. */
        auto RegisterComposite( FrameGraph &graph ) -> void;

        /** Fills every sample with the finished picture, for glass that is blended with all of them afterwards. */
        auto RegisterMultisample( FrameGraph &graph, rhi::Multisampling samples ) -> void;

    private:
        auto Upload( TransferContext &context, const core::Blackboard &blackboard ) -> void;
        auto UploadShadow( TransferContext &context, const AirInfo &info ) const -> void;

        auto RegisterLighting( FrameGraph &graph ) -> void;
        auto RegisterIntegration( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto HasFog() const -> bool;
        MKT_NODISCARD auto HasSmoke() const -> bool;
        MKT_NODISCARD auto HasSharpShafts() const -> bool;
        MKT_NODISCARD auto NeedsShadow() const -> bool;

    private:
        rhi::RenderResolution mResolution{};
        FogQuality mQuality{};
        AirInputs mInputs{};
        FogFrame mFrame{};

        core::u64 mVolumeSet{}; /**< which volumes the last frame had */
        bool mIsHistoryValid{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_AIR_MODULE_HH
