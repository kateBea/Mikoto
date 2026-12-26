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


#ifndef MIKOTO_EDITOR_FRACTURE_PANEL_HH
#define MIKOTO_EDITOR_FRACTURE_PANEL_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/FractureRecipe.hh>
#include <Application/FractureTools.hh>
#include <Application/SceneUndo.hh>
#include <Application/UndoGestureTracker.hh>

#include <Assets/Fracture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Panels/Panel.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    struct DestructibleComponent;
}

namespace mikoto::editor {
    class BackgroundTasks;
    struct EditorState;

    /** What the Fracture panel is made with. */
    struct FracturePanelCreateInfo {
        EditorState *mState{};
        BackgroundTasks *mTasks{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** Cuts the selected actor into the pieces it breaks into, and shows them. How strong it is has its place in
     * the Inspector. */
    class FracturePanel final : public Panel {
    public:
        explicit FracturePanel( const FracturePanelCreateInfo &info );

        auto OnRender( float timeStep ) -> void override;

    private:
        // [Internal usage]
        /** The actor to work on, or null; reads its recipe when it is another one. */
        MKT_NODISCARD auto UpdateActor( scene::World &world ) -> scene::Actor *;

        auto DrawStart( scene::Actor *selected ) -> void;
        auto DrawRecipe( scene::DestructibleComponent &component, const scene::Actor &actor ) -> void;
        auto DrawCuts() -> void;
        auto DrawFaces( scene::DestructibleComponent &component ) -> void;
        auto DrawResult( const scene::DestructibleComponent &component ) -> void;
        auto DrawPreview( scene::World &world, scene::Actor &actor ) -> void;

        /** Cuts on a worker; the actor gets the file afterwards. */
        auto StartCutting( const scene::World &world, const scene::Actor &actor ) -> void;

        /** Shows the actor whole again. */
        auto EndPreview() -> void;

    private:
        // [Internal types]
        /** What the last cut said. */
        struct Report {
            core::u64 mActor{};
            eastl::string mError{};
            bool mWasOpen{};
            core::u32 mFailures{};
        };

    private:
        EditorState *mEditorState{};
        BackgroundTasks *mTasks{};

        UndoGestureTracker<ActorSnapshot> mUndoGesture{};

        // What is worked on.
        core::u64 mActor{};
        const scene::World *mWorld{};
        eastl::shared_ptr<const asset::Fracture> mFracture{};
        FractureRecipe mRecipe{};
        Report mReport{};

        // How the pieces are shown.
        eastl::vector<FractureEdge> mEdges{};
        core::f32 mSpread{};
        bool mShowsEdges{ true };
        bool mShowsBonds{};
        int mColorLevel{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_FRACTURE_PANEL_HH
