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

#ifndef MIKOTO_EDITOR_APPLICATION_PREVIEW_IMAGE_HH
#define MIKOTO_EDITOR_APPLICATION_PREVIEW_IMAGE_HH

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {

    /**
     * Loads a picture for the editor's interface ( a project preview, the home screen's art ).
     *
     * It is uploaded as it is, the way the title bar's logo is, without mips or compression.
     *
     * @param name The texture's debug name.
     * @return The texture, or empty when the file is missing, unreadable or not RGBA8; a failure is logged.
     */
    MKT_NODISCARD auto LoadPreviewTexture( renderer::rhi::IGpuDevice *device, const filesystem::Path &path, core::cstr name ) -> renderer::rhi::TextureHandle;

    /**
     * Fills [min, max] with the picture, centred and cropped to the rectangle's aspect ratio;
     * a placeholder ( a landscape icon on the frame colour ) when there is none.
     * @param corners Which corners are round; all of them without a flag.
     */
    auto DrawPreviewImage( ImDrawList *drawList, ImVec2 min, ImVec2 max, const renderer::rhi::TextureHandle &texture, core::f32 rounding,
        ImDrawFlags corners = ImDrawFlags_None ) -> void;

    /** Darkens the lower part of a picture, so that text on it can be read. Fades out towards the top; the lower corners are round. */
    auto DrawPreviewShade( ImDrawList *drawList, ImVec2 min, ImVec2 max, ImU32 color, core::f32 rounding ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PREVIEW_IMAGE_HH
