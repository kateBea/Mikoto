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

#include <Application/AssetTemplates.hh>
#include <Application/ShaderFiles.hh>
#include <Application/ShaderPictures.hh>
#include <Application/ShaderPreview.hh>
#include <Application/ShaderProperties.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <ImGui/TextEditor.hh>

#include <Material/ScreenEffect.hh>

#include <Panels/Panel.hh>

#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Shader panel is made with. */
    struct ShaderPanelCreateInfo {
        EditorState *mState{};
        rhi::IGpuDevice *mDevice{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * The project's shaders, each with a picture of what it shows. The open one runs in the middle, with its text below or
     * instead, what is wrong with it between the two, and its parameters and functions beside them.
     */
    class ShaderPanel final : public Panel {
    public:
        explicit ShaderPanel( const ShaderPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal types]

        /** What fills the middle. */
        enum class View : core::u8 {
            ePicture,
            eBoth,
            eSource,
            eCount
        };

        /** How a shader is doing, in a few words. */
        struct Status {
            eastl::string mText{};
            ImVec4 mTextColor{};
            ImVec4 mDotColor{};
        };

    private:
        // [Internal usage]

        auto Open( const filesystem::Path &path ) -> void;

        // Once a frame: the text and the errors of the open shader, and after a compilation what it can show.
        auto RefreshShader() -> void;

        auto CreateShader( NewAssetType type ) -> void;
        auto ShowFunction( const eastl::string &name ) -> void;
        auto ShowProblem( const ShaderProblem &problem ) -> void;

        MKT_NODISCARD auto GetStatus() const -> Status;

        // The list.
        auto DrawFiles() -> void;
        auto DrawFile( const ShaderFile &file ) -> void;
        auto DrawCreation() -> void;

        // The middle.
        auto DrawMiddle( core::f32 width, core::f32 timeStep ) -> void;
        auto DrawTitle() -> void;
        auto DrawPicture( const ImVec2 &size, core::f32 timeStep ) -> void;
        auto DrawProblems( core::f32 height ) -> void;
        MKT_NODISCARD auto GetProblemsHeight( core::f32 width ) const -> core::f32;

        // Over the picture.
        auto DrawTimeBar( const ImVec2 &corner ) -> void;
        auto DrawShownChoice() -> void;
        auto DrawDrawingBar( const ImVec2 &corner ) -> void;
        auto DrawNote( const ImVec2 &corner, const eastl::string &text ) const -> void;

        // The side.
        auto DrawSide( core::f32 height ) -> void;
        auto DrawParameters() -> void;
        auto DrawFunctions() -> void;
        auto DrawActions() -> void;

    private:
        EditorState *mState{};
        rhi::IGpuDevice *mDevice{};

        ShaderFiles mFiles{};
        filesystem::Path mPicturedFolder{};
        eastl::unique_ptr<ShaderPictures> mPictures{};
        ImGuiTextFilter mFilter{};
        eastl::string mNewName{};

        // The shader that is open.
        filesystem::Path mPath{};
        graphics::UserShaderHandle mShader{};
        core::u32 mRevision{};
        eastl::string mError{};
        eastl::vector<ShaderProblem> mProblems{};

        imgui::TextEditor mSource{};
        eastl::string mSourceText{};
        View mView{ View::ePicture };

        // The values the preview runs it with. They are not saved.
        material::ScreenEffectSettings mValues{};
        ShaderPreviewSettings mPreviewSettings{};
        eastl::unique_ptr<ShaderPreview> mPreview{};
        bool mIsPaused{};

        // Of the last frame, for the background under them and their place.
        core::f32 mTimeBarWidth{};
        core::f32 mDrawingBarWidth{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_SHADER_PANEL_HH
