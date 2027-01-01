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

#ifndef MIKOTO_PANELS_UI_PREVIEW_PANEL_HH
#define MIKOTO_PANELS_UI_PREVIEW_PANEL_HH

#include <filesystem>

#include <EASTL/hash_set.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Application/EditorState.hh>
#include <Application/UiStyleSheet.hh>

#include <Panels/Panel.hh>

#include <Graphics/Modules/Gui/InterfacePicture.hh>

#include <Ui/UiInspection.hh>
#include <Ui/UiTypes.hh>

namespace mikoto::editor {

    /** What the Interface Preview panel is made with. */
    struct UiPreviewPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * A page of a game's interface ( .rml ) by itself, without the game: it can be used, looked into and given data. A
     * style sheet ( .rcss ) shows on the controls it is for, or on one of its pages. A double click in the Content Browser
     * opens it, and saving a file shows at once.
     */
    class UiPreviewPanel final : public Panel {
    public:
        explicit UiPreviewPanel( const UiPreviewPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~UiPreviewPanel() override = default;

    private:
        // [Internal types]
        enum class Backdrop : core::u8 {
            eScene,
            eDark,
            eLight,
            eCount
        };

        enum class Mode : core::u8 {
            eUse,
            eInspect,
            eCount
        };

        enum class Tab : core::u8 {
            eElements,
            eData,
            eProblems,
            eCount
        };

        /** Where the picture is on the desktop. */
        struct Place {
            ImVec2 mOrigin{};
            ImVec2 mSize{};
            core::f32 mScale{ 1.0f }; /**< the desktop's pixels per pixel of the interface */
        };

    private:
        // [Internal usage]
        auto Open( const filesystem::Path &file ) -> void;
        auto OpenDocument() -> void;
        auto CloseDocument() -> void;
        auto ShowPage( const eastl::optional<core::usize> &page ) -> void;
        auto ReadSheet() -> void;
        auto WatchSheet( core::f32 seconds ) -> void;

        auto DrawBar() -> void;
        auto DrawPageChoice( core::f32 width ) -> void;
        auto DrawScreenChoice( core::f32 width ) -> void;
        auto DrawBackdropChoice( core::f32 width ) -> void;

        auto DrawPicture( const ImVec2 &room ) -> void;
        auto DrawMessage( const Place &place, const eastl::string &text ) const -> void;
        auto DrawStatus() const -> void;

        auto Use( const Place &place, bool isHovered ) -> void;
        auto Inspect( const Place &place, bool isHovered ) -> void;
        auto DrawElementBoxes( const Place &place ) const -> void;
        static auto DrawElementBox( const Place &place, Rml::Element &element, bool isPicked ) -> void;

        auto DrawSide( core::f32 height ) -> void;
        auto DrawElementsPage() -> void;
        auto DrawElements( const eastl::vector<ui::UiElementInfo> &elements ) -> void;
        auto DrawElementRow( const ui::UiElementInfo &element, bool hasChildren ) -> void;
        auto DrawStyles( const ui::UiElementInfo &element ) const -> void;
        auto DrawDataPage() -> void;
        auto DrawValue( ui::UiDataModel &model, const eastl::string &name, const Rml::Variant &value ) const -> void;
        auto DrawProblemsPage() const -> void;
        auto DrawSheetPage() -> void;
        auto DrawActions() -> void;
        auto DrawFileLink( const eastl::string &file, core::u32 line ) const -> void;

        auto AddToScene() const -> void;

        MKT_NODISCARD auto GetDocument() const -> ui::UiDocument *;
        MKT_NODISCARD auto GetScreenSize() const -> core::uint2;
        MKT_NODISCARD auto MakeTitle() const -> eastl::string;

        /** Of a style sheet, on a page made for it: there are no elements of anyone to look into. */
        MKT_NODISCARD auto ShowsControls() const -> bool;

    private:
        EditorState *mState{};
        graphics::InterfacePicture mPicture{};

        // The file, and for a style sheet what it shows on: one of its pages, or all controls.
        filesystem::Path mFile{};
        bool mIsSheet{};
        UiStyleSheet mSheet{};
        UiControlPage mControls{};
        eastl::vector<filesystem::Path> mPages{};
        eastl::optional<core::usize> mPage{};
        std::filesystem::file_time_type mSheetTime{};
        core::f32 mSecondsToWatch{};

        ui::UiDocumentId mDocument{ ui::kNoUiDocument };

        // How it is shown.
        core::usize mScreen{};
        Backdrop mBackdrop{ Backdrop::eScene };
        Mode mMode{ Mode::eUse };
        Tab mTab{ Tab::eElements };

        // Elements, by UiElementInfo::mPath.
        eastl::string mPicked{};
        eastl::string mPointedAt{}; /**< in the list */
        eastl::hash_set<eastl::string> mClosed{};
        bool mScrollsToPicked{}; /**< in the list, after a click on the picture */

        eastl::string mClicked{}; /**< the id of what was clicked last */
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_UI_PREVIEW_PANEL_HH
