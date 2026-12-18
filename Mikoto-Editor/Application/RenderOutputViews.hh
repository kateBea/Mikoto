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

#ifndef MIKOTO_EDITOR_APPLICATION_RENDER_OUTPUT_VIEWS_HH
#define MIKOTO_EDITOR_APPLICATION_RENDER_OUTPUT_VIEWS_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Renderer/Core/SceneRenderer.hh>

namespace mikoto::editor {

    MKT_NODISCARD auto GetRenderOutputLabel( const renderer::ISceneRenderer &renderer ) -> eastl::string;
    // Shared popup contents keep menu/combobox availability, IDs and actions identical.
    auto DrawRenderOutputChoices( renderer::ISceneRenderer &renderer, renderer::rhi::TextureHandle &composition ) -> void;

    /** @brief The colour legend of the active output view, for views that tint the image ( Shadow path ); draws nothing otherwise. */
    auto DrawRenderOutputLegend( const renderer::ISceneRenderer &renderer ) -> void;

    /** @brief Every output view by the name agents use: the menu's English label, with its group for repeated ones. */
    MKT_NODISCARD auto GetRenderOutputNames() -> eastl::vector<eastl::string>;

    /** @brief Shows the named output view, as the menu does; false for an unknown name. */
    MKT_NODISCARD auto SetRenderOutput( renderer::ISceneRenderer &renderer, renderer::rhi::TextureHandle &composition, eastl::string_view name ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_RENDER_OUTPUT_VIEWS_HH
