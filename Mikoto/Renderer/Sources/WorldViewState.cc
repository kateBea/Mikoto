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

#include <EASTL/memory.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/WorldViewState.hh>

#include <Scene/Camera.hh>

#include <Renderer/Core/WorldRenderState.hh>

namespace mikoto::renderer {

    auto GetDenoiserInputSize( const RenderGraphKey &key ) -> core::uint2 {
        return key.mHalfResolutionIndirect ? GetIndirectDimensions( key.mTraceDimensions, true ) : key.mTraceDimensions;
    }

    WorldViewState::WorldViewState( const RenderGraphKey &key )
        : mKey{ key },
          mTargetResolution{ key.mResolution },
          mTraceDimensions{ key.mTraceDimensions } {
        if ( key.mPathTracing ) {
            mPathTracing = eastl::make_unique<PathTracingModule>( mTraceDimensions );
        }
        else if ( key.mRayTracingPipelines ) {
            mRayTracingPass = eastl::make_unique<RayTracingModule>( mTargetResolution );
        }
    }

    WorldViewState::~WorldViewState() = default;

    auto WorldViewState::SetWorldState( core::Ref<WorldRenderState> worldState ) -> void {
        mWorldState = eastl::move( worldState );
    }

    auto WorldViewState::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto WorldViewState::GetWorldState() const -> core::Ref<WorldRenderState> {
        return mWorldState;
    }

    auto WorldViewState::GetCamera() const -> const scene::Camera * {
        return mCamera;
    }

    auto WorldViewState::GetRenderResolution() const -> rhi::RenderResolution {
        return mTargetResolution;
    }
}// namespace mikoto::renderer
