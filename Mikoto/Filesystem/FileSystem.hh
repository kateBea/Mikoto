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

#ifndef MIKOTO_FILESYSTEM_FILE_SYSTEM_HH
#define MIKOTO_FILESYSTEM_FILE_SYSTEM_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::filesystem {

    inline constexpr eastl::string_view kMikotoSceneExtension{ "mktscn" };
    inline constexpr eastl::string_view kMikotoProjectExtension{ "mktprj" };
    inline constexpr eastl::string_view kMikotoMaterialExtension{ "mktmtl" };
    inline constexpr eastl::string_view kMikotoMaterialFunctionExtension{ "mfunc" };
    inline constexpr eastl::string_view kMikotoParameterCollectionExtension{ "mpc" };
    inline constexpr eastl::string_view kMikotoParticleExtension{ "mktpart" };

    /** What a file is, by its first bytes or its extension. */
    enum class FileType {
        eInvalid = -1,

        /** Application */
        eExe,

        // --- Common images ---
        eBmp,
        eIco,
        eJpeg,
        eJpg,
        eJng,
        ePng,
        eTarga,
        eTiff,
        eGif,
        ePsd,
        eHdr,
        eExr,
        eWebp,
        eJxr,

        // --- Portable / Netpbm ---
        ePbm,
        ePbmRaw,
        ePgm,
        ePgmRaw,
        ePpm,
        ePpmRaw,

        // --- Other image formats ---
        eKoala,
        eIff,
        eMng,
        ePcd,
        ePcx,
        eRas,
        eWbmp,
        eCut,
        eXbm,
        eXpm,
        eFaxG3,
        eSgi,
        eJ2k,
        eJp2,
        ePfm,
        ePict,
        eRaw,

        // --- GPU / engine-relevant ---
        eDds,
        eKtx,

        // --- Media ---
        eMp4,
        eMp3,
        eWav,

        // Font
        eTtf,
        eOtf,
        eWoff,

        // Shader
        eSlang,
        eSprv,
        eGlsl,
        eHlsl,

        eFrag,
        eVert,

        // Data transfer format
        eJson,
        eXml,

        // Config files
        eIni,
        eToml,
        eCmake,

        /** Github */
        eGitignore,

        // 3D Models
        eGltf,
        eGlb,
        eFbx,
        eObj,
        eBlend,
        eDae,

        /** Text */
        eMarkdown,

        // Code
        eC_Source,
        eC_Header,
        eCpp_Source,
        eCpp_Header,
        ePython,
        eLua,
        eCSharp,

        // Mikoto formats
        eMikoto_Scene,
        eMikoto_Project,
        eMikoto_Material,
        eMikoto_Particle,

        eKtx2,
        eJavaScript,
        ePdf,
        ePlainText,
        eSubtitle,
        eCSharpProject,
        eMikoto_Prefab,
        eMikoto_Animation,
        eMikoto_ScriptGraph,
        eMikoto_MaterialFunction,
        eMikoto_ParameterCollection,
        eMikoto_AnimationGraph,
        eMikoto_AnimationRig,
        eMikoto_Sequence,
    };

    auto OpenInExplorer( const Path& path ) -> void;

    /** Asks the desktop to open a UTF-8 URL with its registered handler. */
    auto OpenInBrowser( eastl::string_view url ) -> void;

    /**
     * An empty editor path selects VS Code; "Visual Studio" selects the Windows
     * solution launcher; otherwise use the chosen executable.
     */
    MKT_NODISCARD auto OpenInTextEditor( const Path& path, const Path& editor = {} ) -> bool;

    /**
     * Writes text to a file unless the file already holds exactly that text.
     *
     * An unchanged file keeps its modification time, so a save that changed nothing does not
     * wake file watchers or caches keyed on that time ( thumbnails, hot reload ).
     * @return True when the file was written, false when it already matched.
     */
    auto WriteTextIfChanged( const Path& path, eastl::string_view text ) -> bool;

    /**
     * Replaces a file in one step, creating its folder: readers see the old file or the
     * new one, never half of it.
     * @return False when it could not be written; the old file is then left as it was.
     */
    MKT_NODISCARD auto ReplaceFileContents( const Path& path, const void* data, core::usize sizeBytes ) -> bool;

    /** What is free on the drive @p path lies on, in bytes; the path itself need not exist. Zero when the system doesn't say. */
    MKT_NODISCARD auto GetFreeDriveSpace( const Path& path ) -> core::u64;

    MKT_NODISCARD auto IsRegularFile(const Path& path) -> bool;
    MKT_NODISCARD auto IsDirectory(const Path& path) -> bool;

    /** Process current working directory (absolute) */
    MKT_NODISCARD auto GetProcessPath() -> Path;

    /** What belongs to the user and not to a project, such as the editor's preferences: %APPDATA%/Mikoto, or ~/.config/Mikoto. */
    MKT_NODISCARD auto GetSettingsDirectory() -> std::filesystem::path;

    MKT_NODISCARD auto StripFileName(eastl::string_view path) -> eastl::string;

    MKT_NODISCARD auto GetGetAbsolutePath( std::string_view path ) -> Path;
    MKT_NODISCARD auto GetGetAbsolutePath( const Path& path ) -> Path;
    MKT_NODISCARD auto GetGetAbsolutePathString( std::string_view path ) -> std::string;
    MKT_NODISCARD auto GetGetAbsolutePathString( const Path& path ) -> std::string;

    /** Creates parent directories if they do not exist */
    MKT_NODISCARD auto CreateIfNotExistsDirectory(const Path& path) -> bool;

    MKT_NODISCARD auto GetFileTypeName(FileType type) -> eastl::string_view;
    MKT_NODISCARD auto GetFileTypeDisplayName(FileType type) -> eastl::string_view;
    MKT_NODISCARD auto InferFileTypeFromExtension(eastl::string_view extension) -> FileType;

    MKT_NODISCARD auto InferFileTypeFromPath( const Path& path ) -> FileType;

    MKT_NODISCARD auto IsAbsolutePath(const Path& path) -> bool;
    MKT_NODISCARD auto IsRelativePath(const Path& path) -> bool;

    MKT_NODISCARD auto IsAudioFile( const std::filesystem::path& path ) -> bool;
    MKT_NODISCARD auto IsFontFile( const std::filesystem::path& path ) -> bool;
    MKT_NODISCARD auto IsVideoFile( const std::filesystem::path& path ) -> bool;

    /** A line of a file dialog's type list, such as "Images" and "*.png". */
    struct FileDialogPair {
        eastl::string mDescription{};
        eastl::string mPattern{};
    };

    /** The buttons of a message box. */
    enum class PopUpChoice {
        eOk = 0,
        eOkCancel,
        eYesNo,
        eYesNoCancel,
        eRetryCancel,
        eAbortRetryIgnore,
    };

    /** The icon of a message box. */
    enum class PopUpIcon {
        eInfo = 0,
        eWarning,
        eError,
        eQuestion,
    };

    MKT_NODISCARD auto OpenFolderDialog() -> Path;

    MKT_NODISCARD auto OpenFileDialog( std::initializer_list<FileDialogPair> filters ) -> Path;
    /**
     * Opens the native Save dialog.
     * @param defaultName Suggested filename, including its extension.
     * @param filters File types shown by the dialog.
     * @param initialDirectory Starting folder; empty uses the platform default.
     * @return Chosen path, or an empty path when cancelled.
     */
    MKT_NODISCARD auto SaveFileDialog( eastl::string_view defaultName, std::initializer_list<FileDialogPair> filters,
        const Path& initialDirectory = {} ) -> Path;

    /** 1s timeout default, hangs calling thread on the popup for timeout milliseconds or until OK button is clicked */
    auto DisplayPopUp( eastl::string_view title, eastl::string_view message, PopUpChoice choice, PopUpIcon icon, core::i32 timeOut = 1000 ) -> void;
}

#endif// MIKOTO_FILESYSTEM_FILE_SYSTEM_HH
