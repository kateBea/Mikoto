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

#ifndef MIKOTO_PROJECT_EXPORT_PROGRESS_HH
#define MIKOTO_PROJECT_EXPORT_PROGRESS_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Project/ExportSettings.hh>

namespace mikoto::project {

    /** What is done for a game, in this order. */
    enum class ExportStep : core::u8 {
        eScripts, /**< everything is checked */
        eScenes,
        eTextures,
        eShaders,
        eWindows, /**< the player joins, and the files are packed */
        eLinux,
        eAndroid,
        eCount,
    };

    inline constexpr core::u32 kExportStepCount{ static_cast<core::u32>( ExportStep::eCount ) };

    struct ExportProgress {
        ExportStep mStep{};
        core::u32 mDone{};
        core::u32 mTotal{}; /**< 0 while nobody knows */
    };

    /** Hears how far an export is. */
    using ExportListener = eastl::function<void( const ExportProgress &progress )>;

    MKT_NODISCARD auto GetExportStep( ExportSystem system ) -> ExportStep;

    /** The line that the player prints for the editor, such as "##textures 23 64". */
    MKT_NODISCARD auto WriteExportProgress( const ExportProgress &progress ) -> eastl::string;
    /** Nothing for any other line. */
    MKT_NODISCARD auto ReadExportProgress( eastl::string_view line ) -> eastl::optional<ExportProgress>;
}// namespace mikoto::project

#endif// MIKOTO_PROJECT_EXPORT_PROGRESS_HH
