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

#ifndef MIKOTO_ASSETS_UTILITY_HH
#define MIKOTO_ASSETS_UTILITY_HH

#include <atomic>

#include <EASTL/functional.h>
#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

#include <Assets/Asset.hh>

namespace mikoto::asset {

    /**
     * Finds external files needed to import an asset, without creating runtime resources.
     * glTF uses fastgltf buffer/image URIs; Assimp models include opened sidecars and textures.
     * Embedded data and the source itself are excluded. Single-file assets return an empty list.
     * @param path Asset source to inspect. Missing buffers fail the query; missing textures are left out, with a warning.
     * @return Unique absolute dependency paths, sorted for deterministic copying.
     */
    MKT_NODISCARD auto GetAssetDependencies( const filesystem::Path &path ) -> eastl::vector<filesystem::Path>;

    /** How far MakeAssetProjectLocal has copied. Any thread. */
    struct AssetCopyProgress {
        std::atomic<core::u64> mTotal{}; /**< bytes; 0 until all files are known, and when there is nothing to copy */
        std::atomic<core::u64> mCopied{};
        std::atomic<bool> mIsCancelled{}; /**< set it to stop: the copy so far goes, and the call throws */
    };

    /**
     * Copies a source and its dependency closure into a type-specific project asset folder.
     * Relative layout is preserved; absolute model references receive local remappings.
     * Existing files are never overwritten. An already self-contained project asset is reused, and so is an
     * earlier copy whose files haven't changed since.
     * Call from an import worker: discovery and copying perform blocking file IO.
     * @param path Source asset to copy.
     * @param assetsDirectory Project Assets directory.
     * @param type Destination category, such as Models, Animations, Audio or Textures.
     * @param name The new folder's name; the file's by default. A number follows a name that is taken.
     * @param progress Told how far the copy is, if there is one.
     * @return Absolute path of the project-local source.
     */
    MKT_NODISCARD auto MakeAssetProjectLocal( const filesystem::Path &path,
        const filesystem::Path &assetsDirectory, AssetType type, eastl::string_view name = {}, AssetCopyProgress *progress = nullptr ) -> filesystem::Path;

    /** What CopyAssetInto will copy, in bytes. Reads the files, so call it from a worker. */
    MKT_NODISCARD auto GetAssetCopyBytes( const filesystem::Path &path ) -> core::u64;

    /**
     * Copies a file into a folder under its own name, with a number behind it if that is taken. A model that needs
     * other files gets a folder of its own with all of them, and a folder is copied whole.
     * Call from a worker. What was copied goes again if the copy fails or is cancelled.
     * @param progress Counts the bytes; its total is the caller's, from GetAssetCopyBytes.
     * @return The copy: the file itself, also for a model in a folder of its own.
     */
    MKT_NODISCARD auto CopyAssetInto( const filesystem::Path &path, const filesystem::Path &folder, AssetCopyProgress &progress ) -> filesystem::Path;

    /** Resolves source references, including project-local remappings of authored absolute paths. */
    class AssetDependencyResolver final {
    public:
        explicit AssetDependencyResolver( const filesystem::Path &source );

        /**
         * Resolves a model's external reference; missing textures can fall back beside the model.
         * @param reference Authored relative or absolute file path.
         * @return Resolved absolute file path; existence remains the caller's responsibility.
         */
        MKT_NODISCARD auto GetPath( const filesystem::Path &reference ) const -> filesystem::Path;

    private:
        filesystem::Path mSource{};
        ankerl::unordered_dense::map<eastl::string, filesystem::Path> mRemappedFiles{};
    };

    /**
     * Configures the shared import/texture-compression CPU budget before its first use.
     * Zero leaves three logical processors available to the editor, with a minimum of one worker.
     * @param count Requested worker count; zero selects the default hardware budget.
     */
    auto SetImportWorkerCount( core::u32 count ) -> void;

    /**
     * Queries the resolved import-worker budget.
     * @returns Configured worker count without starting the pool.
     */
    MKT_NODISCARD auto GetImportWorkerCount() -> core::u32;

    /**
     * Processes independent indexed results and joins before returning. The calling thread works along, so it never
     * waits for workers that are busy with something else.
     * Nested work executes inline: texture jobs may compress blocks without spawning another
     * pool or blocking all workers waiting for their own children. The caller owns all inputs
     * and preallocates result slots; jobs must not append to shared containers.
     * @param count Number of independent jobs, indexed from zero through count - 1.
     * @param job Callback for one index; inputs and result slots must remain valid until completion.
     */
    auto RunImportJobs( core::usize count, const eastl::function<void( core::usize )>& job ) -> void;

    /**
     * The same for jobs that take long or wait, such as cutting the meshes of a model: they get threads of their own,
     * which end with them, and leave the shared workers to everything else.
     */
    auto RunLongImportJobs( core::usize count, const eastl::function<void( core::usize )>& job ) -> void;

    /** While one lives, its thread does import jobs itself instead of handing them to the workers. */
    class SerialImportScope final {
    public:
        SerialImportScope();

        DISABLE_COPY_AND_MOVE_FOR( SerialImportScope );

        ~SerialImportScope();

    private:
        bool mWasInside{};
    };

    /**
     * Checks whether an extension or file type identifies a supported image.
     * @param path Source file path.
     * @returns True for a supported image extension or type.
     */
    MKT_NODISCARD auto IsFileImage( const filesystem::Path& path ) -> bool;

    /**
     * Checks whether an extension or file type identifies a supported image.
     * @param type Filesystem file type to classify.
     * @returns True for a supported image extension or type.
     */
    MKT_NODISCARD auto IsFileImage( filesystem::FileType type ) -> bool;

    /**
     * Checks whether an extension or file type identifies a supported model.
     * @param path Source file path.
     * @returns True for a supported model extension or type.
     */
    MKT_NODISCARD auto IsFileModel( const filesystem::Path& path ) -> bool;

    /**
     * Checks whether an extension or file type identifies a supported model.
     * @param type Filesystem file type to classify.
     * @returns True for a supported model extension or type.
     */
    MKT_NODISCARD auto IsFileModel( filesystem::FileType type ) -> bool;

    /**
     * Checks for Mikoto's scene-file extension.
     * @param path Source file path.
     * @returns True for a Mikoto scene path.
     */
    MKT_NODISCARD auto IsFileScene( const filesystem::Path& path ) -> bool;

    /**
     * Checks for a supported audio-file extension.
     * @param path Source file path.
     * @returns True for a supported audio path.
     */
    MKT_NODISCARD auto IsFileAudio( const filesystem::Path& path ) -> bool;

    /** Checks for a supported video-file extension. */
    MKT_NODISCARD auto IsFileVideo( const filesystem::Path& path ) -> bool;

    /**
     * Checks for a supported font-file extension.
     * @param path Source file path.
     * @returns True for a supported font path.
     */
    MKT_NODISCARD auto IsFileFont( const filesystem::Path& path ) -> bool;

    /**
     * Checks for Mikoto's material-file extension.
     * @param path Source file path.
     * @returns True for a material path.
     */
    MKT_NODISCARD auto IsFileMaterial( const filesystem::Path& path ) -> bool;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_UTILITY_HH
