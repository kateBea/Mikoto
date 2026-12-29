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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_OPEN_PBR_TABLES_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_OPEN_PBR_TABLES_MODULE_HH

#include <EASTL/array.h>

#include <Material/OpenPbrTables.hh>

#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /** OpenPBR's tables on the GPU ( material::OpenPbrTable order ), for every shading path. */
    struct OpenPbrTablesInfo {
        /** R32F 1D ( as a row ), 2D and 3D textures; the fuzz LTC table is RGBA32F. */
        eastl::array<FGTextureHandle, material::kOpenPbrTableCount> mTables{};
        FGSamplerHandle mSampler{}; /**< linear, clamped: the tables' axes end at their edge texels' centres */
        FGBufferHandle mSource{};
        FGPipelineHandle mPipeline{};
    };

    /**
     * Puts OpenPBR's energy and fuzz tables ( material::LoadOpenPbrTables ) on the GPU once per
     * graph: one buffer of floats, unpacked into textures by OpenPbrTables_Comp.slang.
     * Shared by raster, the path tracer and thumbnails, like SheenModule. The data never
     * changes, so the unpacking runs once ( FGExecutionPolicy::eOnce ).
     */
    class OpenPbrTablesModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Lookup tables" };

        auto RegisterPasses( FrameGraph &graph ) -> void;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_OPEN_PBR_TABLES_MODULE_HH
