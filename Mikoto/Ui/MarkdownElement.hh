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


#ifndef MIKOTO_UI_MARKDOWN_ELEMENT_HH
#define MIKOTO_UI_MARKDOWN_ELEMENT_HH

#include <chrono>
#include <filesystem>

#include <RmlUi/Core/Element.h>

#include <Core/Core.hh>

namespace mikoto::ui {

    /**
     * An element that shows a Markdown file:
     *
     *   <markdown src="../README.md"/>   beside the document
     *   <markdown src="/README.md"/>     in the project's folder
     *
     * README.es.md beside it stands in for it while the interface is Spanish, and so on ( FindTranslation ). It shows the
     * file again when that changes. A click on a link shows its address, another one opens the browser.
     */
    class MarkdownElement final : public Rml::Element {
    public:
        explicit MarkdownElement( const Rml::String &tag );

        /** Makes the tag known to RmlUi, once it is initialized. */
        static auto Register() -> void;

    protected:
        auto OnUpdate() -> void override;
        auto OnAttributeChange( const Rml::ElementAttributes &attributes ) -> void override;
        auto ProcessDefaultAction( Rml::Event &event ) -> void override;

    private:
        // [Internal usage]
        auto Load() -> void;
        MKT_NODISCARD auto FindFile() const -> std::filesystem::path;

    private:
        std::filesystem::path mFile{};
        std::filesystem::file_time_type mWriteTime{};
        std::chrono::steady_clock::time_point mLastLook{};
        bool mIsStale{ true };
    };
}// namespace mikoto::ui

#endif// MIKOTO_UI_MARKDOWN_ELEMENT_HH
