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

#ifndef MIKOTO_LAYERS_EDITOR_PREFAB_STAGE_HH
#define MIKOTO_LAYERS_EDITOR_PREFAB_STAGE_HH

#include <EASTL/functional.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Application/UndoHistory.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Layers/EditorContext.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /**
     * Opens prefabs alone, in a small world with light, where the whole editor works as in a scene. Saving there writes the
     * prefab. What was open before stays as it was, with its own undo steps, and comes back afterwards.
     */
    class EditorPrefabStage final {
    public:
        explicit EditorPrefabStage( EditorContext &context );
        ~EditorPrefabStage();

        /** Between frames: opens what panels asked for, goes back, and keeps new actors in the prefab. */
        auto Update() -> void;

        /** The question about unsaved changes. */
        auto Draw() -> void;

        /** Goes back to the scene, after a question if the prefab has changes, and calls @p then. Not when it is cancelled. */
        auto Close( eastl::function<void()> then ) -> void;

        /** Goes back to the scene at once. What wasn't saved is lost. */
        auto Discard() -> void;

        /** Writes the open prefab. Throws when it can't be. */
        auto Save() -> void;

        MKT_NODISCARD auto IsOpen() const -> bool;

        /** The scene that is edited, also while a prefab is open, and its undo steps. */
        MKT_NODISCARD auto GetScene() const -> scene::World *;
        MKT_NODISCARD auto GetSceneUndo() -> UndoHistory &;

    private:
        // [Internal types]
        // How something was looked at, in the world and not relative to its origin.
        struct View {
            core::double3 mPosition{};
            core::float3 mDirection{ 0.0f, 0.0f, -1.0f };
            core::f32 mFieldOfView{};
            core::f32 mHeight{};
            scene::ProjectionType mProjection{};
        };

        struct Stage {
            filesystem::Path mFile{};
            scene::WorldHandle mWorld{};
            core::f64 mFrameUntil{}; /**< meshes are still loading, and with them its size */

            // What was open before.
            scene::World *mWorldBefore{};
            UndoHistory mUndoBefore{};
            View mViewBefore{};
            eastl::vector<core::u64> mSelectionBefore{};
        };

    private:
        // [Internal usage]
        auto Open( const filesystem::Path &file ) -> void;
        auto Back() -> void;
        auto AskToGoBack( bool isToScene, eastl::function<void()> then ) -> void;
        auto GoBack() -> void;
        auto Show( scene::World &world ) -> void;
        auto Describe() -> void;
        auto AdoptActors() -> void;
        auto Frame( Stage &stage ) -> void;

        static auto AddLight( scene::World &world ) -> void;
        MKT_NODISCARD auto GetView() const -> View;
        auto SetView( const View &view ) -> void;

    private:
        EditorContext &mContext;

        // A prefab opened from another one lies on top of it.
        eastl::vector<eastl::unique_ptr<Stage>> mStages{};

        bool mIsAsking{};
        bool mGoesToScene{};
        bool mLeaves{}; /**< the question was answered */
        eastl::function<void()> mThen{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_PREFAB_STAGE_HH
