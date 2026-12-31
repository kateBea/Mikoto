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


#ifndef MIKOTO_EDITOR_APPLICATION_RENDERER_TOOLS_HH
#define MIKOTO_EDITOR_APPLICATION_RENDERER_TOOLS_HH

#include <Core/Core.hh>

#include <Assets/ExrImage.hh>

#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/Camera.hh>

namespace mikoto::editor {

    struct EditorState;

    /** The look of a view without a scene camera: what renderers showed before cameras carried one. */
    inline constexpr scene::CameraLook kDefaultViewLook{
        .mSkyboxBlur = 0.05f,
        .mClearFlags = scene::CameraClearFlags::eSkybox,
        .mClearColor = { 0.0f, 0.0f, 1.0f, 1.0f },
    };

    /** What the Game view needs, and those of guests: lines of physics, and pictures for the Assistant. */
    inline constexpr renderer::SceneRendererFlags kGameViewFlags{ renderer::SceneRendererFlagsBits::EnableDebugInfo |
                                                                  renderer::SceneRendererFlagsBits::EnableCaptures };

    /** Reads a renderer's settings, lets @p edit change them and applies the result. */
    template<typename Edit>
    auto EditRendererSettings( renderer::ISceneRenderer &renderer, Edit &&edit ) -> void {
        auto settings{ renderer.GetSettings() };
        edit( settings );
        renderer.ApplySettings( settings );
    }

    /** For small pictures of one thing: 1280 x 720, without anti-aliasing and ambient occlusion. */
    MKT_NODISCARD auto GetPreviewQuality() -> renderer::QualityDescription;

    /** Highlights the entity a dragged texture or material would land on; zero clears it. */
    auto SetHoverHighlight( renderer::ISceneRenderer &renderer, core::u32 id ) -> void;

    /** Selects the image GetFinalImage() returns from the next frame on. */
    auto SelectFinalImage( renderer::ISceneRenderer &renderer, renderer::FinalImageType type ) -> void;

    /** The renderer's picking, or one that never picks when it has none. */
    MKT_NODISCARD auto GetPicking( renderer::ISceneRenderer &renderer ) -> renderer::IScenePicking &;

    /** The renderer's diagnostics, or empty ones when it has none. */
    MKT_NODISCARD auto GetDiagnostics( const renderer::ISceneRenderer &renderer ) -> const renderer::ISceneDiagnostics &;

    /** The renderer's graph inspection, or an empty one when it has none. */
    MKT_NODISCARD auto GetGraphInspection( const renderer::ISceneRenderer &renderer ) -> const renderer::IGraphInspection &;

    /** The renderer that numbers are shown of: the Game view's while a game runs, or else the Scene view's, unless only
     * the other one is drawn. Null without any. */
    MKT_NODISCARD auto GetMeasuredRenderer( const EditorState &state ) -> const renderer::ISceneRenderer *;

    /** Adds a path-traced capture's AOVs to an EXR, in EXR's usual layer names: albedo,
     *  specular_albedo, normal, depth as Z and coverage as A. Nothing when it has none. */
    auto AddReferenceAovLayers( asset::ExrImage &exr, const renderer::ReferenceImage &image ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RENDERER_TOOLS_HH
