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

#include <algorithm>
#include <limits>

#include <glm/gtc/matrix_inverse.hpp>

#include <Core/Exception.hh>
#include <Material/PostProcessMaterial.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scene/PostProcessVolume.hh>

namespace mikoto::scene {

    auto SanitizePostProcessVolume( PostProcessVolumeSettings &settings ) -> void {
        settings.mHalfExtent = glm::max( settings.mHalfExtent, core::float3{ 0.001f } );
        settings.mBlendDistance = std::max( settings.mBlendDistance, 0.0f );
        settings.mBlendWeight = std::clamp( settings.mBlendWeight, 0.0f, 1.0f );
        settings.mSkyVisibility = std::clamp( settings.mSkyVisibility, 0.0f, 1.0f );
        SanitizeExposure( settings.mExposure );
    }

    auto SerializePostProcessVolume( const PostProcessVolumeSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Enabled"] = settings.mEnabled;
        node["Unbound"] = settings.mUnbound;
        node["Priority"] = settings.mPriority;
        node["BlendDistance"] = settings.mBlendDistance;
        node["BlendWeight"] = settings.mBlendWeight;
        node["SkyVisibility"] = settings.mSkyVisibility;
        node["OverrideExposure"] = settings.mOverrideExposure;
        node["Exposure"] = SerializeExposure( settings.mExposure );
        for ( core::u32 axis{}; axis < 3; ++axis ) {
            node["HalfExtent"].push_back( settings.mHalfExtent[axis] );
        }
        return node;
    }

    auto DeserializePostProcessVolume( const YAML::Node &node ) -> PostProcessVolumeSettings {
        PostProcessVolumeSettings settings{};
        if ( !node ) {
            return settings;
        }
        settings.mEnabled = node["Enabled"].as<bool>( true );
        settings.mUnbound = node["Unbound"].as<bool>( false );
        settings.mPriority = node["Priority"].as<core::i32>( 0 );
        settings.mBlendDistance = node["BlendDistance"].as<core::f32>( 0.0f );
        settings.mBlendWeight = node["BlendWeight"].as<core::f32>( 1.0f );
        settings.mSkyVisibility = node["SkyVisibility"].as<core::f32>( 1.0f );
        settings.mOverrideExposure = node["OverrideExposure"].as<bool>( false );
        if ( node["Exposure"] ) {
            settings.mExposure = DeserializeExposure( node["Exposure"] );
        }
        if ( const auto halfExtent{ node["HalfExtent"] } ) {
            if ( !halfExtent.IsSequence() || halfExtent.size() != 3 ) {
                MKT_THROW_INVALID_ARGUMENT( "Post-process volume half extents need three values." );
            }
            for ( core::u32 axis{}; axis < 3; ++axis ) {
                settings.mHalfExtent[axis] = halfExtent[axis].as<core::f32>();
            }
        }
        SanitizePostProcessVolume( settings );
        return settings;
    }

    auto GetPostProcessVolumeWeight( const PostProcessVolumeSettings &settings, const core::float4x4 &world,
        const core::float3 &position, bool requireContainment ) -> core::f32 {
        if ( !settings.mEnabled || settings.mBlendWeight == 0.0f ) {
            return 0.0f;
        }
        if ( settings.mUnbound ) {
            return settings.mBlendWeight;
        }
        if ( glm::abs( glm::determinant( core::float3x3{ world } ) ) < 1e-8f ) {
            return 0.0f;// An entity can temporarily have zero scale in the editor.
        }
        const core::float3 local{ glm::inverse( world ) * core::float4{ position, 1.0f } };
        const auto closest{ glm::clamp( local, -settings.mHalfExtent, settings.mHalfExtent ) };
        const bool inside{ glm::all( glm::lessThanEqual( glm::abs( local ), settings.mHalfExtent ) ) };
        if ( inside ) {
            return settings.mBlendWeight;
        }
        if ( requireContainment || settings.mBlendDistance == 0.0f ) {
            return 0.0f;
        }
        const core::float3 nearest{ world * core::float4{ closest, 1.0f } };
        return settings.mBlendWeight * std::clamp( 1.0f - glm::length( position - nearest ) / settings.mBlendDistance, 0.0f, 1.0f );
    }

    auto CollectPostProcessVolumes( const World *scene, const Camera *camera,
        eastl::vector<PostProcessVolumeContribution> &volumes,
        eastl::optional<material::PostProcessStage> stage ) -> void {
        volumes.clear();
        if ( !scene || !camera ) {
            return;
        }
        for ( const auto [entity, tag, transform, component]:
            scene->GetRegistry().view<TagComponent, TransformComponent, PostProcessVolumeComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }
            const auto weight{ GetPostProcessVolumeWeight( component.GetSettings(), transform.GetWorldTransform(), camera->GetPosition() ) };
            if ( weight == 0.0f ) {
                continue;
            }
            auto material{ component.GetMaterial() };
            if ( component.GetSceneMaterialEntityID() != 0 ) {
                const auto *owner{ scene->FindByID( component.GetSceneMaterialEntityID() ) };
                material = owner && owner->HasComponent<PostProcessMaterialComponent>() ? owner->GetComponent<PostProcessMaterialComponent>().GetMaterial() : material::MaterialHandle{};
            }
            const auto *post{ dynamic_cast<const material::PostProcessMaterial *>( material.GetPtr() ) };
            if ( post && ( !stage || post->GetStage() == *stage ) ) {
                volumes.push_back( PostProcessVolumeContribution{
                    .mMaterial = material,
                    .mEntityID = tag.GetGuid(),
                    .mPriority = component.GetSettings().mPriority,
                    .mWeight = weight,
                } );
            }
        }
        std::sort( volumes.begin(), volumes.end(), []( const auto &left, const auto &right ) {
            return left.mPriority != right.mPriority ? left.mPriority > right.mPriority : left.mEntityID < right.mEntityID;
        } );
        core::f32 remaining{ 1.0f };
        for ( auto &volume: volumes ) {
            const auto coverage{ volume.mWeight };
            volume.mWeight *= remaining;
            remaining *= 1.0f - coverage;
        }
    }

    auto GetPostProcessVolumes( const World *scene, const Camera *camera,
        eastl::optional<material::PostProcessStage> stage ) -> eastl::vector<PostProcessVolumeContribution> {
        eastl::vector<PostProcessVolumeContribution> volumes{};
        CollectPostProcessVolumes( scene, camera, volumes, stage );
        return volumes;
    }

    auto GetViewExposure( const World *scene, const Camera *camera ) -> ExposureSettings {
        auto settings{ camera ? camera->GetExposureSettings() : MakePreviewExposure() };

        // A fixed exposure stays fixed.
        if ( settings.mMode == ExposureMode::eManual ) {
            return settings;
        }

        const PostProcessVolumeComponent *selected{};
        core::i32 priority{ std::numeric_limits<core::i32>::min() };
        core::u64 ownerID{ std::numeric_limits<core::u64>::max() };
        if ( scene ) {
            for ( const auto [entity, tag, transform, volume]:
                scene->GetRegistry().view<TagComponent, TransformComponent, PostProcessVolumeComponent>().each() ) {
                const auto &candidate{ volume.GetSettings() };
                if ( !tag.IsActive() || !candidate.mEnabled ) {
                    continue;
                }
                if ( settings.mScope == ExposureScope::eLocalZone && ( tag.GetGuid() != settings.mVolumeEntityID || candidate.mUnbound ) ) {
                    continue;
                }
                if ( settings.mScope != ExposureScope::eLocalZone && !candidate.mOverrideExposure ) {
                    continue;
                }
                if ( settings.mScope == ExposureScope::eGlobalLevel && !candidate.mUnbound ) {
                    continue;
                }
                if ( GetPostProcessVolumeWeight( candidate, transform.GetWorldTransform(), camera->GetPosition(), true ) == 0.0f ) {
                    continue;
                }
                if ( candidate.mPriority > priority || ( candidate.mPriority == priority && tag.GetGuid() < ownerID ) ) {
                    selected = &volume;
                    priority = candidate.mPriority;
                    ownerID = tag.GetGuid();
                }
            }
        }
        if ( settings.mScope == ExposureScope::eLocalZone && !selected ) {
            settings.mMode = ExposureMode::eManual;
        }
        if ( selected && selected->GetSettings().mOverrideExposure ) {
            const auto scope{ settings.mScope };
            const auto volumeID{ settings.mVolumeEntityID };
            settings = selected->GetSettings().mExposure;
            settings.mScope = scope;
            settings.mVolumeEntityID = volumeID;
        }
        return settings;
    }

}// namespace mikoto::scene
