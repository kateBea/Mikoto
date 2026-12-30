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

#ifndef MIKOTO_LAYERS_EDITOR_LAYOUTS_HH
#define MIKOTO_LAYERS_EDITOR_LAYOUTS_HH

#include <filesystem>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

#include <Layers/EditorContext.hh>

#include <Scene/Camera.hh>

namespace mikoto::editor {

    /** One workspace: which panels are open and where they are. Users choose it in the top bar. */
    struct EditorLayoutPreset {
        /** Its file's name: stable, and never translated. */
        eastl::string mId{};
        /** Empty for one that comes with the editor, whose name comes from the language files. */
        eastl::string mName{};
        bool mIsHidden{};

        /** ImGuiService::CaptureLayout; empty until the workspace was used, and it then starts with the standard one. */
        eastl::string mWindows{};
        eastl::vector<eastl::pair<eastl::string, bool>> mPanels{};
    };

    /**
     * The workspaces: 3D, 2D, Script, Animation, and the user's own.
     *
     * One is always open, and what the user moves or closes belongs to it. The scene, the selection, the undo history and
     * a running game don't notice a switch. They are the same in every project; a project only remembers which was open,
     * and where the camera of the others looks from: 2D has its own.
     */
    class EditorLayouts final {
    public:
        // Those that other parts name.
        static constexpr core::cstr kSceneWorkspace{ "3d" };
        static constexpr core::cstr kScriptWorkspace{ "script" };

    public:
        explicit EditorLayouts( EditorContext &context );

        /** Reads the user's files. Call it once the panels exist. */
        auto Initialize() -> void;
        /** Keeps the open one. Call it while the panels still exist. */
        auto Shutdown() -> void;

        /** Goes on with a switch, between frames: call it before the panels are drawn. */
        auto Update() -> void;
        /** Puts the panels in their standard places where that was asked for. Call it in the window with the dock space. */
        auto BuildStandard( ImGuiID dockSpace ) -> void;

        /** Goes to the workspace that was open in this project the last time. */
        auto OpenProject( const filesystem::Path &project ) -> void;

        auto Select( eastl::string_view id ) -> void;
        /** The next one to the right, or to the left with -1. */
        auto Step( core::i32 direction ) -> void;
        /** Brings back the standard places of the open one. */
        auto Reset() -> void;

        /** Opens a panel for as long as something needs it, if the workspace doesn't show it anyway. */
        auto ShowForNow( Panel &panel ) -> void;
        auto EndShowForNow() -> void;

        /** The list to choose from, and the button for a new one. */
        auto DrawBar( core::f32 available ) -> void;
        MKT_NODISCARD auto GetBarWidth( core::f32 available ) const -> core::f32;

        /** What the Window menu offers. */
        auto DrawMenu() -> void;

    private:
        // [Internal types]
        using Panels = eastl::vector<eastl::pair<eastl::string, bool>>;

        /** How the user moves things, for flat work and for the rest. */
        struct Snapping {
            bool mIsAlwaysOn{};
            core::f32 mMove{};
        };

        /** Where the Scene view is looked at from. */
        struct Pose {
            core::double3 mPosition{ 0.0 };
            core::float3 mDirection{ 0.0f, 0.0f, -1.0f };
            core::f32 mOrbitDistance{};
            core::f32 mHeight{};
            core::f32 mFieldOfView{};
            bool mIsOrthographic{};
        };

        struct ProjectMemory {
            eastl::string mPath{};
            eastl::string mWorkspace{};
            eastl::optional<Pose> mOtherPose{};
        };

        /** A switch takes three frames: a field that is being edited ends first, then the layout is replaced. */
        struct Switch {
            eastl::string mId{};
            bool mKeepsCamera{};
            bool mIsReady{};
        };

        /** What the user is asked about. */
        enum class Question : core::u8 {
            eNone,
            eReset,
            eDelete,
        };

    private:
        // [Internal usage]
        auto ReadPresets() -> void;
        auto ReadIndex() -> void;
        auto WriteIndex() -> void;
        auto WritePreset( const EditorLayoutPreset &preset ) -> void;

        auto Capture() -> void;
        auto Apply( const Switch &next ) -> void;
        auto BringToFront() -> void;
        auto SetPanels( const Panels &panels ) -> void;
        MKT_NODISCARD auto CapturePanels() const -> Panels;

        auto SetFlat( bool isFlat, bool keepsCamera ) -> void;
        auto SetPose( const Pose &pose ) -> void;
        MKT_NODISCARD auto CapturePose() const -> Pose;
        MKT_NODISCARD auto GetStandardPose( bool isFlat ) const -> Pose;
        /** Flat games are drawn on one color, whatever sky the scene has. */
        auto UpdateBackdrop() -> void;

        auto Add( EditorLayoutPreset preset ) -> void;
        /** A copy of the open one. */
        auto Duplicate() -> void;
        auto Delete() -> void;
        auto Move( core::i32 direction ) -> void;
        auto SetHidden( eastl::string_view id, bool isHidden ) -> void;

        /** Of the list alone. */
        MKT_NODISCARD auto GetListWidth( core::f32 available ) const -> core::f32;
        auto DrawActions( const EditorLayoutPreset &preset ) -> void;
        auto DrawNewMenu() -> void;
        auto DrawRename() -> void;
        auto DrawQuestion() -> void;

        MKT_NODISCARD auto Find( eastl::string_view id ) -> EditorLayoutPreset *;
        MKT_NODISCARD auto GetActive() -> EditorLayoutPreset &;
        MKT_NODISCARD auto CountShown() const -> core::usize;

    private:
        EditorContext &mContext;
        std::filesystem::path mFolder{};

        eastl::vector<EditorLayoutPreset> mPresets{};// in the order of the list
        eastl::string mActive{};
        eastl::optional<Switch> mNext{};
        eastl::optional<Panels> mPendingPanels{};
        bool mBuildsStandard{};
        Panel *mShownForNow{};

        // The windows that a standard layout has in front, and when they go there.
        eastl::vector<ImGuiID> mFrontWindows{};
        core::u32 mFrontFrames{};

        // What belongs to the kind of work that isn't open: the flat one, or the other.
        eastl::optional<Snapping> mOtherSnapping{};
        eastl::optional<Pose> mOtherPose{};
        eastl::optional<scene::CameraLook> mLookBefore{};

        filesystem::Path mProject{};
        eastl::vector<ProjectMemory> mProjects{};// the latest last

        // The windows of the list's menu.
        Question mQuestion{};
        bool mStartsRename{};
        eastl::string mNewName{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_LAYOUTS_HH
