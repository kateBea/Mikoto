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

#ifndef MIKOTO_EDITOR_APPLICATION_DENOISER_WIDGETS_HH
#define MIKOTO_EDITOR_APPLICATION_DENOISER_WIDGETS_HH

#include <imgui.h>

#include <EASTL/string.h>

#include <Core/Core.hh>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {
    /** The Denoising section of the renderer panel. @return True if a setting changed. */
    MKT_NODISCARD auto DrawDenoiserSettings( const renderer::ISceneRenderer &renderer, renderer::SceneRenderSettings &settings ) -> bool;

    /** A dropdown for what the denoiser is compared with. @return True if it changed. */
    MKT_NODISCARD auto DrawDenoiserComparisonChoice( renderer::DenoiserSettings &denoiser ) -> bool;

    /**
     * The line between two compared pictures over a view's image, to drag from side to side.
     * @return Whether the mouse is on it, so the view leaves the click alone.
     */
    MKT_NODISCARD auto DrawDenoiserComparisonLine( renderer::ISceneRenderer &renderer, const ImVec2 &minimum, const ImVec2 &maximum ) -> bool;

    MKT_NODISCARD auto GetDenoiserName( renderer::DenoiserBackend backend ) -> eastl::string;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_DENOISER_WIDGETS_HH
