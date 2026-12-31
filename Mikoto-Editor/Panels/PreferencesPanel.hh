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

#ifndef MIKOTO_PANELS_PREFERENCES_PANEL_HH
#define MIKOTO_PANELS_PREFERENCES_PANEL_HH

#include <imgui.h>

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Platform/Utility.hh>

#include <Renderer/Rhi/Types.hh>

#include <Text/LocalizationService.hh>

#include <Application/CacheSettings.hh>
#include <Application/EditorState.hh>
#include <Application/InputActionsEditor.hh>
#include <Application/TagsAndLayersEditor.hh>
#include <Application/ThemeEditor.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::platform {
    class ActionManager;
}

namespace mikoto::editor {
    class EditorCameraPanel;
    class EditorMcp;
    class SettingsForm;
    class ViewportPanel;

    /** What the Preferences panel is made with. */
    struct PreferencesPanelCreateInfo {
        EditorState *mState{};
        EditorMcp *mMcp{};
        ViewportPanel *mViewportPanel{};
        EditorCameraPanel *mCameraPanel{};
        const platform::ActionManager *mActions{};
        eastl::function<void()> mOpenRenderer{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * The editor's preferences and the project's settings, on pages that one search goes through. The preferences are
     * written to their file as they change, whether here, in the viewport's toolbars or in the script editor.
     */
    class PreferencesPanel final : public Panel {
    public:
        explicit PreferencesPanel( const PreferencesPanelCreateInfo &info );

        /** Gives the interface the font, theme and sizes that were chosen. Call it between frames. */
        auto ApplyPending() -> void;

        /** Writes the preferences, if they aren't as in the file. */
        auto SaveChanges() -> void;

        auto OpenPlatformSettings() -> void;
        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal types]

        /** The pages, in the order of the list. */
        enum class PageName : core::u8 {
            // The editor.
            eAppearance,
            eToolbars,
            eViewport,
            eRendering,
            eShortcuts,
            eScriptEditor,
            eAssistant,
            eStorage,

            // The project.
            eRenderer,
            eTextures,
            ePhysics,
            eInput,
            eTagsAndLayers,
            eScripts,
            ePlatform,

            eCount,
        };

        struct Page {
            core::cstr mName{};
            core::cstr mAbout{};
            core::cstr mIcon{};
            bool mIsProject{};
            void ( PreferencesPanel::*mDraw )( SettingsForm &form ){};
        };

        /** A button of the main toolbar, and its key in the preferences file. */
        struct ToolbarButton {
            core::cstr mKey{};
            core::cstr mNameKey{};
            core::cstr mIcon{};
            bool EditorState::ToolbarSettings::*mIsShown{};
        };

    private:
        // [Internal constants]
        static const eastl::array<Page, static_cast<core::usize>( PageName::eCount )> kPages;
        static const eastl::array<ToolbarButton, 10> kToolbarButtons;

        static constexpr core::cstr kDefaultTheme{ "Mikoto" };
        static constexpr core::cstr kDefaultConsoleFontFamily{ "JetBrains Mono" };
        static constexpr core::f32 kDefaultTextScale{ 0.98f };
        static constexpr core::f32 kDefaultConsoleTextScale{ 0.95f };
        static constexpr core::f32 kDefaultTooltipDelay{ 0.4f };
        static constexpr bool kDefaultConsoleUseEditorFont{ false };
        static constexpr bool kDefaultCompactSpacing{ true };

    private:
        // [Internal usage]

        // The window.
        auto DrawTopStrip() -> void;
        auto DrawPageList() -> void;
        auto DrawPageChoice() -> void;
        auto DrawPage() -> void;
        auto DrawFooter() -> void;
        auto ResetPage( const Page &page ) -> void;
        auto ResetAll() -> void;

        MKT_NODISCARD auto IsWide() const -> bool;
        MKT_NODISCARD auto CanUndo() const -> bool;
        MKT_NODISCARD auto HasCustomValues( const Page &page ) -> bool;

        // The pages.
        auto DrawAppearance( SettingsForm &form ) -> void;
        auto DrawToolbars( SettingsForm &form ) -> void;
        auto DrawViewport( SettingsForm &form ) -> void;
        auto DrawRendering( SettingsForm &form ) -> void;
        auto DrawShortcuts( SettingsForm &form ) -> void;
        auto DrawScriptEditor( SettingsForm &form ) -> void;
        auto DrawAssistant( SettingsForm &form ) -> void;
        auto DrawStorage( SettingsForm &form ) -> void;
        auto DrawRenderer( SettingsForm &form ) -> void;
        auto DrawTextures( SettingsForm &form ) -> void;
        auto DrawPhysics( SettingsForm &form ) -> void;
        auto DrawInput( SettingsForm &form ) -> void;
        auto DrawTagsAndLayers( SettingsForm &form ) -> void;
        auto DrawScripts( SettingsForm &form ) -> void;
        auto DrawPlatform( SettingsForm &form ) -> void;

        // Parts of the pages.
        auto DrawProjectApi( SettingsForm &form ) -> void;
        auto LoadSystemFonts() -> void;
        auto DrawTextSample() const -> void;
        auto DrawServer() -> void;

        /** The language of app-config.toml. */
        MKT_NODISCARD static auto GetStandardLanguage() -> text::ISOLanguage;

        MKT_NODISCARD static auto DrawLanguages() -> bool;
        MKT_NODISCARD auto DrawGraphicsApis( renderer::rhi::GraphicsAPI picked ) -> bool;

        /** Offers to start again while the editor doesn't run with @p wanted.
         * @returns Whether to do so now. */
        MKT_NODISCARD auto DrawApiRestart( SettingsForm &form, renderer::rhi::GraphicsAPI wanted ) -> bool;

        MKT_NODISCARD auto DrawFonts( core::usize &index ) -> bool;
        MKT_NODISCARD auto DrawAssistantTools() -> bool;
        MKT_NODISCARD auto DrawScriptEditors() -> bool;
        MKT_NODISCARD auto DrawToolbarButtons() -> bool;
        MKT_NODISCARD auto GetDefaultConsoleFontIndex() const -> core::usize;

        // The file. Its text is also what undo restores.
        auto Load() -> void;

        MKT_NODISCARD auto CaptureText() const -> eastl::string;
        MKT_NODISCARD auto ApplyText( eastl::string_view text ) -> bool;

    private:
        EditorState *mState{};
        EditorMcp *mMcp{};
        ViewportPanel *mViewportPanel{};
        EditorCameraPanel *mCameraPanel{};
        const platform::ActionManager *mActionManager{};
        eastl::function<void()> mOpenRenderer{};

        ImGuiStyle mOriginalStyle{};

        // The file, and what it holds.
        filesystem::Path mPath{};
        eastl::string mSavedText{};
        core::f64 mNextSave{};

        // Fonts to choose from: the bundled ones first.
        eastl::vector<platform::InstalledFontFamily> mFontChoices{};
        core::usize mBundledFontCount{};
        bool mSystemFontsLoaded{};
        ImGuiTextFilter mFontFilter{};

        // Chosen fonts, and the ones in use.
        core::usize mFontIndex{};
        core::usize mConsoleFontIndex{};
        eastl::optional<core::usize> mAppliedFontIndex{};
        eastl::optional<core::usize> mAppliedConsoleFontIndex{};
        core::f32 mTextScale{ kDefaultTextScale };
        core::f32 mConsoleTextScale{ kDefaultConsoleTextScale };
        bool mConsoleUseEditorFont{ kDefaultConsoleUseEditorFont };

        // The theme by name; none by that name shows the default one.
        eastl::string mTheme{ kDefaultTheme };
        eastl::unique_ptr<ThemeEditor> mThemes{};

        core::f32 mTooltipDelay{ kDefaultTooltipDelay };
        bool mCompact{ kDefaultCompactSpacing };

        bool mVsync{ true };
        eastl::string mGraphicsApi{}; /**< as app-config.toml names it; empty for the one in that file */
        bool mPerformanceOverlay{};
        bool mUtilityOverlay{ true };
        bool mIsPending{ true };

        InputActionsEditor mInputActions{};
        TagsAndLayersEditor mTagsAndLayers{};
        CacheSettings mCache{};

        // The window.
        PageName mPage{};
        core::usize mPlatformPreview{};
        eastl::string mProblem{};
        ImGuiTextFilter mSearch{};

        // The project keeps the renderer's settings, so they are steps of their own.
        UndoGestureTracker<eastl::string> mUndoGesture{};
        UndoGestureTracker<eastl::string> mProjectUndoGesture{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_PREFERENCES_PANEL_HH
