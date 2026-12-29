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

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>
#include <Material/PostProcessMaterial.hh>
#include <Scene/Exposure.hh>

namespace mikoto::scene {

    class World;
    class Camera;

    /** Where a volume's effects apply, and how they blend with others. */
    struct PostProcessVolumeSettings {
        bool mEnabled{ true };
        bool mUnbound{};

        // Where it acts.
        core::float3 mHalfExtent{ 5.0f }; /**< Local units; entity transform supplies placement/scale. */
        core::f32 mBlendDistance{}; /**< Outside falloff in world units. Zero requires containment. */
        core::f32 mBlendWeight{ 1.0f };

        core::i32 mPriority{};

        /** The part of the sky's light that comes in, where nothing measures it ( probe volumes, traced rays ): a room lets in little. */
        core::f32 mSkyVisibility{ 1.0f };

        bool mOverrideExposure{};
        ExposureSettings mExposure{};
    };

    /** How much of a volume's material a camera gets. */
    struct PostProcessVolumeContribution {
        material::MaterialHandle mMaterial{};
        core::u64 mEntityID{};
        core::i32 mPriority{};
        core::f32 mWeight{};
    };

    auto SanitizePostProcessVolume( PostProcessVolumeSettings &settings ) -> void;
    MKT_NODISCARD auto SerializePostProcessVolume( const PostProcessVolumeSettings &settings ) -> yaml::Node;
    MKT_NODISCARD auto DeserializePostProcessVolume( const yaml::Node &node ) -> PostProcessVolumeSettings;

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

    /** A camera's exposure, or that of the volume it is in ( ExposureSettings::mScope ). */
    MKT_NODISCARD auto GetViewExposure( const World *scene, const Camera *camera ) -> ExposureSettings;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_POST_PROCESS_VOLUME_HH
