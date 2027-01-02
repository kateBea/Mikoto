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

#ifndef MIKOTO_APPLICATION_SHADER_FILES_HH
#define MIKOTO_APPLICATION_SHADER_FILES_HH

#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** A shader file of the project: what its text tells without a compiler. */
    struct ShaderFile {
        filesystem::Path mPath{};
        eastl::string mName{}; /**< without its extension */

        /** Another file includes it. Such a file often doesn't compile on its own. */
        bool mIsPart{};

        /** It takes its corners from a mesh, so without one it has nothing to draw. */
        bool mDrawsMesh{};

        // When it was read, and which files it names.
        std::filesystem::file_time_type mSaved{};
        eastl::vector<std::filesystem::path> mIncludes{};
    };

    /** The project's shader files, by name. */
    class ShaderFiles final {
    public:
        /** Looks again every few seconds, and reads only the files that were saved meanwhile. */
        auto Update() -> void;

        /** Looks again at the next update. */
        auto Refresh() -> void;

        MKT_NODISCARD auto GetFiles() const -> const eastl::vector<ShaderFile> & { return mFiles; }

        /** @return Null for a file that isn't one of the project's. */
        MKT_NODISCARD auto Find( const filesystem::Path &path ) const -> const ShaderFile *;

        /** The folder they were looked for in. */
        MKT_NODISCARD auto GetFolder() const -> const filesystem::Path & { return mFolder; }

        /** Where a new one of this name goes. */
        MKT_NODISCARD static auto GetNewPath( const eastl::string &name ) -> filesystem::Path;

    private:
        filesystem::Path mFolder{};
        eastl::vector<ShaderFile> mFiles{};
        core::f64 mNextLook{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SHADER_FILES_HH
