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

#ifndef MIKOTO_PANELS_COMPILER_STATUS_PANEL_HH
#define MIKOTO_PANELS_COMPILER_STATUS_PANEL_HH

#include <EASTL/array.h>

#include <imgui.h>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;
    /** What the Compiler Status panel is made with. */
    struct CompilerStatusPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The project's script builds ( ScriptBuilder: C# and C++ ) and the shader compiler. */
    class CompilerStatusPanel final : public Panel {
    public:
        explicit CompilerStatusPanel( const CompilerStatusPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

        /** Runs the script builders; each frame, with a project open. */
        auto UpdateBuilds() -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kLanguageCount{ 3 };

    private:
        // [Internal usage]
        auto DrawBuilds() -> void;
        auto DrawShaders() -> void;
        auto DrawBuildToast() -> void;

    private:
        // Per language: the build count the toast last showed and when it hides.
        eastl::array<core::u64, kLanguageCount> mToastBuild{};
        eastl::array<double, kLanguageCount> mToastUntil{};

        EditorState* mState{};
        ImGuiTextFilter mFilter{};
    };
}

#endif// MIKOTO_PANELS_COMPILER_STATUS_PANEL_HH
