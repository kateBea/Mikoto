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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_CAMERA_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_CAMERA_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <EASTL/array.h>
#include <Material/OpenPbrTables.hh>

#include <Renderer/Core/FrameGraph.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    /**
     * Shadow diagnostics the forward shading pass draws over the shaded image. The values
     * are mirrored by kShadowDebugView* in Camera_Helpers.slang.
     */
    enum class ShadowDebugView : core::u32 {
        eOff,
        /** Tint by the directional cascade that shades the pixel. */
        eCascades,
        /** Tint by why a pixel did or did not read the screen-space visibility image. */
    };

    // https://www.sidefx.com/docs/houdini/solaris/kug/cameras.html
    // https://github.com/mmp/pbrt-v3/blob/master/src/cameras/realistic.cpp
    // https://www.pbr-book.org/3ed-2018/Camera_Models/Realistic_Cameras
    // https://www.pbr-book.org/3ed-2018/Camera_Models/Environment_Camera

    /** The camera as every shader reads it. */
    struct CameraData {
        core::float4x4 mView{};
        core::float4x4 mProjection{};

        core::float4x4 mInverseProjection{};
        core::float4x4 mInverseViewProjection{}; /**< inverse(proj * view) */

        core::float4 mCameraPosition{};

        core::float4 mPlaneBounds{};     /**< Near and far plane (x = zNear, y = zFar) */
        core::float4 mScreenDimensions{}; /**< Width and Height (x = Width, y = Height) */

        core::f32 mExposure{ 1.0f };
        core::u32 mShadowDebugView{}; /**< ShadowDebugView */
        core::u64 mVolumes{};
        core::u64 mAir{};       /**< FogFrame: what lies between the camera and things ( AirModule ) */
        core::u64 mFogShadow{}; /**< FogShadowFrame, or 0 without fog */

        core::u64 mAtmosphere{};
        core::u32 mAtmosphereTransmittance{};
        core::u32 mAtmosphereSampler{};
        core::u64 mClouds{};

        /** The world's grooms, for hair shadows on other surfaces. */
        core::u64 mHairGrooms{};
        core::u64 mHairDensity{};
        core::u32 mHairGroomCount{};
        core::f32 mTime{}; /**< the world's, in seconds */
        core::u64 mHairShadow{}; /**< HairOpacityRecord ( HairModule ), or 0. */

        /** Order-independent transparency's frame record ( TransparencyModule ); 0 without. */
        core::u64 mTransparency{};

        /** The decals' frame record ( DecalModule ); 0 without. */
        core::u64 mDecals{};

        /** The reflection probes' frame record ( ReflectionProbeModule ); 0 without. */
        core::u64 mReflectionProbes{};

        /** The light around every point ( AmbientLightModule ); 0 where it is the sky's alone. */
        core::u64 mAmbientLight{};

        /** The light grid's frame record ( LightGridFrame in PrepassModule ); 0 without. */
        core::u64 mLights{};

        /** Rain, wet ground and snow ( WeatherFrame in WeatherModule ); 0 without. */
        core::u64 mWeather{};

        /** OpenPBR's tables and their sampler ( OpenPbrTablesModule; the shaders' OpenPbrTableBindings ). */
        eastl::array<core::u32, material::kOpenPbrTableCount> mOpenPbrTables{};
        core::u32 mOpenPbrSampler{};
    };

    /** The camera's buffer in the graph. */
    struct CameraModuleInfo {
        FGBufferHandle mCameraData{};
    };

    /** Uploads the camera, so later passes can read it. */
    class CameraModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Camera" };

        explicit CameraModule( rhi::RenderResolution resolution );

        auto RegisterCameraSetupPass( FrameGraph &graph ) -> void;

        /**
         * Puts the camera back where it is without the film's shift: what draws after temporal
         * anti-aliasing has no history to average, and would tremble.
         */
        auto RegisterSteadyCamera( FrameGraph &graph ) -> void;

        auto SetExposure( core::f32 value ) -> void;

        auto SetCamera( const scene::Camera *camera ) -> void;

        /** The world's time in seconds, which materials read. */
        auto SetTime( core::f64 seconds ) -> void;
        auto SetShadowDebugView( ShadowDebugView view ) -> void;

        /** Moves the picture on the film ( TemporalModule::GetFilmShiftMatrix ). */
        auto SetFilmShift( const core::float4x4 &shift ) -> void;

    private:
        // [Internal usage]
        auto SetProjection( const core::float4x4 &projection ) -> void;

    private:
        CameraData mCameraData{};
        core::float4x4 mFilmShift{ 1.0f };
        const scene::Camera *mCamera{};

        core::f32 mExposure{ 1.0f };

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_CAMERA_MODULE_HH
