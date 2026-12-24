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

#ifndef MIKOTO_SCENE_COMPONENTS_UI_DOCUMENT_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_UI_DOCUMENT_COMPONENT_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** Where a UI document shows. */
    enum class UiDocumentSpace : core::u8 {
        eScreen, /**< over the game's view */
        eWorld, /**< on a panel at the actor, facing its +Z, like a world-space canvas */
    };

    /** A world panel's default size in metres and in pixels ( its layout's resolution ). */
    inline constexpr core::float2 kUiPanelDefaultSize{ 1.6f, 0.9f };
    inline constexpr core::uint2 kUiPanelDefaultResolution{ 1280, 720 };
    inline constexpr core::u32 kUiPanelMaxResolution{ 4096 };

    /**
     * An HTML/CSS-like interface ( an RmlUi document, .rml with .rcss styles ) shown while the
     * world is: a HUD or a menu over the screen, or a panel in the world. Only data: the Ui
     * module's document system opens and closes the document, and scripts reach it through the
     * actor ( UiDocument ). Unity's UI Document, Unreal's Widget component.
     */
    struct UiDocumentComponent {
        eastl::string mPath{}; /**< the .rml file, relative to the project */
        core::i32 mOrder{};   /**< higher shows over lower, among this world's screen documents */
        bool mVisible{ true };

        UiDocumentSpace mSpace{ UiDocumentSpace::eScreen };
        core::float2 mWorldSize{ kUiPanelDefaultSize };       /**< world panels: metres */
        core::uint2 mResolution{ kUiPanelDefaultResolution }; /**< world panels: pixels */
        bool mInteractive{ true };                            /**< world panels: the pointer clicks them */
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_UI_DOCUMENT_COMPONENT_HH
