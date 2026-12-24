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

#include <cstdio>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/CrashReporter.hh>

namespace mikoto::renderer::rhi {

    CrashReporter::CrashReporter( GraphicsAPI api, CrashDiagnosticsLevel level )
        : mApi{ api },
          mLevel{ level },
          mAftermath{ mLog } {
    }

    auto CrashReporter::Start() -> void {
        MKT_BEGIN_PROFILER();

        if ( mLevel == CrashDiagnosticsLevel::eFull && ( mApi == GraphicsAPI::eVulkan || mApi == GraphicsAPI::eD3D12 ) ) {
            ( void )mAftermath.Start( mApi );
        }

        MKT_CORE_LOGGER_INFO( "GPU crash reports: {}{}.", IsEnabled() ? "on" : "off", mAftermath.IsActive() ? ", with Nsight Aftermath dumps" : "" );
    }

    auto CrashReporter::RegisterShader( eastl::span<const core::ubyte> binary, eastl::string_view name ) -> void {
        mAftermath.RegisterShader( binary, name );
    }

    auto CrashReporter::SetReportSection( eastl::string_view name, CrashReportSection section ) -> void {
        mLog.SetSection( name, eastl::move( section ) );
    }

    auto CrashReporter::RemoveReportSection( eastl::string_view name ) -> void {
        mLog.RemoveSection( name );
    }

    auto CrashReporter::Report( eastl::string_view operation, const std::source_location& location, const CollectFunction& collect ) noexcept -> void {
        try {
            const std::scoped_lock lock{ mReportMutex };

            if ( mDeviceLost.exchange( true, std::memory_order_acq_rel ) || !IsEnabled() ) {
                return;
            }

            CrashLog::ReportInfo info{ .mOperation = operation, .mLocation = location };
            auto stem{ CrashLog::MakeStem() };

            // The driver writes the dump while the device is still there to be asked.
            if ( auto dump{ mAftermath.WaitForDump() } ) {
                info.mDump = dump->mFile;
                info.mShader = dump->mShader;
                stem = dump->mFile.stem().string().c_str();
            }

            collect( info, stem );
            mSummary = mLog.WriteReport( info, stem );

            MKT_CORE_LOGGER_ERROR( "The GPU device was lost{}{}. Report: {}", mSummary->mPass.empty() ? "" : " in ", mSummary->mPass, mSummary->mReport.GetPath() );
        } catch ( ... ) {
            std::fputs( "Mikoto: could not finish the GPU crash report.\n", stderr );
        }
    }

    auto CrashReporter::WaitForReport() -> void {
        const std::scoped_lock lock{ mReportMutex };
    }

    auto CrashReporter::IsEnabled() const -> bool {
        return mLevel != CrashDiagnosticsLevel::eOff;
    }

    auto CrashReporter::IsDeviceLost() const noexcept -> bool {
        return mDeviceLost.load( std::memory_order_acquire );
    }

    auto CrashReporter::GetLog() -> CrashLog& {
        return mLog;
    }

    auto CrashReporter::GetAftermath() -> AftermathTracker& {
        return mAftermath;
    }

    auto CrashReporter::GetSummary() const -> eastl::optional<CrashSummary> {
        const std::scoped_lock lock{ mReportMutex };
        return mSummary;
    }

    auto CrashReporter::GetReportDirectory() const -> filesystem::Path {
        return filesystem::Path{ CrashLog::GetDirectory() };
    }

    auto CrashLabels::Begin( CrashReporter& reporter, eastl::string_view name ) -> CrashLog::Marker {
        const auto marker{ reporter.IsEnabled() ? reporter.GetLog().AddMarker( name ) : CrashLog::kNoMarker };
        mOpen.push_back( marker );

        if ( marker != CrashLog::kNoMarker ) {
            mMarkers.push_back( marker );
        }

        return marker;
    }

    auto CrashLabels::End() -> CrashLog::Marker {
        if ( mOpen.empty() ) {
            return CrashLog::kNoMarker;
        }

        const auto marker{ mOpen.back() };
        mOpen.pop_back();

        if ( marker == CrashLog::kNoMarker ) {
            return marker;
        }

        mMarkers.push_back( marker | CrashLog::kEndBit );
        return mMarkers.back();
    }

    auto CrashLabels::Clear() -> void {
        mOpen.clear();
        mMarkers.clear();
    }

    auto CrashLabels::GetMarkers() const -> eastl::span<const CrashLog::Marker> {
        return mMarkers;
    }
}// namespace mikoto::renderer::rhi
