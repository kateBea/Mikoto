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

#ifndef MIKOTO_EDITOR_APPLICATION_VIDEO_INSPECTOR_HH
#define MIKOTO_EDITOR_APPLICATION_VIDEO_INSPECTOR_HH

#include <EASTL/functional.h>

#include <Filesystem/Path.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/ScreenContent.hh>

namespace mikoto::editor {
    struct EditorState;

    /** The Inspector's sections for a video on a screen. */
    class VideoInspector {
    public:
        static auto DrawVideo( EditorState &state, scene::Actor &actor ) -> void;

        /**
         * The video material of a screen, whether it shows a video or a camera.
         * @param material What the screen uses; null while it has not run yet.
         * @param asset Its file; empty for the built-in one.
         * @param setAsset Gives the screen another file.
         */
        static auto DrawMaterial( EditorState &state, scene::Actor &actor, const scene::ScreenMaterial *material, const filesystem::Path &asset,
            const eastl::function<void( const filesystem::Path & )> &setAsset ) -> void;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_VIDEO_INSPECTOR_HH
