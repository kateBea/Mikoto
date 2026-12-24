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

#ifndef MIKOTO_EDITOR_APPLICATION_MODEL_IMPORT_HH
#define MIKOTO_EDITOR_APPLICATION_MODEL_IMPORT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    class BackgroundTasks;
    struct EditorState;

    /** Whether the model is one of the prefabs that come with the editor ( EditorPaths::mPrefabs ). */
    MKT_NODISCARD auto IsEditorPrefab( const filesystem::Path &model ) -> bool;

    /**
     * Imports one of the editor's models into a project, which gets its own copy to edit and ship.
     *
     * The model, the files it needs and its license go to Assets/Models, in a folder named after the
     * prefab. A copy that is already there is used again. Copies files, so call it from a worker
     * when the model may be large.
     *
     * @param model One of the editor's models: a prefab, or a template's.
     * @param assets The project's Assets folder.
     * @return The project's model.
     */
    MKT_NODISCARD auto ImportEditorModel( const filesystem::Path &model, const filesystem::Path &assets ) -> filesystem::Path;

    /** Puts prefabs into the scene, each as soon as the project has its copy. */
    class PrefabPlacer final {
    public:
        /** Both outlive it. */
        PrefabPlacer( EditorState &state, BackgroundTasks &tasks );

        /** Adds the prefab to the active scene, importing it first in the background. */
        auto Place( const filesystem::Path &model ) -> void;

    private:
        auto Finish( const eastl::string &key, const filesystem::Path &imported ) -> void;

    private:
        EditorState &mState;
        BackgroundTasks &mTasks;

        // The scenes waiting for each prefab: one placed twice while it is copied goes in twice.
        ankerl::unordered_dense::map<eastl::string, eastl::vector<const scene::World *>> mWaiting{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_MODEL_IMPORT_HH
