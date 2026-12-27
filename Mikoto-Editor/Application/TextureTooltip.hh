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


#ifndef MIKOTO_EDITOR_APPLICATION_TEXTURE_TOOLTIP_HH
#define MIKOTO_EDITOR_APPLICATION_TEXTURE_TOOLTIP_HH

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {

    /** A table of a texture's size, format, mips and memory. */
    auto DrawTextureProperties( const renderer::rhi::ITexture &texture ) -> void;

    /** While the mouse rests on the last item: the texture enlarged, with its properties; without one, how to load it. */
    auto ShowTextureHoverTooltip( const renderer::rhi::TextureHandle &texture ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TEXTURE_TOOLTIP_HH
