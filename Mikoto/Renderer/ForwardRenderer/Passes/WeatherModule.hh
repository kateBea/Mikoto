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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_WEATHER_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_WEATHER_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/Obstacles.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>

#include <Scene/Weather.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

    class ComputeContext;
    class RasterContext;
    class TransferContext;

    inline constexpr core::u32 kShelterCascades{ 2 };

    /** Mirrored in base/Weather.slang. */
    struct WeatherZoneRecord {
        core::float4x4 mWorldToBox{ 1.0f };
        core::float4 mHalfSize{}; /**< w: metres inside its sides over which it takes over; below 0 it is everywhere */
        core::float4 mFalling{};  /**< rain and snow in millimetres of water per hour */
        core::float4 mGround{};   /**< wetness, puddles, snow in metres */
    };

    /** What shaders know about the weather ( base/Weather.slang ). */
    struct WeatherFrame {
        eastl::array<WeatherZoneRecord, scene::kMaxWeatherZones> mZones{};
        eastl::array<core::float4x4, kShelterCascades> mShelter{};
        core::float4 mShelterDepth{};
        core::float4 mFall{};
        core::float4 mTracks{};
        core::uint4 mTextures{};
        core::u32 mZoneCount{};
        core::u32 mSampler{};
        core::f32 mTime{};
        core::u32 mIsSheltering{};
    };

    class WeatherModule;

    /** The weather in the graph. */
    struct WeatherInfo {
        const WeatherModule *mModule{};
        FGBufferHandle mFrame{}; /**< WeatherFrame; CameraData::mWeather points at it */
        FGSamplerHandle mSampler{};

        /** What lies between the sky and the ground, seen along the falling drops. */
        eastl::array<FGTextureHandle, kShelterCascades> mShelter{};
        FGBufferHandle mShelterRecords{};

        FGTextureHandle mTracks{}; /**< how high snow may stand around the camera */
        FGBufferHandle mPresses{};

        FGBufferHandle mDrops{};
        FGBufferHandle mDropArguments{};
        FGBufferHandle mSplashes{};
    };

    /** Declares that a task's surfaces get wet and snowed on ( ApplyWeather in base/Weather.slang ). */
    auto ReadWeather( FGTask &task, const FrameGraph &graph, FGPipelineStage stage ) -> FGTask &;
    /** The same at the stage where the task's kind usually reads. */
    auto ReadWeather( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /**
     * A view's rain and snow:
     *
     *   Weather_Shelter   depth along the falling drops, near and far: below roofs and trees it stays dry
     *   Weather_Tracks    what moves through snow presses it down
     *   Weather_Drops     places drops, flakes and splashes around the camera, and lights them
     *   Weather_Render    draws them
     *   Weather_Lens      drops on the lens, while the camera looks into the rain
     *
     * Wet ground, puddles and snow are part of every surface: its shader asks base/Weather.slang.
     */
    class WeatherModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Weather" };

        explicit WeatherModule( rhi::RenderResolution resolution );

        auto Prepare( const scene::World *world, const scene::Camera *camera, core::f32 ambientScale ) -> void;

        /** The record and the maps. Before the camera, which hands them to every shader. */
        auto RegisterResources( FrameGraph &graph ) -> void;

        /** Before the first surface is worked out, once the scene's geometry is there. */
        auto RegisterMaps( FrameGraph &graph ) -> void;

        /** After everything opaque and the fog. */
        auto RegisterPrecipitation( FrameGraph &graph ) -> void;

        /** Over the finished picture, before it gets its display colors. */
        auto RegisterLens( FrameGraph &graph ) -> void;

        /** Whether there is anything to see of the weather. */
        MKT_NODISCARD auto IsVisible() const -> bool;
        /** Whether it is another weather than in the last frame. */
        MKT_NODISCARD auto HasChanged() const -> bool { return mHasChanged; }

    private:
        auto Upload( TransferContext &context, const core::Blackboard &blackboard ) -> void;
        auto UpdateShelter() -> void;
        auto UpdateTracks( TransferContext &context, const WeatherInfo &info ) -> void;
        auto UpdateLens() -> void;

        auto RegisterShelter( FrameGraph &graph ) -> void;
        auto RegisterTracks( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto HasFalling() const -> bool;
        MKT_NODISCARD auto HasSnow() const -> bool;

    private:
        rhi::RenderResolution mResolution{};
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};
        core::f32 mAmbientScale{};

        eastl::vector<scene::WeatherZone> mZones{};
        bool mHasChanged{};

        WeatherFrame mFrame{};
        core::u32 mFrameIndex{};
        core::u64 mWorldFrame{};
        core::f32 mDelta{};

        GeometryViewBatch mCasters{};
        eastl::array<core::float4x4, kShelterCascades> mShelterViews{};

        // Tracks in snow.
        ObstacleTracker mObstacles{};
        core::u32 mPressCount{};
        core::float2 mPreviousMiddle{};
        core::f32 mRise{};
        bool mAreTracksNew{};

        core::f32 mLensRain{}; /**< 0 to 1: how full the lens is */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_WEATHER_MODULE_HH
