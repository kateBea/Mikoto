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

#ifndef MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_PROBE_BAKE_HH
#define MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_PROBE_BAKE_HH

// A baked reflection probe on disk: its prefiltered cube flattened into one BC6H KTX2 image, the
// atlas. Mip m is a row of six faces, +X to -Z, each in a square cell of max( size >> m, 4 ) texels,
// so no compressed 4 x 4 block holds two faces; the rows follow each other from the top. Shaders
// share the layout ( base/ReflectionProbeAtlas_Helpers.slang ).

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/Image.hh>
#include <Filesystem/Path.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::renderer {

    /** Where a baked probe's cube comes from, for the Inspector and the Stats panel. */
    enum class ReflectionProbeBakeState : core::u32 {
        eMissing,  /**< never baked: captured when its scene opens */
        eOutOfDate, /**< baked with another place, planes or resolution: captured as well */
        eBaking,
        eSaved,    /**< read from its file */
    };

    /** The file a bake writes, and the settings it stands for. */
    struct ReflectionProbeBakeFile {
        filesystem::Path mPath{};
        eastl::string mStamp{};
    };

    /** The atlas's size in texels for cube faces of @p size. */
    MKT_NODISCARD auto GetReflectionProbeAtlasSize( core::u32 size ) -> core::uint2;

    /** Compresses an atlas read back as RGBA16F texels and writes it; slow, for a worker thread.
     * @return Whether the file was written; failures are logged.
     */
    auto WriteReflectionProbeBake( const ReflectionProbeBakeFile &file, core::u32 size, eastl::span<const core::u16> texels ) -> bool;

    /** The atlas in @p file as a sampled-ready texture; empty when there is none with its stamp. */
    MKT_NODISCARD auto LoadReflectionProbeBake( const ReflectionProbeBakeFile &file, core::u32 size ) -> rhi::TextureHandle;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_REFLECTION_PROBES_REFLECTION_PROBE_BAKE_HH
