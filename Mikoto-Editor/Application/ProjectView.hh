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

#ifndef MIKOTO_APPLICATION_PROJECT_VIEW_HH
#define MIKOTO_APPLICATION_PROJECT_VIEW_HH

#include <EASTL/string.h>

#include <Application/ViewGrid.hh>

#include <Core/Core.hh>
#include <Core/YamlParser.hh>

#include <Graphics/Modules/Overlays/OutlineSet.hh>

namespace mikoto::project {
    class Project;
}

namespace mikoto::scene {
    class SceneCamera;
}

namespace mikoto::editor {

    /** How the Scene view draws what isn't in the scene. */
    struct SceneViewStyle {
        GridLook mGrid{};
        graphics::OutlineStyle mSelection{ .mColor = { 1.0f, 0.55f, 0.08f, 1.0f }, .mWidth = 3.0f };

        auto Sanitize() -> void;

        auto operator==( const SceneViewStyle &other ) const -> bool = default;
    };

    // What the editor keeps in a project's file ( Project::SetSection ): its camera and the style of its Scene view.

    /** The names of their sections. */
    inline constexpr core::cstr kEditorCameraSection{ "EditorCamera" };
    inline constexpr core::cstr kSceneViewSection{ "SceneView" };

    /** What is missing in @p node keeps the camera's place, and is the default otherwise. */
    auto ReadEditorCamera( const yaml::Node &node, scene::SceneCamera &camera ) -> void;
    MKT_NODISCARD auto WriteEditorCamera( const scene::SceneCamera &camera ) -> yaml::Node;

    MKT_NODISCARD auto ReadSceneViewStyle( const yaml::Node &node ) -> SceneViewStyle;
    MKT_NODISCARD auto WriteSceneViewStyle( const SceneViewStyle &style ) -> yaml::Node;

    /** Takes both from a project. */
    auto RestoreProjectView( const project::Project &project, scene::SceneCamera &camera, SceneViewStyle &style ) -> void;

    /** Gives both to a project, whose file has them once it is saved. */
    auto StoreProjectView( project::Project &project, const scene::SceneCamera &camera, const SceneViewStyle &style ) -> void;

    /** Both as text, which shows whether they changed since the project was saved. */
    MKT_NODISCARD auto DescribeProjectView( const scene::SceneCamera &camera, const SceneViewStyle &style ) -> eastl::string;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_PROJECT_VIEW_HH
