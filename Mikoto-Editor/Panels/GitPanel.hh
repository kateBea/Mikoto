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

#ifndef MIKOTO_PANELS_GIT_PANEL_HH
#define MIKOTO_PANELS_GIT_PANEL_HH

#include <EASTL/hash_set.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Texture.hh>

#include <Application/GitRepository.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What the Git panel is made with. */
    struct GitPanelCreateInfo {
        EditorState *mState{};
        GitRepository *mGit{};
        renderer::rhi::IGpuDevice *mDevice{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /**
     * The project's versions: what changed since the last commit, and all commits before it.
     *
     * A list is on the left and what changed in the picked file on the right: scenes by actor, scripts by line and
     * pictures side by side. In a narrow panel the second is below the first.
     */
    class GitPanel final : public Panel {
    public:
        explicit GitPanel( const GitPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        /** Opens the panel at the list of changed files. */
        auto ShowChanges() -> void;

    private:
        // [Internal types]
        /** What a small window asks. */
        enum class Question {
            eNone,
            eUndo,
            eBranch,
            eServer,
        };

    private:
        // [Internal usage]
        auto DrawContents() -> void;
        auto DrawCreation() -> void;

        auto DrawToolbar() -> void;
        auto DrawBranches( core::f32 width ) -> void;
        auto DrawServerButtons() -> void;
        auto DrawLastCheck() -> void;
        auto DrawProblem() -> void;
        auto DrawUnfinished() -> void;

        auto DrawList( const ImVec2 &size ) -> void;
        auto DrawFiles() -> void;
        auto DrawFile( const GitFile &file ) -> void;
        auto DrawCommitBox() -> void;
        auto DrawUserBox() -> void;
        auto DrawHistory() -> void;

        auto DrawDetails() -> void;
        auto DrawChangedFile() -> void;
        auto DrawPickedCommit() -> void;
        auto DrawChange( const GitComparison &comparison ) -> void;
        auto DrawValues( const GitFileChange &change, bool isOnDisk ) -> void;
        auto DrawLines( const GitFileChange &change ) -> void;
        auto DrawPictures( const GitFileChange &change ) -> void;
        auto DrawNote( const GitFileChange &change ) -> void;
        auto DrawConflict( const GitFile &file ) -> void;

        auto DrawQuestion() -> void;
        auto Ask( Question question, const eastl::string &subject = {} ) -> void;
        auto Accept() -> void;

        auto Commit( bool isPushed ) -> void;
        auto OpenFile( const GitFile &file ) const -> void;

        MKT_NODISCARD auto CanChangeFiles() const -> bool;
        MKT_NODISCARD auto CountTicked() const -> core::usize;
        MKT_NODISCARD auto FindPickedFile() const -> const GitFile *;

    private:
        EditorState *mState{};
        GitRepository *mGit{};
        renderer::rhi::IGpuDevice *mDevice{};

        core::usize mTab{};
        core::f32 mHeadHeight{}; // Of the tabs, which the title beside them shares.
        GitCreation mCreation{};

        // Changes.
        eastl::string mPickedFile{};
        eastl::hash_set<eastl::string> mUnticked{};
        eastl::string mMessage{};
        core::u64 mCommitStart{}; // The commands that had worked when the commit began.
        bool mIsCommitting{};

        eastl::string mUserName{};
        eastl::string mUserEmail{};

        // History.
        core::u32 mCommitCount{};
        eastl::string mPickedCommit{};
        eastl::string mPickedCommitFile{};

        // The small window.
        Question mQuestion{};
        eastl::string mSubject{}; // The file or the commit that it is about.
        eastl::string mAnswer{};

        // The pictures that show, and which answer they belong to.
        renderer::rhi::TextureHandle mBefore{};
        renderer::rhi::TextureHandle mAfter{};
        core::u64 mPicturesRevision{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_PANELS_GIT_PANEL_HH
