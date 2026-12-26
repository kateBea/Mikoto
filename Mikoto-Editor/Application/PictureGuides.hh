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

#ifndef MIKOTO_EDITOR_APPLICATION_PICTURE_GUIDES_HH
#define MIKOTO_EDITOR_APPLICATION_PICTURE_GUIDES_HH

#include <imgui.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** Lines and bars over a camera's picture that help to compose it. They are never part of it. */
    struct PictureGuides {
        /** Three by three fields. */
        bool mThirds{};
        /** What every screen shows, and where text is safe. */
        bool mSafeArea{};
        /** Width over height that black bars cut the picture to; 0 for none. */
        core::f32 mShape{};
    };

    auto DrawPictureGuides( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum, const PictureGuides &guides ) -> void;

    /** A button for them at the cursor, with a menu. */
    auto DrawPictureGuidesButton( PictureGuides &guides ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PICTURE_GUIDES_HH
