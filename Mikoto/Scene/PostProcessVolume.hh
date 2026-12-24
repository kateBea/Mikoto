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

#ifndef MIKOTO_SCENE_POST_PROCESS_VOLUME_HH
#define MIKOTO_SCENE_POST_PROCESS_VOLUME_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>
#include <yaml-cpp/yaml.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Material/PostProcessMaterial.hh>

namespace mikoto::scene {

    class World;
    class Camera;

    /** Where exposure settings apply. */
    enum class ExposureScope : core::u32 {
        eLocalZone,
        eGlobalLevel,
        eOverlappingVolumes,
    };

    /** How brightness is measured. */
    enum class ExposureMetering : core::u32 {
        eHistogram,
        eCenterWeightedHistogram,
        ePhysicalCamera,
    };

    /** How a camera adapts to bright and dark. */
    struct AutoExposureSettings {
        bool mEnabled{};
        ExposureScope mScope{ ExposureScope::eLocalZone };

        ExposureMetering mMetering{ ExposureMetering::eHistogram };
        core::u64 mVolumeEntityID{};

        // Range, and stops added to the result.
        core::f32 mMinimumEv{ -10.0f };
        core::f32 mMaximumEv{ 20.0f };
        core::f32 mCompensation{}; /**< Stops; positive values brighten the image. */

        // Part of the histogram that counts.
        core::f32 mLowPercentile{ 0.02f };
        core::f32 mHighPercentile{ 0.98f };

        core::f32 mSpeedUp{ 3.0f }; /**< Adaptation rate toward brighter scenes, inverse seconds. */
        core::f32 mSpeedDown{ 1.0f };

        core::f32 mMiddleGrey{ 0.18f };
        core::f32 mPerceivedLightness{}; /**< 0 meters luminance, 1 how bright colours look ( base/Lightness.slang ). */

        core::f32 mHistogramMinimum{ -12.0f }; /**< Log2 luminance. */
        core::f32 mHistogramMaximum{ 20.0f };

        // Physical camera metering.
        core::f32 mShutterSeconds{ 1.0f / 125.0f };
        core::f32 mIso{ 100.0f };
        core::f32 mLensTransmission{ 0.78f };
    };

    /**
     * What scene and editor cameras start with: metering over the whole view, the camera's exposure
     * slider compensating on top. Previews and tools keep the manual default above.
     */
    inline constexpr AutoExposureSettings kCameraAutoExposure{ .mEnabled = true, .mScope = ExposureScope::eGlobalLevel };

    /** Where a volume's effects apply, and how they blend with others. */
    struct PostProcessVolumeSettings {
        bool mEnabled{ true };
        bool mUnbound{};

        // Where it acts.
        core::float3 mHalfExtent{ 5.0f }; /**< Local units; entity transform supplies placement/scale. */
        core::f32 mBlendDistance{}; /**< Outside falloff in world units. Zero requires containment. */
        core::f32 mBlendWeight{ 1.0f };

        core::i32 mPriority{};

        bool mOverrideExposure{};
        AutoExposureSettings mExposure{ .mEnabled = true, .mScope = ExposureScope::eGlobalLevel };
    };

    /** How much of a volume's material a camera gets. */
    struct PostProcessVolumeContribution {
        material::MaterialHandle mMaterial{};
        core::u64 mEntityID{};
        core::i32 mPriority{};
        core::f32 mWeight{};
    };

    auto SanitizeAutoExposure( AutoExposureSettings &settings ) -> void;
    auto SanitizePostProcessVolume( PostProcessVolumeSettings &settings ) -> void;
    MKT_NODISCARD auto SerializeAutoExposure( const AutoExposureSettings &settings ) -> YAML::Node;
    MKT_NODISCARD auto DeserializeAutoExposure( const YAML::Node &node ) -> AutoExposureSettings;
    MKT_NODISCARD auto SerializePostProcessVolume( const PostProcessVolumeSettings &settings ) -> YAML::Node;
    MKT_NODISCARD auto DeserializePostProcessVolume( const YAML::Node &node ) -> PostProcessVolumeSettings;

    /** Weight in [0,1] using the transformed box, including parent transforms. */
    MKT_NODISCARD auto GetPostProcessVolumeWeight( const PostProcessVolumeSettings &settings,
        const core::float4x4 &world, const core::float3 &position, bool requireContainment = false ) -> core::f32;
    /** Sorted high-to-low priority, then stable entity ID. Weights include coverage
     *  remaining after higher-priority volumes; a full local override excludes globals.
     *  The optional stage filters before coverage is assigned, so independent HDR
     *  and display-space volumes cannot suppress each other's material stages.
     *  Replaces contributions while retaining capacity for the next view update.
     *  Clearing releases previous material references; the caller owns the scratch list.
     */
    auto CollectPostProcessVolumes( const World *scene, const Camera *camera,
        eastl::vector<PostProcessVolumeContribution> &volumes,
        eastl::optional<material::PostProcessStage> stage = eastl::nullopt ) -> void;
    /** Returns an independently owned contribution list using the same ordering
     *  and coverage rules as CollectPostProcessVolumes.
     */
    MKT_NODISCARD auto GetPostProcessVolumes( const World *scene, const Camera *camera,
        eastl::optional<material::PostProcessStage> stage = eastl::nullopt ) -> eastl::vector<PostProcessVolumeContribution>;
    MKT_NODISCARD auto GetViewAutoExposure( const World *scene, const Camera *camera ) -> AutoExposureSettings;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_POST_PROCESS_VOLUME_HH
