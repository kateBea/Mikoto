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


#ifndef MIKOTO_RENDERER_FORWARD_PIPELINE_HH
#define MIKOTO_RENDERER_FORWARD_PIPELINE_HH

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/WorldViewState.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    /**
     * Registers every pass of @p state's graph, in pipeline order for its key's mode,
     * and marks the images read outside the graph.
     */
    auto RegisterForwardPipeline( WorldViewState &state, const SceneRenderSettings &settings, rhi::IGpuDevice *device ) -> void;

    /** Sets which passes run once or only when woken; call after the graph is compiled. */
    auto ConfigureForwardExecutionPolicies( FrameGraph &graph ) -> void;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_PIPELINE_HH
