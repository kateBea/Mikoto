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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SHADER_TOY_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SHADER_TOY_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/CommandContext.hh>

namespace mikoto::renderer {

    /** A test pass that fills a picture from a compute shader. */
    class ShaderToyModule {
    public:
        explicit ShaderToyModule( rhi::RenderResolution resolution );

    private:
        // [Internal usage]
        auto RegisterGradient( FrameGraph& graph ) -> void;

    private:
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

}// namespace mikoto

#endif//MIKOTO_RENDERER_FORWARD_RENDERER_SHADER_TOY_MODULE_HH
