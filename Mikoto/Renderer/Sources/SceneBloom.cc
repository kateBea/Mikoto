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

#include <glm/common.hpp>

#include <Material/PostProcessMaterial.hh>

#include <Renderer/Postprocess/SceneBloom.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::scene;

    MKT_NODISCARD static auto GetSceneMaterialBloom( const World* scene ) -> const BloomSettings* {
        if ( !scene ) {
            return nullptr;
        }

        const BloomSettings* selected{};
        core::u64 selectedOwner{};

        for ( const auto [entity, tag, component]:
            scene->GetRegistry().view<TagComponent, PostProcessMaterialComponent>().each() ) {
            if ( !tag.IsActive() || ( selected && selectedOwner <= tag.GetGuid() ) ) {
                continue;
            }

            const auto handle{ component.GetMaterial() };
            const auto* material{ dynamic_cast<const material::PostProcessMaterial*>( handle.GetPtr() ) };

            // One HDR bloom chain serves the scene. Use the same entity order as grading.
            if ( material && material->IsBloomEnabled() ) {
                selected = &material->GetBloomSettings();
                selectedOwner = tag.GetGuid();
            }
        }

        return selected;
    }

    auto GetViewBloom( const World *scene, const Camera *camera, const BloomSettings &fallback,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes ) -> eastl::optional<BloomSettings> {
        const auto *sceneBloom{ GetSceneMaterialBloom( scene ) };
        const auto &base{ sceneBloom ? *sceneBloom : fallback };

        scene::CollectPostProcessVolumes( scene, camera, volumes );

        core::f32 coverage{};
        core::f32 largestWeight{};
        BloomMethod method{ base.mMethod };

        for ( const auto &volume: volumes ) {
            if ( const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( volume.mMaterial.GetPtr() ) } ) {
                coverage += volume.mWeight;

                if ( volume.mWeight > largestWeight ) {
                    largestWeight = volume.mWeight;
                    method = material->GetBloomSettings().mMethod;
                }
            }
        }

        if ( largestWeight <= 0.0f ) {
            return sceneBloom ? eastl::optional<BloomSettings>{ base } : eastl::nullopt;
        }

        const auto remaining{ glm::max( 1.0f - coverage, 0.0f ) };

        // One chain serves the view: the method with the most weight, to which the other one adds no light.
        method = remaining > largestWeight ? base.mMethod : method;
        BloomSettings blended{ BloomLook{
            .mMethod = method,
            .mSpread = 0.0f,
            .mIntensity = 0.0f,
            .mScatter = 0.0f,
            .mRadius = 0.0f,
        } };

        const auto add{ [&blended]( const BloomSettings &settings, const core::f32 weight ) -> void {
            const bool adds{ settings.mEnabled && settings.mMethod == blended.mMethod };
            blended.mSpread += adds ? settings.mSpread * weight : 0.0f;
            blended.mIntensity += adds ? settings.mIntensity * weight : 0.0f;
            blended.mThreshold += settings.mThreshold * weight;
            blended.mScatter += settings.mScatter * weight;
            blended.mRadius += settings.mRadius * weight;
        } };

        for ( const auto &volume: volumes ) {
            if ( const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( volume.mMaterial.GetPtr() ) } ) {
                add( material->GetBloomSettings(), volume.mWeight );
            }
        }

        add( base, remaining );
        blended.mEnabled = GetBloomStrength( blended ) > 0.0f;
        return blended;
    }
}// namespace mikoto::renderer
