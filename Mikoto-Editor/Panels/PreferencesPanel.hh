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

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Platform/Utility.hh>
#include <Platform/ActionManager.hh>

#include <Application/CacheSettings.hh>
#include <Application/InputActionsEditor.hh>
#include <Application/TagsAndLayersEditor.hh>
#include <Application/ThemeEditor.hh>
#include <Application/UndoGestureTracker.hh>

#include <Panels/Panel.hh>

namespace mikoto::platform {
    class ActionManager;
}

namespace mikoto::editor {
    struct EditorState;
    class ViewportPanel;
    class SettingsPanel;
    class EditorMcp;

    /** What the Preferences panel is made with. */
    struct PreferencesPanelCreateInfo {
        EditorState* mState{};
        EditorMcp* mMcp{};
        ViewportPanel* mViewportPanel{};
        SettingsPanel* mCameraPanel{};
        const platform::ActionManager* mActions{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The editor's preferences and the project's settings. */
    class PreferencesPanel final : public Panel {
    public:
        explicit PreferencesPanel( const PreferencesPanelCreateInfo& info );

        auto ApplyPending() -> void;
        auto OpenPlatformSettings() -> void;
        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal constants]
        static constexpr core::i32 kPlatformCategory{ 5 };
        static constexpr core::i32 kAssistantCategory{ 6 };
        static constexpr core::i32 kCacheCategory{ 7 };

        static constexpr core::cstr kDefaultTheme{ "Mikoto" };

        // Defaults of the text settings.
        static constexpr core::f32 kDefaultTextScale{ 0.98f };
        static constexpr core::cstr kDefaultConsoleFontFamily{ "JetBrains Mono" };
        static constexpr core::f32 kDefaultConsoleTextScale{ 0.95f };
        static constexpr bool kDefaultConsoleUseEditorFont{ false };
        static constexpr bool kDefaultCompactSpacing{ true };

    private:
        // [Internal usage]
        auto Load() -> void;
        auto Save() -> void;

        auto LoadSystemFonts() -> void;
        auto DrawShortcuts() const -> void;
        auto DrawPlatformSettings() -> void;
        auto ApplyText( eastl::string_view text ) -> bool;
        auto DrawFontSelector( core::usize &index, const char *labelKey ) -> bool;

        // The preferences as TOML text: what Save writes, Load reads and undo restores.
        MKT_NODISCARD auto CaptureText() const -> eastl::string;
        MKT_NODISCARD auto DrawAssistantSettings() -> bool;
        MKT_NODISCARD auto GetDefaultConsoleFontIndex() const -> core::usize;

    private:
        EditorState* mState{};
        EditorMcp* mMcp{};
        ViewportPanel* mViewportPanel{};
        SettingsPanel* mCameraPanel{};
        const platform::ActionManager* mActionManager{};

        ImGuiStyle mOriginalStyle{};
        filesystem::Path mPath{};

        // Fonts to choose from: the bundled ones first.
        eastl::vector<platform::InstalledFontFamily> mFontChoices{};
        core::usize mBundledFontCount{};
        bool mSystemFontsLoaded{};

        // Chosen fonts, and the ones in use.
        core::usize mFontIndex{};
        core::usize mConsoleFontIndex{};
        eastl::optional<core::usize> mAppliedConsoleFontIndex{};
        core::f32 mConsoleTextScale{ kDefaultConsoleTextScale };
        bool mConsoleUseEditorFont{ kDefaultConsoleUseEditorFont };
        eastl::optional<core::usize> mAppliedFontIndex{};

        ImGuiTextFilter mFontFilter{};

        // The theme by name; none by that name shows the default one.
        eastl::string mTheme{ kDefaultTheme };
        eastl::unique_ptr<ThemeEditor> mThemes{};

        core::f32 mTextScale{ kDefaultTextScale };
        core::f32 mTooltipDelay{ 0.4f };
        bool mCompact{ kDefaultCompactSpacing };

        bool mVsync{ true };
        bool mPerformanceOverlay{};
        bool mUtilityOverlay{ true };

        bool mPending{ true };
        bool mDirty{};
        UndoGestureTracker<eastl::string> mUndoGesture{};
        InputActionsEditor mInputActions{};
        TagsAndLayersEditor mTagsAndLayers{};
        CacheSettings mCache{};

        core::i32 mCategory{};
        core::i32 mPlatformPreview{};
        eastl::string mStatus{};
        ImGuiTextFilter mSearchFilter{};
    };
}

#endif// MIKOTO_PANELS_PREFERENCES_PANEL_HH
