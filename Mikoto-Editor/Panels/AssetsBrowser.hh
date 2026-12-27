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

#ifndef MIKOTO_EDITOR_ASSETS_BROWSER_HH
#define MIKOTO_EDITOR_ASSETS_BROWSER_HH

#include <mutex>

#include <imgui.h>

#include <EASTL/hash_map.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AnimationFactory.hh>
#include <Scene/World.hh>

#include <Application/ThumbnailCache.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the Materials Browser panel is made with. */
    struct MaterialsBrowserPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** One material file of the project. */
    struct MaterialBrowserEntry {
        filesystem::Path mPath{};
        eastl::string mKey{};  /**< the absolute path, matched against the scene's materials */
        eastl::string mName{};
        eastl::string mType{}; // the file's Type ( "SurfaceMaterial", ... ); empty when unread
    };

    /** Workers retain this mailbox, never the panel. */
    struct MaterialLibraryScan {
        std::mutex mMutex{};
        eastl::vector<MaterialBrowserEntry> mEntries{};
        eastl::string mError{};
        bool mReady{};
    };

    /** The project's materials as cards: sphere thumbnails, type, and the actors of the open
     * scene that use each one. Double-click opens the Material Editor; drag onto a mesh assigns.
     */
    class MaterialsBrowserPanel final : public Panel {
    public:
        explicit MaterialsBrowserPanel( const MaterialsBrowserPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        // [Internal usage]
        auto UpdateScan() -> void;
        auto RefreshLibrary() -> void;
        auto CountSceneUsers( core::f32 timeStep ) -> void;

        auto UpdateShown() -> void;
        auto DrawGrid() -> void;
        auto DrawToolbar() -> void;
        auto DrawCard( const MaterialBrowserEntry &entry, core::f32 size ) -> void;

        auto OpenMaterial( const filesystem::Path &path ) -> void;

        MKT_NODISCARD auto GetUsers( const MaterialBrowserEntry &entry ) const -> const eastl::vector<core::u64> *;

    private:
        EditorState* mEditorState{};

        eastl::unique_ptr<ThumbnailCache> mThumbnailCache{};
        eastl::shared_ptr<MaterialLibraryScan> mScan{};
        eastl::vector<MaterialBrowserEntry> mEntries{};
        eastl::hash_map<eastl::string, eastl::vector<core::u64>> mUsers{};// material file → actor GUIDs
        eastl::hash_map<eastl::string, eastl::string> mKeys{};            // a material's path → how files are matched

        // Which entries the filters let through, found again when one of them or the entries change.
        eastl::vector<core::usize> mShown{};
        bool mIsShownStale{ true };

        filesystem::Path mRoot{};
        filesystem::Path mSelected{};

        const scene::World *mCountedScene{};

        ImGuiTextFilter mFilter{};

        eastl::string mMessage{};
        core::f32 mThumbnailSize{ 112.0f };
        core::f32 mGridWidth{};      // the grid's width last frame, for the size slider's steps
        core::f32 mSinceCount{};     // seconds since the scene's users were counted
        core::i32 mTypeFilter{};     // 0: every type, else an index into the type list + 1

        bool mSceneOnly{};
        bool mWasVisible{};          // the library is scanned again whenever the panel opens
    };

    /** What the Animations Browser panel is made with. */
    struct AnimationsBrowserPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** A clip in the library. */
    struct AnimationBrowserEntry {
        filesystem::Path mPath{};
        asset::AssetHandle<asset::Animation> mRequest{};
    };

    /** Workers retain these mailboxes, never a panel or an editor-world pointer. */
    struct AnimationLibraryScan {
        std::mutex mMutex{};
        eastl::vector<filesystem::Path> mPaths{};
        eastl::string mError{};
        bool mReady{};
    };

    /** A clip that is being imported in the background. */
    struct AnimationImportJob {
        // Results, written by the worker.
        std::mutex mMutex{};
        eastl::vector<asset::AnimationSourceClip> mClips{};
        filesystem::Path mOutput{};
        eastl::string mError{};

        bool mReady{};

        // Phase of the job.
        bool mImporting{};
        bool mCompleted{};
    };

    /** The project's clips, and importing more. */
    class AnimationsBrowserPanel final : public Panel {
    public:
        explicit AnimationsBrowserPanel( const AnimationsBrowserPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~AnimationsBrowserPanel() override;

    private:
        // [Internal usage]
        auto UpdateJobs() -> void;
        auto DrawImport() -> void;
        auto FilterLibrary() -> void;
        auto RefreshLibrary() -> void;
        auto PlaySelectedClip() -> void;
        auto ImportSelectedClip() -> void;
        auto BeginImport( const filesystem::Path &source, const filesystem::Path &existing = {}, core::u64 targetActor = 0 ) -> void;

    private:
        EditorState *mEditorState{};
        eastl::unique_ptr<ThumbnailCache> mThumbnailCache{};

        // Work on other threads.
        eastl::shared_ptr<AnimationLibraryScan> mScan{};
        eastl::shared_ptr<AnimationImportJob> mImportJob{};

        // Assets found, and those the filter keeps.
        eastl::vector<AnimationBrowserEntry> mEntries{};
        eastl::vector<core::usize> mFiltered{};
        eastl::vector<core::usize> mVisibleEntries{};
        eastl::vector<core::usize> mPreviousVisibleEntries{};

        // The import being set up.
        asset::AssetHandle<asset::Model> mSkeletonRequest{};
        asset::AnimationImportDescription mImport{};

        // Folders and files.
        filesystem::Path mRoot{};
        filesystem::Path mExistingAsset{};
        filesystem::Path mSelectAfterRefresh{};

        // The animator that receives the imported clip.
        scene::WorldHandle mImportTargetWorld{};
        core::u64 mImportTargetActor{};
        core::u64 mImportTargetAnimator{};

        // List state.
        ImGuiTextFilter mFilter{};
        core::i32 mSelected{ -1 };
        core::i32 mTakeIndex{};

        // Import dialog.
        char mImportName[160]{};
        eastl::string mMessage{};
        bool mOpenImport{};
        bool mImportRequested{};
        bool mMakeProjectLocal{};
        bool mImportInitialized{};
    };

    /** What the Prefabs Browser panel is made with. */
    struct PrefabsBrowserPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The project's prefabs as cards. */
    class PrefabsBrowserPanel final : public Panel {
    public:
        explicit PrefabsBrowserPanel( const PrefabsBrowserPanelCreateInfo& info );

        auto OnRender( core::f32 timeStep ) -> void override;

    private:
        EditorState* mEditorState{};
        eastl::unique_ptr<ThumbnailCache> mThumbnailCache{};

        ImGuiTextFilter mFilter{};
        core::f32 mThumbnailSize{ 112.0f };
        core::f32 mPrefabGridWidth{};   // The prefab grid's width last frame, for the size slider's steps.
        core::i32 mSelectedPrefab{ -1 };
    };
}

#endif//MIKOTO_EDITOR_ASSETS_BROWSER_HH

