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

#ifndef MIKOTO_EDITOR_PANELS_FRAME_GRAPH_PANEL_HH
#define MIKOTO_EDITOR_PANELS_FRAME_GRAPH_PANEL_HH

#include <ankerl/unordered_dense.h>

#include <imgui.h>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Diagnostics/FrameGraphLayout.hh>
#include <Diagnostics/FrameGraphPictures.hh>
#include <Diagnostics/FrameGraphReport.hh>
#include <Diagnostics/FrameGraphSaver.hh>

#include <Filesystem/Path.hh>

#include <Application/CodeView.hh>

#include <Panels/Panel.hh>

#include <Renderer/Core/FrameGraphSnapshot.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Frame Graph panel is made with. */
    struct FrameGraphPanelCreateInfo {
        EditorState *mState{};
        eastl::string mGroup{};
        bool mIsToggleable{ true };
    };

    /** The frame graphs of every renderer: what each pass reads and writes, what it costs, and where its images lie in memory. */
    class FrameGraphPanel final : public Panel {
    public:
        explicit FrameGraphPanel( const FrameGraphPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        /** Opens the panel with this pass selected, in the first graph that has it. */
        auto ShowPass( eastl::string_view name ) -> void;

    private:
        // [Internal types]
        enum class Tab : core::u8 {
            eGraph,
            eMemory,
            eProblems,
            eCount,
        };

        /** What shows of the selected pass. */
        enum class PassView : core::u8 {
            eDetails,
            eCode,
            eCount,
        };

        enum class ColorBy : core::u8 {
            eKind,
            eTime,
            eQueue,
            eCount,
        };

        /** A graph that a renderer has. */
        struct Entry {
            const renderer::FrameGraph *mGraph{}; /**< Only to tell them apart: it may be gone already. */
            eastl::string mName{};
            core::u32 mGpuView{};
            core::f64 mMilliseconds{};
            bool mIsRepeated{}; /**< Another one has this name: every thumbnail has a graph of its own. */
        };

        /** A pass in the list beside the graph, whichever graph it is in. */
        struct ListedPass {
            const renderer::FrameGraph *mGraph{};
            eastl::string mName{};
            eastl::string mStep{};     /**< Of the pipeline: the graph has a box for each. */
            core::f64 mMilliseconds{}; /**< smoothed */
            core::f64 mNow{};
            core::f64 mLastRun{}; /**< in ImGui's seconds */
        };

        /** A file with code of the selected pass. */
        struct CodeFile {
            filesystem::Path mPath{};
            core::u32 mLine{};           /**< Where it declares the pass, from 1; 0 for a shader. */
            eastl::string mEntryPoint{}; /**< Of a shader. */

            MKT_NODISCARD auto IsShader() const -> bool;
            MKT_NODISCARD auto GetTitle() const -> eastl::string;
        };

        /** What the graph can be saved as. */
        enum class FileFormat : core::u8 {
            ePage,
            eJson,
            eDot,
        };

    private:
        // [Internal usage]

        // The data.
        auto Update() -> void;
        auto TakeSnapshot( const renderer::FrameGraph &graph ) -> void;
        auto UpdateNumbers( const renderer::FrameGraph &graph ) -> void;
        auto UpdateList() -> void;
        auto Arrange() -> void;

        // The window.
        auto DrawTopStrip() -> void;
        auto DrawSidebar() -> void;
        auto DrawPassList() -> void;
        auto DrawFoundPasses() -> void;
        auto DrawListRow( eastl::string_view name, eastl::string_view detail, bool isSelected ) const -> bool;
        auto DrawOptions() -> void;
        auto DrawLegend() const -> void;
        auto DrawSaveMenu() -> void;
        auto Save( FileFormat format ) -> void;

        // The graph.
        auto DrawGraph() -> void;
        auto DrawLines( ImDrawList &draw ) const -> void;
        auto DrawBox( ImDrawList &draw, const FrameGraphBox &box ) -> void;
        auto DrawBoxPicture( ImDrawList &draw, const FrameGraphBox &box, const ImVec2 &minimum, const ImVec2 &maximum ) -> void;
        auto DrawZoom( const ImVec2 &minimum, const ImVec2 &maximum ) -> void;
        auto DrawOrder() -> void;
        auto MoveView( const ImVec2 &minimum, const ImVec2 &size ) -> void;
        auto MoveBox() -> void;
        auto Fit( const ImVec2 &size ) -> void;
        auto LookAt( core::u32 pass, const ImVec2 &size ) -> void;

        // The selection.
        auto DrawSplitter() -> void;
        auto DrawSelection() -> void;
        auto DrawPassDetails( core::u32 index ) -> void;
        auto ListCode( const renderer::FGSnapshotPass &pass ) -> void;
        auto DrawCode() -> void;
        auto DrawResourceDetails( core::u32 index ) -> void;
        auto DrawLargePicture( core::u32 index ) -> void;
        auto DrawPictureOptions( const renderer::FGSnapshotResource &resource ) -> void;

        /** @p stages may be empty; else it has the stages of each resource, which show while the mouse is over its button. */
        auto DrawResourceButtons( core::cstr titleKey, eastl::span<const core::u32> resources, eastl::span<const core::u32> stages = {} ) -> void;
        auto DrawPassButtons( core::cstr titleKey, eastl::span<const core::u32> passes ) -> void;
        auto DrawGroupDetails() -> void;
        auto SelectPass( core::u32 index ) -> void;
        auto SelectPass( const ListedPass &pass ) -> void;
        auto SelectGroup( eastl::string_view name ) -> void;
        auto SelectResource( core::u32 index ) -> void;

        /** Shows a group's passes one by one, or as one box again. */
        auto ToggleGroup( const eastl::string &name ) -> void;

        // The other tabs.
        auto DrawMemory() -> void;
        auto DrawMemoryPicture() -> void;
        auto DrawResourceTable() -> void;
        auto DrawProblems() -> void;

        MKT_NODISCARD auto ToScreen( const core::float2 &position ) const -> ImVec2;
        MKT_NODISCARD auto FindBoxAt( const ImVec2 &point ) const -> const FrameGraphBox *;
        MKT_NODISCARD auto GetColor( core::u32 pass ) const -> ImVec4;
        MKT_NODISCARD auto IsSelected( const FrameGraphBox &box ) const -> bool;
        MKT_NODISCARD auto GetMilliseconds( const FrameGraphBox &box ) const -> core::f64;

        /** The image that stands for a box: the one that is selected, or else its largest. */
        MKT_NODISCARD auto FindPicture( const FrameGraphBox &box ) const -> eastl::optional<core::u32>;

        /** The graph with its numbers and problems, and where it runs. */
        MKT_NODISCARD auto MakeReport() const -> FrameGraphReport;

    private:
        EditorState *mState{};

        // The graphs, and the one that is shown.
        eastl::vector<Entry> mEntries{};
        eastl::vector<ListedPass> mList{}; /**< In the order they ran. */
        const renderer::FrameGraph *mShown{};
        eastl::string mShownName{}; /**< A graph that was made again is found by its name. */
        core::u64 mRevision{};
        core::f64 mSnapshotTime{};
        ankerl::unordered_dense::map<eastl::string, core::f64> mLastRuns{}; /**< When each pass ran last, in ImGui's seconds. */

        renderer::FrameGraphSnapshot mGraph{};
        eastl::vector<FrameGraphPassNumbers> mNumbers{};
        core::f64 mMilliseconds{};

        // What was asked for.
        Tab mTab{};
        ColorBy mColorBy{};
        FrameGraphView mView{};
        bool mShowsOnlySources{};
        bool mIsHeld{};
        ImGuiTextFilter mSearch{};
        eastl::string mWantedPass{}; /**< Selected as soon as a graph has it. */
        eastl::string mListedPass{}; /**< The selection that the list has scrolled to. */
        ankerl::unordered_dense::set<eastl::string> mOpenSteps{};
        core::f32 mOptionsHeight{};

        eastl::optional<core::u32> mPass{};
        eastl::optional<core::u32> mResource{};
        eastl::string mSelectedGroup{};
        core::f32 mDetailsWidth{}; /**< In font sizes. */

        // What the images look like, while the panel is open.
        eastl::unique_ptr<FrameGraphPictures> mPictures{};
        FrameGraphPictureOptions mPictureOptions{};
        FrameGraphSaver mSaver{};

        // The code of the selected pass: what declares it, where the engine was built, and its shaders.
        eastl::vector<CodeFile> mCode{};
        core::usize mShownCode{};
        eastl::string mCodePass{};
        bool mIsCodeListed{};
        bool mPrefersShaders{}; /**< Somebody looked at a shader last, so the next pass shows one too. */

        PassView mPassView{};
        CodeView mCodeView{};

        // The picture of the graph. Offsets are in pixels.
        FrameGraphLayout mLayout{};
        bool mIsArranged{};
        ImVec2 mOrigin{};
        ImVec2 mOffset{};
        core::f32 mZoom{ 1.0f };
        bool mFits{ true }; /**< Follows the window's size, until somebody moves it. */
        bool mShowsAll{};   /**< Even if that makes it too small to read. */
        eastl::optional<core::u32> mLookAt{};

        // How far boxes were moved from where they were arranged, in font sizes, by graph and GetBoxKey.
        using MovedBoxes = ankerl::unordered_dense::map<eastl::string, core::float2>;
        ankerl::unordered_dense::map<eastl::string, MovedBoxes> mMovedBoxes{};
        eastl::string mGrabbedBox{}; /**< empty while the mouse moves the view */

        // The picture of the memory, which always fills its place.
        ImVec2 mMemoryOffset{};
        core::f32 mMemoryZoom{ 1.0f };
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_PANELS_FRAME_GRAPH_PANEL_HH
