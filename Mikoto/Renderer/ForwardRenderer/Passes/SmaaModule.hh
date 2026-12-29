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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SMAA_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SMAA_MODULE_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer {
    enum class DisplayEncoding : core::u32;

    // How much two neighbors have to differ for an edge, in display code. PQ spends its code on far
    // brighter pictures, so the same step takes about half of it.
    inline constexpr core::f32 kSmaaThreshold{ 0.1f };
    inline constexpr core::f32 kSmaaPqThreshold{ 0.05f };

    /** SMAA: smooths the edges of one finished picture by their shape ( base/Smaa_Helpers.slang ). */
    class SmaaModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Anti-aliasing" };

        explicit SmaaModule( rhi::RenderResolution resolution );

        /** After tone mapping, before anything that draws over the picture. Replaces GeomShadingModuleInfo::mTonemapColor. */
        auto RegisterPasses( FrameGraph &graph, DisplayEncoding encoding ) -> void;

    private:
        core::uint2 mSize{};

        FGTextureHandle mEdges{};
        FGTextureHandle mWeights{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SMAA_MODULE_HH
