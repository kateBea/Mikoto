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

#ifndef MIKOTO_PANELS_CONTENT_BROWSER_PANEL_HH
#define MIKOTO_PANELS_CONTENT_BROWSER_PANEL_HH

#include <filesystem>

#include <imgui.h>

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/vector.h>
#include <EASTL/unique_ptr.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>
#include <Filesystem/FileSystem.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorIcons.hh>
#include <Application/ThumbnailCache.hh>
#include <Application/MarkdownViewer.hh>
#include <Application/ScriptableAssetEditor.hh>

#include <Panels/Panel.hh>

#include <Application/AssetTemplates.hh>

namespace mikoto::editor {

    struct EditorState;

    /** The icon a file gets. */
    /** What the Content Browser panel is made with. */
    struct ContentBrowserPanelDescription {
        renderer::rhi::IGpuDevice* mDevice{ nullptr };
        EditorState* mState{ nullptr };
        BackgroundTasks* mBackgroundTasks{ nullptr };

        filesystem::Path mProjectBasePath{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The project's files: open, create, move and drag them into the scene. */
    class ContentBrowserPanel final : public Panel {
    public:
        explicit ContentBrowserPanel( const ContentBrowserPanelDescription& desc );

        auto OnRender( float timeStep ) -> void override;
        auto SetProjectDirectory( const filesystem::Path& root ) -> void;

        /** Opens the folder of a file or folder, and selects it. */
        auto Show( const filesystem::Path &item ) -> void;

        MKT_NODISCARD auto GetCurrentDirectory() const -> const filesystem::Path &;

        ~ContentBrowserPanel() override = default;

    private:
        // [Internal types]
        struct DirectoryEntry {
            filesystem::Path mPath{};
            filesystem::FileType mType{ filesystem::FileType::eInvalid };
            bool mIsDirectory{};
        };

        struct DirectoryListing {
            eastl::vector<DirectoryEntry> mEntries{};
            eastl::string mError{};
        };

        enum class FileOperation {
            eNone,
            eNewFolder,
            eNewFile,
            eRename,
            eRemove
        };

        // The background-task key every MaterialX import, export and validation shares.
        static constexpr core::cstr kMaterialXTask{ "MaterialX" };

        static constexpr core::f32 kThumbnailPadding{ 8.0f };

    private:
        // [Internal usage]
        auto DrawHeader() -> void;
        auto DrawBreadcrumbs() -> void;
        auto DrawSidebarShadow() -> void;
        auto RefreshDirectories() -> void;
        auto ApplyFileOperation() -> void;
        auto DrawCreateMenuItems() -> void;
        auto DrawFileOperationDialog() -> void;
        auto GetNewFileExtension() const -> core::cstr;
        auto DrawSideHierarchy( const filesystem::Path& root ) -> void;
        auto NavigateTo( const filesystem::Path& path, bool recordHistory = true ) -> void;

        auto BeginFileOperation( FileOperation operation ) -> void;
        auto DrawEntry( const DirectoryEntry& entry, core::f32 size ) -> void;
        auto DrawFolderEntry( const filesystem::Path& path, core::f32 size ) -> void;

        /** The icon of a folder or of what a file is; empty when the image is missing. */
        MKT_NODISCARD auto GetEntryIcon( const DirectoryEntry& entry ) -> renderer::rhi::TextureHandle;

        auto GetDirectoryListing( const filesystem::Path& path ) -> const DirectoryListing&;

        /** Imports again every MaterialX document of the current folder that changed after its materials. */
        auto ReimportChangedMaterialX() -> void;

        /** Runs @p body on a worker as the MaterialX task, titled by localization key @p title; the folder refreshes afterwards. */
        auto StartMaterialXTask( core::cstr title, eastl::function<void( BackgroundTaskProgress & )> body ) -> void;

        auto DrawCurrentDirItems() -> void;
        auto DrawBlankSpaceRightClickMenu() -> void;

        /** Ctrl adds an item to the selected ones or takes it away, Shift selects all up to it, and nothing leaves only it. */
        auto SelectByClick( const filesystem::Path& path ) -> void;
        auto SelectOnly( const filesystem::Path& path ) -> void;
        MKT_NODISCARD auto IsSelected( const filesystem::Path& path ) const -> bool;

        /** Finds the selected models, and those in selected folders, for the menu about to open. */
        auto CollectSelectedModels() -> void;
        auto DrawVirtualGeometryMenuItem() -> void;
        auto DrawKeepFullMeshMenuItem() -> void;
        auto ChangeMenuModels( const eastl::function<void( asset::ImportConfiguration &, const filesystem::Path & )> &change ) -> void;

        /** The materials imported from a MaterialX document: "<document>_*.mktmtl" beside it. */
        MKT_NODISCARD auto GetImportedMaterials( const filesystem::Path& document ) -> eastl::vector<filesystem::Path>;

    private:
        // Each changed document's write time when its re-import was started, so one that fails is
        // not retried every second, only after it is saved again.
        ankerl::unordered_dense::map<filesystem::Path, std::filesystem::file_time_type> mMaterialXReimports{};

        EditorState* mEditorState{ nullptr };
        BackgroundTasks* mBackgroundTasks{ nullptr };
        renderer::rhi::IGpuDevice* mDevice{ nullptr };

        ImGuiTextFilter mSearchFilter{};

        eastl::unique_ptr<ThumbnailCache> mThumbnailCache{};

        IconSet mIcons;

        // The icon of each file seen in the current folder ( GetFileIcon ).
        ankerl::unordered_dense::map<filesystem::Path, eastl::string_view> mFileIcons{};

        filesystem::Path mProjectBasePath{};
        filesystem::Path mCurrentDirectory{};

        ScriptableAssetEditor mScriptableAssets{};
        MarkdownViewer mMarkdownViewer{};

        bool mShowFileTypeHint{ true };
        bool mShowItemShadows{ true };
        bool mShowDirectoryOnlyInSideView{ false };

        core::f32 mItemShadowSize{ 1.0f };
        core::f32 mThumbnailSize{ 87.0f };

        core::usize mHistoryIndex{};
        eastl::vector<filesystem::Path> mHistory{};

        // Stable allocations let recursive tree drawing insert listings without
        // invalidating the listing currently being traversed.
        ankerl::unordered_dense::map<filesystem::Path, eastl::unique_ptr<DirectoryListing>> mDirectoryListings{};

        bool mResetScroll{};
        core::f32 mDirectoryRefreshElapsed{};
        eastl::vector<core::usize> mFilteredEntries{};

        FileOperation mFileOperation{ FileOperation::eNone };
        NewAssetType mNewFileType{ NewAssetType::eText };

        bool mOpenOperationDialog{};
        eastl::string mOperationError{};

        filesystem::Path mSelectedItem{}; /**< the last one clicked: what menus and dialogs act on */
        eastl::vector<filesystem::Path> mSelectedItems{}; /**< all of them */

        // For the context menu, from the moment it opened.
        eastl::vector<filesystem::Path> mMenuModels{};
        bool mMenuModelsAreVirtual{};
        bool mMenuModelsAreWhole{};

        filesystem::Path mOperationTarget{};
        eastl::array<char, 256> mNameBuffer{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_CONTENT_BROWSER_PANEL_HH

