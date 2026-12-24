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

#ifndef MIKOTO_RENDERER_RHI_CRASH_DIAGNOSTICS_HH
#define MIKOTO_RENDERER_RHI_CRASH_DIAGNOSTICS_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::renderer::rhi {

    /** What a GPU crash leaves behind. */
    enum struct CrashDiagnosticsLevel : core::u8 {
        eOff,
        /** A report with the driver's fault data and the last passes each queue reached. */
        eBasic,
        /** Also NVIDIA's crash dump with the shader and its line, when built with the Aftermath SDK. */
        eFull
    };

    /** The short version of a report, for the message the user sees. */
    struct CrashSummary {
        eastl::string mFault{};

        // Empty when nothing says so.
        eastl::string mPass{};
        eastl::string mShader{};

        filesystem::Path mReport{};
    };

    /** Appends lines to the report. Called while the device is lost: it may not use the GPU. */
    using CrashReportSection = eastl::function<void( eastl::string& )>;

    /**
     * What the device knows when it is lost, whichever tool is underneath.
     *
     * Passes need nothing: ICommandList::BeginDebugLabel is also the crash marker.
     */
    class ICrashDiagnostics {
    public:
        /** Lets a dump name this shader. Once per shader object, with the binary the driver gets. */
        virtual auto RegisterShader( eastl::span<const core::ubyte> binary, eastl::string_view name ) -> void = 0;

        /** Adds @p section to every report under @p name, in place of an earlier one of that name. */
        virtual auto SetReportSection( eastl::string_view name, CrashReportSection section ) -> void = 0;
        virtual auto RemoveReportSection( eastl::string_view name ) -> void = 0;

        /** Set once the device was lost and its report written. */
        MKT_NODISCARD virtual auto GetSummary() const -> eastl::optional<CrashSummary> = 0;

        MKT_NODISCARD virtual auto GetReportDirectory() const -> filesystem::Path = 0;

        virtual ~ICrashDiagnostics() = default;
    };
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_CRASH_DIAGNOSTICS_HH
