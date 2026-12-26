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

#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeScene.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeWorld.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ProbeVolumeComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;

    auto GetProbeVolumeDescription( const scene::ProbeVolumeComponent &volume, const float4x4 &transform ) -> ProbeVolumeDescription {
        ProbeVolumeDescription description{
            .mSpacing = volume.mSpacing,
            .mLevels = volume.mLevels,
        };

        for ( i32 axis{}; axis < 3; ++axis ) {
            const float3 column{ transform[axis] };
            const f32 scale{ glm::length( column ) };
            description.mSize[axis] = volume.mSize[axis] * scale;

            if ( scale > 0.0f ) {
                description.mAxes[axis] = column / scale;
            }
        }

        description.mSize = glm::max( description.mSize, float3{ scene::kProbeVolumeMinSize } );
        description.mCorner = float3{ transform[3] } - description.mAxes * ( description.mSize * 0.5f );
        return description;
    }

    auto GetProbeVolumes( const scene::World &world ) -> eastl::vector<PlacedProbeVolume> {
        MKT_BEGIN_PROFILER();

        eastl::vector<PlacedProbeVolume> placed{};
        const auto *probes{ world.GetRenderState()->FindExtension<ProbeVolumeWorld>() };

        if ( !probes ) {
            return placed;
        }

        for ( const auto [entity, volume, transform, tag]:
            world.GetRegistry().view<scene::ProbeVolumeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto *found{ tag.IsActive() ? probes->Find( static_cast<u64>( tag.GetGuid() ) ) : nullptr };

            if ( !found ) {
                continue;
            }

            const auto description{ GetProbeVolumeDescription( volume, transform.GetWorldTransform() ) };
            placed.push_back( PlacedProbeVolume{
                .mShape = found->mBaked.GetShape( description, volume.mBlendDistance ),
                .mTextures = found->mTextures,
                .mCenter = description.ToWorld( description.mSize * 0.5f ),
                .mCubicMeters = description.mSize.x * description.mSize.y * description.mSize.z,
            } );
        }

        eastl::sort( placed.begin(), placed.end(), []( const PlacedProbeVolume &left, const PlacedProbeVolume &right ) {
            return left.mCubicMeters < right.mCubicMeters;
        } );
        return placed;
    }
}// namespace mikoto::renderer
