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

#include <array>
#include <cmath>
#include <mutex>
#include <string>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <unordered_map>

#include <EASTL/string.h>
#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtx/common.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/SystemStats.hh>

#include <Logging/Logger.hh>

#include <Memory/Allocator.hh>
#include <Memory/MemoryProfiler.hh>

#include <Platform/Windows/Windows.hh>

#if defined( __linux__ )
#include <unistd.h>
#endif

namespace mikoto::core {


#if defined( _WIN32 ) && defined( _MSC_VER )

#include <Pdh.h>
#include <PdhMsg.h>
#include <Psapi.h>

    MKT_NODISCARD static auto ReadCpuName() -> eastl::string {
        MKT_BEGIN_PROFILER();
        // https://stackoverflow.com/questions/4443864/how-do-i-get-hardware-info-such-as-cpu-name-total-ram-etc-with-vb6
        core::i32 cpuInfo[4]{ -1 };

        // 0x40 + 1 because some strings are
        // not guaranteed to be null terminated
        char cpuBrandString[0x41]{};

        __cpuid( cpuInfo, 0x80000000 );

        unsigned int nExIds{ ( unsigned int )cpuInfo[0] };

        if ( nExIds >= 0x80000004 ) {
            int cpuData[4];
            __cpuid( cpuData, 0x80000002 );
            std::memcpy( cpuBrandString, cpuData, MKT_SIZEOF( cpuData ) );

            __cpuid( cpuData, 0x80000003 );
            std::memcpy( cpuBrandString + 16, cpuData, MKT_SIZEOF( cpuData ) );

            __cpuid( cpuData, 0x80000004 );
            std::memcpy( cpuBrandString + 32, cpuData, MKT_SIZEOF( cpuData ) );
        }

        return { cpuBrandString };
    }

    static auto GetProcessMemoryUsage() -> double {
        MKT_BEGIN_PROFILER();
        PROCESS_MEMORY_COUNTERS pmc{};

        // GetProcessMemoryInfo is a macro
        if ( GetProcessMemoryInfo( GetCurrentProcess(), &pmc, sizeof( pmc ) ) ) {
            return core::as<core::f64>( pmc.WorkingSetSize );
        }

        return 0.0;
    }

    static auto GetCpuUsageWindows( ULARGE_INTEGER& lastIdleTime,
        ULARGE_INTEGER& lastKernelTime,
        ULARGE_INTEGER& lastUserTime ) -> double {
        MKT_BEGIN_PROFILER();
        FILETIME idleTime, kernelTime, userTime;

        if ( !GetSystemTimes( &idleTime, &kernelTime, &userTime ) ) {
            return 0.0;
        }

        ULARGE_INTEGER idle{}, kernel{}, user{};
        idle.LowPart = idleTime.dwLowDateTime;
        idle.HighPart = idleTime.dwHighDateTime;
        kernel.LowPart = kernelTime.dwLowDateTime;
        kernel.HighPart = kernelTime.dwHighDateTime;
        user.LowPart = userTime.dwLowDateTime;
        user.HighPart = userTime.dwHighDateTime;

        const bool firstSample = lastKernelTime.QuadPart == 0 && lastUserTime.QuadPart == 0;
        ULONGLONG sys = ( kernel.QuadPart + user.QuadPart ) - ( lastKernelTime.QuadPart + lastUserTime.QuadPart );
        ULONGLONG idleDiff = idle.QuadPart - lastIdleTime.QuadPart;

        lastIdleTime = idle;
        lastKernelTime = kernel;
        lastUserTime = user;

        if ( firstSample || sys == 0 || idleDiff > sys ) {
            return 0.0;
        }

        return 100.0 * double( sys - idleDiff ) / double( sys );
    }
#endif

#if defined( __linux__ )

    static auto ReadCpuName() -> eastl::string {
        MKT_BEGIN_PROFILER();
        std::ifstream cpuinfo( "/proc/cpuinfo" );
        std::string line{};

        while ( std::getline( cpuinfo, line ) ) {
            if ( line.rfind( "model name", 0 ) == 0 ) {
                auto pos = line.find( ':' );

                if ( pos != std::string::npos ) {
                    return line.substr( pos + 2 ).c_str();
                }
            }
        }

        return "Unknown CPU";
    }

    // Helper to read CPU usage (percentage)
    static auto ReadCpuUsage() -> double {
        MKT_BEGIN_PROFILER();
        static std::array<unsigned long long, 7> last{};
        std::array<unsigned long long, 7> current{};

        std::ifstream stat( "/proc/stat" );

        if ( !( stat >> std::ws ).good() ) {
            return 0.0;
        }

        std::string cpu;
        stat >> cpu;

        for ( auto& v: current ) {
            stat >> v;
        }

        unsigned long long idle = current[3];
        unsigned long long total = 0;

        for ( auto v: current ) {
            total += v;
        }

        unsigned long long lastIdle = last[3];
        unsigned long long lastTotal = 0;

        for ( auto v: last ) {
            lastTotal += v;
        }

        unsigned long long deltaTotal = total - lastTotal;
        unsigned long long deltaIdle = idle - lastIdle;

        last = current;

        if ( deltaTotal == 0 ) {
            return 0.0;
        }

        return 100.0 * ( 1.0 - double( deltaIdle ) / double( deltaTotal ) );
    }

    static auto GetProcessMemoryUsage() -> double {
        MKT_BEGIN_PROFILER();
        std::ifstream statm( "/proc/self/statm" );

        if ( !statm.is_open() ) {
            return 0.0;
        }

        long rssPages = 0;
        statm >> rssPages;// first field is total program size (ignore)
        statm >> rssPages;// second field is resident set size (RSS)

        long pageSize = sysconf( _SC_PAGESIZE );// in bytes
        return static_cast<double>( rssPages * pageSize );
    }

#endif

    auto SystemStats::Update( float seconds ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized || seconds < 0 ) {
            return;
        }

        mElapsedSinceUpdate += seconds;

        if ( mElapsedSinceUpdate < mUpdateFrequency ) {
            return;
        }

        mElapsedSinceUpdate = glm::fmod( mElapsedSinceUpdate, mUpdateFrequency );
        // Sampling follows the existing monitor cadence even if Stats is closed.
        // Like Godot's monitors, this avoids querying process counters per frame.
        // https://docs.godotengine.org/en/stable/classes/class_performance.html
        memory::MemoryProfiler::Sample();
#if defined( __linux__ )
        std::ifstream meminfo{ "/proc/meminfo" };

        if ( !meminfo.is_open() ) {
            return;
        }

        std::unordered_map<std::string, double> memValues{};
        std::string line{};

        while ( std::getline( meminfo, line ) ) {
            std::istringstream iss{ line };
            std::string key{};
            double value{};

            std::string unit{};

            if ( !( iss >> key >> value >> unit ) ) {
                continue;
            }

            // Remove the trailing colon from keys like "MemTotal:"
            if ( !key.empty() && key.back() == ':' ) {
                key.pop_back();
            }

            // Convert from kB to bytes
            memValues[key] = value * 1024.0;
        }

        mTotalRam = memValues["MemTotal"];
        mFreeRam = memValues.contains( "MemAvailable" ) ? memValues["MemAvailable"] : memValues["MemFree"];
        mSharedRam = memValues["Shmem"];

        // Update CPU info
        if ( mCpuName.empty() ) {
            mCpuName = ReadCpuName();
        }

        mCpuUsage = ReadCpuUsage();
        mProcessRamUsage = GetProcessMemoryUsage();
#endif

#if defined( _WIN32 ) && defined( _MSC_VER )
        MEMORYSTATUSEX memStatus{
            .dwLength = MKT_SIZEOF( memStatus )
        };

        if ( GlobalMemoryStatusEx( MKT_ADDRESSOF( memStatus ) ) ) {
            mTotalRam = core::as<core::f64>( memStatus.ullTotalPhys );
            mFreeRam = core::as<core::f64>( memStatus.ullAvailPhys );
            mSharedRam = 0.0;// Windows does not expose shared memory like Linux
        }

        mCpuUsage = GetCpuUsageWindows( mLastIdleTime, mLastKernelTime, mLastUserTime );
        mProcessRamUsage = GetProcessMemoryUsage();
#endif
    }

    auto SystemStats::Initialize() -> void {
        MKT_BEGIN_PROFILER();

        if ( mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_DEBUG( "Initializing SystemStats" );

        // No need to do this every frame, central processing unit
        // expected to be the same the entire run
#if defined( _WIN32 ) && defined( _MSC_VER )
        if ( mCpuName.empty() ) {
            mCpuName = ReadCpuName();
        }
#endif

        mIsInitialized = true;
        mElapsedSinceUpdate = 0;
#if defined( _WIN32 )
        mLastIdleTime = mLastKernelTime = mLastUserTime = {};
#endif
        Update( mUpdateFrequency );
    }

    auto SystemStats::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_DEBUG( "Shutting down SystemStats" );
        mIsInitialized = false;
        mElapsedSinceUpdate = 0;
    }

    auto SystemStats::SetUpdateFrequency( core::f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();
        mUpdateFrequency = eastl::clamp( seconds, 0.1f, 10.0f );
    }

    auto SystemStats::GetSharedRam() const -> core::f64 {
        MKT_BEGIN_PROFILER();
        return mSharedRam;
    }

    auto SystemStats::GetFreeRam() const -> core::f64 {
        MKT_BEGIN_PROFILER();
        return mFreeRam;
    }

    auto SystemStats::GetTotalRam() const -> core::f64 {
        MKT_BEGIN_PROFILER();
        return mTotalRam;
    }

    auto SystemStats::GetCpuName() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return mCpuName;
    }

    auto SystemStats::GetCpuUsage() const -> core::f64 {
        MKT_BEGIN_PROFILER();
        return mCpuUsage;
    }

    auto SystemStats::GetProcessRamUsage() const -> core::f64 {
        MKT_BEGIN_PROFILER();
        return mProcessRamUsage;
    }

}// namespace Mikoto
