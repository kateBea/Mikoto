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

// Alembic grooms: the curves of an .abc archive become a cooked .mkgroom that a
// GroomComponent ( source: file ) reads. Editor only; the runtime reads the cooked file.

#ifndef MIKOTO_EDITOR_APPLICATION_ALEMBIC_IMPORT_HH
#define MIKOTO_EDITOR_APPLICATION_ALEMBIC_IMPORT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** The imported hair, or why it couldn't be read. */
    struct AlembicImportResult {
        filesystem::Path mGroom{};
        core::u32 mStrands{};
        eastl::vector<eastl::string> mMessages{};
    };

    /** False when the editor was built without Alembic. */
    MKT_NODISCARD auto IsAlembicSupported() -> bool;

    /** The project folder imported grooms are written to, under the project's Assets. */
    inline constexpr core::cstr kGroomFilesFolder{ "Groom Files" };

    /** Reads every curves object of an Alembic archive at its first sample, in world space, and
     * writes them as "<stem>.mkgroom" in "<projectAssets>/Groom Files" ( created when missing ), or
     * beside the archive when there is no project. Curves marked as guides ( "groom_guide", the
     * UE5 groom convention ) are left out; guides are picked from the roots instead. Widths are
     * diameters; archives larger than a few units are taken as centimetres. Throws on failure.
     */
    MKT_NODISCARD auto ImportAlembicGroom( const filesystem::Path &path, const filesystem::Path &projectAssets ) -> AlembicImportResult;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ALEMBIC_IMPORT_HH
