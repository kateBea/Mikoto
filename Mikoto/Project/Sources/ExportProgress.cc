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

#include <charconv>

#include <EASTL/array.h>

#include <Core/String.hh>

#include <Project/ExportProgress.hh>

namespace mikoto::project {

    static constexpr eastl::string_view kMark{ "##" };
    static constexpr eastl::array<core::cstr, kExportStepCount> kStepNames{ "scripts", "scenes", "textures", "shaders", "windows", "linux", "android" };

    auto GetExportStep( const ExportSystem system ) -> ExportStep {
        switch ( system ) {
            case ExportSystem::eWindows:
                return ExportStep::eWindows;
            case ExportSystem::eAndroid:
                return ExportStep::eAndroid;
            default:
                return ExportStep::eLinux;
        }
    }

    auto WriteExportProgress( const ExportProgress &progress ) -> eastl::string {
        return string::Format( "{}{} {} {}", kMark, kStepNames[static_cast<core::usize>( progress.mStep )], progress.mDone, progress.mTotal );
    }

    auto ReadExportProgress( eastl::string_view line ) -> eastl::optional<ExportProgress> {
        if ( !line.starts_with( kMark ) ) {
            return {};
        }

        line.remove_prefix( kMark.size() );

        for ( core::u32 step{}; step < kExportStepCount; ++step ) {
            const eastl::string_view name{ kStepNames[step] };

            if ( !line.starts_with( name ) || line.size() <= name.size() || line[name.size()] != ' ' ) {
                continue;
            }

            ExportProgress progress{ .mStep = static_cast<ExportStep>( step ) };
            const auto *end{ line.data() + line.size() };
            const auto done{ std::from_chars( line.data() + name.size() + 1, end, progress.mDone ) };

            if ( done.ec != std::errc{} || done.ptr == end || std::from_chars( done.ptr + 1, end, progress.mTotal ).ec != std::errc{} ) {
                return {};
            }

            return progress;
        }

        return {};
    }
}// namespace mikoto::project
