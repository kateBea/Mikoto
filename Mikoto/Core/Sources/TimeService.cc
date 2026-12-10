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

#include <EASTL/ratio.h>
#include <EASTL/chrono.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <fmt/chrono.h>
#include <fmt/format.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Profiler.hh>
#include <Core/TimeService.hh>

#include <Logging/Logger.hh>

namespace mikoto::core {

    auto TimeServiceCreateInfo::WithDefaultUnit( const core::TimeUnit unit ) -> TimeServiceCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mDefaultUnit = unit;
        return *this;
    }

    TimeService::TimeService( const TimeServiceCreateInfo &option )
        : mDefaultUnits{ option.mDefaultUnit } {
    }

    auto TimeService::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        MKT_CORE_LOGGER_INFO( "Initializing TimeService..." );

        mInitTimePoint = Clock::now();

        mIsInitialized = true;
    }

    auto TimeService::Tick() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const auto now{ Clock::now() };
        mTimeStep = eastl::chrono::duration_cast<Sec>( now - mLastFrameTime ).count();
        mLastFrameTime = now;
    }

    auto TimeService::GetDefaultUnit() const -> core::TimeUnit {
        MKT_BEGIN_PROFILER();
        return mDefaultUnits;
    }

    auto TimeService::GetTimeStep( const core::TimeUnit unit ) const -> double {
        MKT_BEGIN_PROFILER();

        switch ( unit ) {
            case core::TimeUnit::eSeconds:
                return mTimeStep;
            case core::TimeUnit::eMilliseconds:
                return mTimeStep * kMilliPerSeconds;
            case core::TimeUnit::eMicroseconds:
                return mTimeStep * kMicroPerSeconds;
            case core::TimeUnit::eNanoseconds:
                return mTimeStep * kNanoPerSeconds;
        }

        return mTimeStep;
    }

    auto TimeService::GetTime( const core::TimeUnit unit ) const -> double {
        MKT_BEGIN_PROFILER();

        switch ( unit ) {
            case core::TimeUnit::eSeconds:
                return eastl::chrono::duration_cast<Sec>( Clock::now() - mInitTimePoint ).count();
            case core::TimeUnit::eMilliseconds:
                return eastl::chrono::duration_cast<Milli>( Clock::now() - mInitTimePoint ).count();
            case core::TimeUnit::eMicroseconds:
                return eastl::chrono::duration_cast<Micro>( Clock::now() - mInitTimePoint ).count();
            case core::TimeUnit::eNanoseconds:
                return eastl::chrono::duration_cast<Nano>( Clock::now() - mInitTimePoint ).count();
        }

        return eastl::chrono::duration_cast<Sec>( Clock::now() - mInitTimePoint ).count();
    }

    auto TimeService::ToString( double time, const core::TimeUnit unit ) -> eastl::string {
        MKT_BEGIN_PROFILER();
        using namespace eastl::literals::chrono_literals;

        if ( unit != core::TimeUnit::eSeconds ) {
            time = TransformToSeconds( time, unit );
        }

        std::chrono::hours hours{ core::as<core::u64>( time / kSecPerHour ) };
        std::chrono::minutes minutes{ ( core::as<core::u64>( time ) % core::as<core::u64>( kSecPerHour ) / kSecPerMin ) };
        std::chrono::seconds seconds{ ( core::as<core::u64>( time ) % core::as<core::u64>( kSecPerHour ) % kSecPerMin ) };

        return string::ConvertToEastl( fmt::format( "{:%H:%M:%S}", hours + minutes + seconds ) );
    }

    auto TimeService::TransformToSeconds( const double time, const core::TimeUnit unit ) -> double {
        MKT_BEGIN_PROFILER();

        switch ( unit ) {
            case core::TimeUnit::eMilliseconds:
                return time / kMilliPerSeconds;
            case core::TimeUnit::eMicroseconds:
                return time / kMicroPerSeconds;
            case core::TimeUnit::eNanoseconds:
                return time / kNanoPerSeconds;
            default:
                return time;
        }
    }

    auto TimeService::SetFrameBudget( core::f64 milliseconds ) -> void {
        mFrameBudget = milliseconds;
    }

    auto TimeService::GetFrameBudget() const -> core::f64 {
        return mFrameBudget;
    }

    auto TimeService::Shutdown() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mIsInitialized ) {
            return;
        }

        MKT_CORE_LOGGER_INFO( "Shutting down TimeService..." );
    }
}// namespace Mikoto