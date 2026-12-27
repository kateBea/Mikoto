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

#ifndef MIKOTO_LAYERS_EDITOR_CHROME_HH
#define MIKOTO_LAYERS_EDITOR_CHROME_HH

#include <Assets/TextureCook.hh>

#include <Layers/EditorContext.hh>

namespace mikoto::editor {
    /** The title bar, the dock space and the status bar. */
    class EditorChrome {
    public:
        explicit EditorChrome( EditorContext &context )
            : mContext{ context } {
        }

        auto InitTitleBar() -> void;

        /** Toggles one viewport inside the workspace without changing the saved dock layout. */
        auto ToggleViewportPresentation( ScreenPresentTarget target ) -> void;

        auto UpdateDockSpace() -> void;

        /** Draws message counts, the optional clock, background work, project status and version. */
        auto DrawStatusBar() -> void;

        /** Draws progress and its divider before the reserved project/version space; returns their width. */
        auto DrawBackgroundActivity( core::f32 trailingWidth ) -> core::f32;

        /** Draws a short hover preview or the full list in the scrollable task popup. */
        auto DrawBackgroundActivityDetails( bool expanded ) -> void;

        /** Rebuilds the default dock arrangement and restores its visible panels. */
        auto ResetPanelLayout() -> void;

        auto DrawTitleBarIcon() -> void;

        auto DrawTitleBarControls() -> void;

        auto DrawUtilityBar() -> void;

    private:
        EditorContext &mContext;
        double mNextTitleBarRefresh{};
        // Status-bar text is refreshed once per UTC second.
        core::i64 mStatusClockSecond{ -1 };
        eastl::string mStatusClockText{};
        eastl::vector<asset::TextureCompressionProgress> mStatusCompressionProgress{};
        asset::AssetLoadingProgress mStatusLoadingProgress{};
        eastl::vector<BackgroundTaskStatus> mStatusTasks{};
        eastl::vector<asset::ModelImportStatus> mStatusImports{};
        eastl::vector<scene::ModelExpansion> mStatusExpansions{};
        core::f64 mStatusShaderStart{ -1.0 }; // ImGui time; negative while no shaders that trace are being built
        // Poll worker snapshots at a bounded rate; rendering the footer never waits for jobs.
        core::f64 mStatusWorkRefresh{};
        eastl::string mTitleBarText{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_CHROME_HH
