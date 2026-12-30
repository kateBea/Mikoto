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

#ifndef MIKOTO_EDITOR_UI_DOCUMENT_INSPECTOR_HH
#define MIKOTO_EDITOR_UI_DOCUMENT_INSPECTOR_HH

#include <filesystem>

#include <Scene/Components/UiDocumentComponent.hh>

namespace mikoto::scene {
    class World;
}// namespace mikoto::scene

namespace mikoto::editor {

    /** Content Browser rows of RML files drag this payload: the file's path. */
    inline constexpr const char *kUiDocumentDragPayload{ "CONTENT_BROWSER_UI_DOCUMENT" };
    inline constexpr const char *kUiDocumentExtension{ ".rml" };
    inline constexpr const char *kUiStyleSheetExtension{ ".rcss" };

    /** The Inspector section of a UI document: its file, how it shows, and tools to reload it and
     * inspect its elements. */
    class UiDocumentInspector final {
    public:
        /** Draws the section; true when the component changed. */
        static auto DrawUiDocument( scene::UiDocumentComponent &document, scene::World *world, core::u64 owner ) -> bool;

        /** Writes a starting document ( a panel with a title and a button ) and its style sheet,
         * the same name with .rcss, beside it. */
        static auto CreateDocument( const std::filesystem::path &path ) -> bool;
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_UI_DOCUMENT_INSPECTOR_HH
