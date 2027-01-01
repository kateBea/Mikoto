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

#ifndef MIKOTO_PANELS_EXPORT_PANEL_HH
#define MIKOTO_PANELS_EXPORT_PANEL_HH

#include <filesystem>
#include <mutex>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Project/Project.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Application/ExportJob.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Export window is made with. */
    struct ExportPanelCreateInfo {
        EditorState *mState{};
        BackgroundTasks *mTasks{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::function<project::Project *()> mGetProject{};
        eastl::function<bool()> mIsBusy{};      /**< while the editor loads, saves or asks something */
        eastl::function<void()> mSaveProject{}; /**< over the next frames */
        eastl::function<void()> mShowCompiler{};

        eastl::string mGroup{ "" };
        bool mIsToggleable{ true };
    };

    /**
     * Makes the project into a game that others can start ( File > Export ).
     *
     * What it says belongs to the project, so the command line makes the same game. On the right is what somebody
     * should look at first. The game is made in the background by the player ( ExportJob ).
     */
    class ExportPanel final : public Panel {
    public:
        explicit ExportPanel( const ExportPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        /** Opens the window and looks at the project again. */
        auto Open() -> void;

    private:
        // [Internal types]
        enum class Stage {
            eChoosing,
            eSaving,
            eRunning,
            eFinished,
        };

        /** What a worker fills. */
        struct Search {
            std::mutex mMutex{};
            bool mIsReady{};
            ExportFindings mFindings{};
        };

        /** One thing to look at, as it is shown. */
        struct Note {
            core::cstr mIcon{};
            ImVec4 mColor{};
            eastl::string mWhat{};
            eastl::string mWhy{};
            eastl::string mAction{}; /**< empty when nothing can be done here */
            eastl::function<void()> mOnAction{};
            eastl::string mPath{}; /**< the whole one, for the tooltip */
        };

    private:
        // [Internal usage]
        auto StartSearch() -> void;
        auto TakeSearch() -> void;
        auto UpdateStage() -> void;
        auto StartRunning() -> void;

        /** Gives the project what the window says. */
        auto Apply() -> void;

        auto DrawContents() -> void;
        auto DrawChoices() -> void;
        auto DrawIcon( float size ) -> void;
        auto DrawFirstScene() -> void;
        auto DrawSystems() -> void;
        auto DrawSystem( project::ExportSystem system ) -> void;
        auto DrawPhoneChoices() -> void;
        auto DrawFolder() -> void;

        auto DrawNotes() -> void;
        static auto DrawNote( const Note &note ) -> void;
        MKT_NODISCARD auto MakeNotes() -> eastl::vector<Note>;
        MKT_NODISCARD auto MakeNote( const project::ExportIssue &issue ) -> Note;
        auto AddPlayerNotes( eastl::vector<Note> &notes ) const -> void;

        auto DrawProgress( const ExportJobState &job ) -> void;
        auto DrawFailure( const ExportJobState &job ) const -> void;
        auto DrawResults() -> void;
        /** The file somebody gets, or the folder of the game where there is none. */
        MKT_NODISCARD auto GetResult( project::ExportSystem system ) const -> std::filesystem::path;
        auto DrawFooter( const ExportJobState &job ) -> void;

        /** Why there can't be an export now, as a localization key; empty when there can. */
        MKT_NODISCARD auto GetObstacle() const -> core::cstr;
        MKT_NODISCARD auto GetPlayer( project::ExportSystem system ) const -> const project::ExportPlayer &;
        MKT_NODISCARD auto IsStepWanted( project::ExportStep step ) const -> bool;

        /** As the Content Browser would show it. */
        MKT_NODISCARD auto GetShownPath( const filesystem::Path &file ) const -> eastl::string;

    private:
        EditorState *mState{};
        BackgroundTasks *mTasks{};
        renderer::rhi::IGpuDevice *mDevice{};
        eastl::function<project::Project *()> mGetProject{};
        eastl::function<bool()> mIsBusy{};
        eastl::function<void()> mSaveProject{};
        eastl::function<void()> mShowCompiler{};

        project::Project *mProject{}; /**< the open one, in this frame */
        filesystem::Path mShownProject{};
        project::ExportSettings mSettings{}; /**< the project's, as they are edited */
        eastl::string mFolderText{};

        eastl::string mKeyText{};
        eastl::string mKeyPassword{}; /**< never saved */
        std::filesystem::path mPhoneTool{};

        filesystem::Path mIconFile{};
        renderer::rhi::TextureHandle mIcon{};

        eastl::shared_ptr<Search> mSearch{};
        bool mIsSearchWanted{};
        ExportFindings mFindings{};
        bool mHasFindings{};

        Stage mStage{ Stage::eChoosing };
        core::u32 mSavingFrames{};
        eastl::shared_ptr<ExportJob> mJob{};
        eastl::vector<project::ExportSystem> mSystems{}; /**< that the job makes games for */
        float mFooterHeight{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_EXPORT_PANEL_HH
