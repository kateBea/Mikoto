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

#ifndef MIKOTO_EDITOR_APPLICATION_TEXTURE_SLOT_HH
#define MIKOTO_EDITOR_APPLICATION_TEXTURE_SLOT_HH

#include <EASTL/string_view.h>

#include <imgui.h>

#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Renderer/Rhi/Texture.hh>

namespace mikoto::editor {

    /** A texture that something uses, as DrawTextureSlot shows it. */
    struct TextureSlot {
        eastl::string_view mName{}; /**< on the left; empty where it already stands there */
        renderer::rhi::TextureHandle mTexture{};
        filesystem::Path mPath{};
        ImVec2 mSize{ 56.0f, 56.0f };
        core::cstr mPatterns{ "png,jpg,jpeg,tga,bmp,hdr,exr,ktx2" }; /**< what the file dialog shows */
        bool mCanBeRemoved{ true };

        // It can be switched off and keep its texture.
        bool mCanBeSwitched{};
        bool mIsUsed{ true };
    };

    /** What was done to a slot in this frame. */
    struct TextureSlotEdit {
        filesystem::Path mPicked{}; /**< a file from the dialog or the Content Browser */
        bool mIsRemoved{};
        bool mIsSwitched{};
    };

    /**
     * A texture as a picture at the right end of a row, to click or to drop one on, with its name and its file on the left.
     * Resting the mouse on it shows it enlarged. The cross in its corner takes it away, and the right mouse button has the rest.
     */
    MKT_NODISCARD auto DrawTextureSlot( const TextureSlot &slot ) -> TextureSlotEdit;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_TEXTURE_SLOT_HH
