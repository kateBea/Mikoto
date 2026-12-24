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

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Rhi/CrashLog.hh>

namespace mikoto::renderer::rhi {

    static auto GetUtcTime( std::chrono::system_clock::time_point time ) -> std::tm {
        const auto seconds{ std::chrono::system_clock::to_time_t( time ) };
        std::tm utc{};
#if defined( _WIN32 )
        gmtime_s( &utc, &seconds );
#else
        gmtime_r( &seconds, &utc );
#endif
        return utc;
    }

    auto CrashLog::AddMarker( eastl::string_view name ) -> Marker {
        std::scoped_lock lock{ mMutex };

        if ( mLabels.empty() ) {
            mLabels.resize( kLabelCount );
        }

        const auto marker{ mNextMarker++ };
        auto& label{ mLabels[marker % kLabelCount] };
        label.mMarker = marker;
        label.mName = name;

        return marker;
    }

    auto CrashLog::GetMarkerName( Marker marker ) const -> eastl::string {
        std::scoped_lock lock{ mMutex };
        const auto serial{ marker & ~kEndBit };

        if ( mLabels.empty() || mLabels[serial % kLabelCount].mMarker != serial ) {
            return {};
        }

        return mLabels[serial % kLabelCount].mName;
    }

    auto CrashLog::Submit( QueueType queue, eastl::span<const Marker> markers ) -> void {
        std::scoped_lock lock{ mMutex };
        auto& history{ mHistory[queue] };
        history.insert( history.end(), markers.begin(), markers.end() );

        if ( history.size() > kHistoryLength ) {
            history.erase( history.begin(), history.end() - kHistoryLength );
        }
    }

    auto CrashLog::SetSection( eastl::string_view name, CrashReportSection section ) -> void {
        std::scoped_lock lock{ mMutex };
        mSections[eastl::string{ name }] = eastl::move( section );
    }

    auto CrashLog::RemoveSection( eastl::string_view name ) -> void {
        std::scoped_lock lock{ mMutex };
        mSections.erase( eastl::string{ name } );
    }

    auto CrashLog::MakeStem() -> eastl::string {
        const auto now{ std::chrono::system_clock::now() };
        const auto utc{ GetUtcTime( now ) };
        const auto milliseconds{ std::chrono::duration_cast<std::chrono::milliseconds>( now.time_since_epoch() ).count() % 1000 };

        std::ostringstream text{};
        text << "gpu-crash-" << std::put_time( &utc, "%Y-%m-%d_%H-%M-%S" ) << '-' << std::setw( 3 ) << std::setfill( '0' ) << milliseconds;

        return eastl::string{ text.str().c_str() };
    }

    auto CrashLog::GetDirectory() -> std::filesystem::path {
        const auto fallback{ std::filesystem::temp_directory_path() / "Mikoto" / "CrashReports" };
        auto directory{ fallback };

        // No project may be open when the device is lost, so the folder is the user's.
#if defined( _WIN32 )
        if ( const auto* localAppData{ _wgetenv( L"LOCALAPPDATA" ) }; localAppData && *localAppData ) {
            directory = std::filesystem::path{ localAppData } / L"Mikoto" / L"CrashReports";
        }
#else
        if ( const auto* stateHome{ std::getenv( "XDG_STATE_HOME" ) }; stateHome && *stateHome ) {
            directory = std::filesystem::path{ stateHome } / "Mikoto" / "CrashReports";
        }
        else if ( const auto* home{ std::getenv( "HOME" ) }; home && *home ) {
            // https://specifications.freedesktop.org/basedir-spec/latest/
            directory = std::filesystem::path{ home } / ".local" / "state" / "Mikoto" / "CrashReports";
        }
#endif
        std::error_code error{};
        std::filesystem::create_directories( directory, error );

        if ( error ) {
            std::filesystem::create_directories( fallback );
            return fallback;
        }

        return directory;
    }

    auto CrashLog::GetQueueName( QueueType queue ) -> eastl::string_view {
        switch ( queue ) {
            case QueueType::eGraphics:
                return "Graphics";
            case QueueType::eCompute:
                return "Compute";
            case QueueType::eTransfer:
                return "Transfer";
            case QueueType::eVideoDecode:
                return "Video decode";
            case QueueType::eVideoEncode:
                return "Video encode";
            case QueueType::ePresent:
                return "Present";
            default:
                return "Unknown";
        }
    }

    auto CrashLog::GetStateName( PassState state ) -> eastl::string_view {
        switch ( state ) {
            case PassState::eFinished:
                return "finished ";
            case PassState::eRunning:
                return "RUNNING  ";
            case PassState::eWaiting:
                return "waiting  ";
            case PassState::eSubmitted:
                break;
        }

        return "submitted";
    }

    // Walks the queue's markers in submission order. What lies before the last marker the GPU left
    // behind is finished, what lies after the last one it entered never started.
    auto CrashLog::GetPasses( QueueType queue, const QueueProgress& progress ) const -> eastl::vector<Pass> {
        std::scoped_lock lock{ mMutex };
        const auto found{ mHistory.find( queue ) };
        eastl::vector<Pass> passes{};

        if ( found == mHistory.end() ) {
            return passes;
        }

        const auto& markers{ found->second };
        const auto indexOf{ [&]( Marker marker ) {
            return static_cast<core::usize>( eastl::distance( markers.begin(), eastl::find( markers.begin(), markers.end(), marker ) ) );
        } };

        const bool known{ progress.mStarted != kNoMarker || progress.mFinished != kNoMarker };
        const auto finished{ progress.mFinished == kNoMarker ? 0 : indexOf( progress.mFinished ) };
        const auto started{ eastl::max( finished, progress.mStarted == kNoMarker ? core::usize{} : indexOf( progress.mStarted ) ) };
        ankerl::unordered_dense::map<Marker, core::usize> open{};
        core::u32 depth{};

        for ( core::usize index{}; index < markers.size(); ++index ) {
            const auto serial{ markers[index] & ~kEndBit };

            if ( ( markers[index] & kEndBit ) == 0 ) {
                const auto state{ !known ? PassState::eSubmitted : index <= started ? PassState::eRunning : PassState::eWaiting };
                open[serial] = passes.size();
                passes.push_back( { .mMarker = serial, .mDepth = depth, .mState = state } );
                ++depth;
                continue;
            }

            // The oldest begin markers may have left the history.
            if ( const auto begin{ open.find( serial ) }; begin != open.end() ) {
                --depth;

                if ( known && index <= finished ) {
                    passes[begin->second].mState = PassState::eFinished;
                }
            }
        }

        return passes;
    }

    auto CrashLog::DescribeQueue( QueueType queue, const QueueProgress& progress, eastl::string& stoppedAt ) const -> eastl::string {
        const auto passes{ GetPasses( queue, progress ) };

        if ( passes.empty() ) {
            return {};
        }

        // The innermost label that began and did not end.
        core::usize stopped{ passes.size() };

        for ( core::usize index{}; index < passes.size(); ++index ) {
            if ( passes[index].mState == PassState::eRunning ) {
                stopped = index;
            }
        }

        const bool found{ stopped != passes.size() };
        const auto center{ found ? stopped : passes.size() - 1 };
        const auto first{ center - eastl::min( center, kPassesBefore ) };
        const auto last{ eastl::min( passes.size() - 1, center + kPassesAfter ) };

        eastl::string text{ string::Format( "\n{} queue, last passes\n", GetQueueName( queue ) ) };

        for ( auto index{ first }; index <= last; ++index ) {
            const auto& pass{ passes[index] };
            const auto name{ GetMarkerName( pass.mMarker ) };
            const eastl::string indent( pass.mDepth * 2, ' ' );
            text += string::Format( "  {}  {}{}{}\n", GetStateName( pass.mState ), indent, name.empty() ? "(name lost)" : name.c_str(),
                index == stopped ? "          <- stopped here" : "" );

            if ( index == stopped ) {
                stoppedAt = name;
            }
        }

        return text;
    }

    auto CrashLog::WriteReport( const ReportInfo& info, eastl::string_view stem ) -> CrashSummary {
        MKT_BEGIN_PROFILER();
        CrashSummary summary{ .mFault = info.mFault, .mPass = info.mPass, .mShader = info.mShader };
        const auto now{ GetUtcTime( std::chrono::system_clock::now() ) };
        const auto path{ GetDirectory() / ( std::string{ stem.data(), stem.size() } + ".txt" ) };

        std::ofstream report{ path, std::ios::out | std::ios::trunc };

        if ( !report ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot create the GPU crash report." );
        }

        const auto write{ [&]( const eastl::string& text ) {
            report.write( text.data(), static_cast<std::streamsize>( text.size() ) );

            // Every part counts on its own: collecting the next one can fail.
            report.flush();
        } };

        report << "Mikoto GPU crash report\nUTC: " << std::put_time( &now, "%Y-%m-%d %H:%M:%S" ) << '\n';
        write( string::Format( "GPU: {}, {}\nDriver: {}\nFault: {}\nSeen at: {} ({}:{})\n", info.mGpu, info.mApi, info.mDriver, info.mFault,
            info.mOperation, info.mLocation.file_name(), info.mLocation.line() ) );

        // The queue that stopped names the pass; the graphics queue goes first, as most work is there.
        eastl::vector<QueueType> queues{};
        {
            std::scoped_lock lock{ mMutex };

            for ( const auto& [queue, history]: mHistory ) {
                queues.push_back( queue );
            }
        }

        eastl::sort( queues.begin(), queues.end(), []( QueueType left, QueueType right ) {
            return ( left == QueueType::eGraphics ) > ( right == QueueType::eGraphics );
        } );

        for ( const auto queue: queues ) {
            QueueProgress progress{ .mQueue = queue };

            for ( const auto& candidate: info.mProgress ) {
                if ( candidate.mQueue == queue ) {
                    progress = candidate;
                }
            }

            eastl::string stoppedAt{};
            write( DescribeQueue( queue, progress, stoppedAt ) );

            if ( summary.mPass.empty() ) {
                summary.mPass = stoppedAt;
            }
        }

        if ( !info.mShader.empty() ) {
            write( string::Format( "\nShader: {}\n", info.mShader ) );
        }

        if ( !info.mDump.empty() ) {
            write( string::Format( "\nDump: {} (opens in NVIDIA Nsight Graphics)\n", info.mDump.filename().string().c_str() ) );
        }

        if ( !info.mDetails.empty() ) {
            write( string::Format( "\n{}", info.mDetails ) );
        }

        // Copied, so that a section may remove itself.
        decltype( mSections ) sections{};
        {
            std::scoped_lock lock{ mMutex };
            sections = mSections;
        }

        for ( const auto& [name, section]: sections ) {
            eastl::string text{};
            section( text );
            write( string::Format( "\n{}\n{}", name, text ) );
        }

        report.close();
        summary.mReport = filesystem::Path{ path };

        return summary;
    }
}// namespace mikoto::renderer::rhi
