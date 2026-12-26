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


#ifndef MIKOTO_PANELS_SHADER_PANEL_HH
#define MIKOTO_PANELS_SHADER_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Application/ShaderPreview.hh>
#include <Application/ShaderProperties.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <ImGui/TextEditor.hh>

#include <Material/ScreenEffect.hh>

#include <Panels/Panel.hh>

#include <Renderer/UserShaders/UserShader.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Shader panel is made with. */
    struct ShaderPanelCreateInfo {
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The project's shaders: what each declares, what is wrong with it, its text, and what it shows. */
    class ShaderPanel final : public Panel {
    public:
        explicit ShaderPanel( const ShaderPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal usage]

        // The project's shader files, looked for again every few seconds.
        auto FindFiles() -> void;
        auto Open( const filesystem::Path &path ) -> void;

        auto DrawFiles() -> void;
        auto DrawFile( const filesystem::Path &path ) -> void;
        auto DrawShader( core::f32 timeStep ) -> void;
        auto DrawTitle() -> void;
        auto DrawErrors() -> void;
        auto DrawDeclarations() -> void;
        auto DrawSource() -> void;
        auto DrawPreview( core::f32 timeStep ) -> void;
        auto DrawPreviewSettings() -> void;

        // After a compilation: what the preview can show, and the lines with errors.
        auto RefreshShader() -> void;

    private:
        EditorState *mState{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::vector<filesystem::Path> mFiles{};
        core::f64 mLastSearch{ -1.0e6 };
        ImGuiTextFilter mFilter{};

        // The shader that is shown.
        filesystem::Path mPath{};
        renderer::UserShaderHandle mShader{};
        core::u32 mRevision{};
        eastl::string mError{};

        imgui::TextEditor mSource{};
        eastl::string mSourceText{};

        // The values the preview runs it with. They are not saved.
        material::ScreenEffectSettings mValues{};
        ShaderPreviewSettings mPreviewSettings{};
        eastl::unique_ptr<ShaderPreview> mPreview{};
        bool mIsPaused{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_SHADER_PANEL_HH
