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


#include <glm/gtc/matrix_access.hpp>

#include <Renderer/VirtualGeometry/ViewScale.hh>

namespace mikoto::renderer {

    using namespace core;

    // A projection looks from the point it can't divide by or, without perspective, the way it looks.
    static auto GetEye( const float4x4 &viewProjection ) -> float4 {
        const bool hasPerspective{ viewProjection[0].w != 0.0f || viewProjection[1].w != 0.0f || viewProjection[2].w != 0.0f };
        const auto eye{ glm::inverse( glm::dmat4{ viewProjection } ) * glm::dvec4{ 0.0, 0.0, 1.0, 0.0 } };
        return hasPerspective ? float4{ float3{ glm::dvec3{ eye } / eye.w }, 1.0f } : float4{ float3{ glm::normalize( glm::dvec3{ eye } ) }, 0.0f };
    }

    auto GetViewScale( const GeometryCullView &view ) -> ViewScale {
        const float3 right{ glm::row( view.mViewProjection, 0 ) };
        const float3 up{ glm::row( view.mViewProjection, 1 ) };
        return ViewScale{
            .mEye = GetEye( view.mViewProjection ),
            .mPixelScale = glm::max( glm::length( right ) * static_cast<f32>( view.mWidth ), glm::length( up ) * static_cast<f32>( view.mHeight ) ) * 0.5f,
        };
    }
}// namespace mikoto::renderer
