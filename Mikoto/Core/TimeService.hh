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

#ifndef MIKOTO_CORE_TIME_SERVICE_HH
#define MIKOTO_CORE_TIME_SERVICE_HH

#include <EASTL/ratio.h>
#include <EASTL/chrono.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Time.hh>
#include <Core/Service.hh>
#include <Core/Profiler.hh>
#include <Core/Singleton.hh>

namespace mikoto::core {

    /** Settings of the time service. */
    struct TimeServiceCreateInfo {
        core::TimeUnit mDefaultUnit{ core::TimeUnit::eSeconds };

        auto WithDefaultUnit(core::TimeUnit unit) -> TimeServiceCreateInfo&;
    };

    /** The application's clock: time since the start, the last frame's length and the frame budget. */
    class TimeService final : public core::ServiceBase, public core::Singleton<TimeService> {
    public:
        // Conversion constants
        static constexpr core::u32 kSecPerHour{ 3'600 };        /**< Seconds per hour. */
        static constexpr core::u32 kSecPerMin{ 60 };         /**< Minutes per second. */

        static constexpr core::u32 kMilliPerSeconds{ 1'000 };            /**< Milliseconds per second. */
        static constexpr core::u32 kMicroPerSeconds{ 1'000'000 };        /**< Microseconds per second. */
        static constexpr core::u32 kNanoPerSeconds{ 1'000'000'000 };     /**< Nanoseconds per second. */

        // Conversion types
        using Nano      = eastl::chrono::duration<double, eastl::ratio<1, 1'000'000'000>>;   /**< Type for nanoseconds. */
        using Micro     = eastl::chrono::duration<double, eastl::ratio<1, 1'000'000>>;       /**< Type for microseconds. */
        using Milli     = eastl::chrono::duration<double, eastl::ratio<1, 1'000>>;           /**< Type for milliseconds. */
        using Sec       = eastl::chrono::duration<double /* eastl::ratio<1, 1> */>;               /**< Type for seconds. */

        // Time point types
        using Clock     = eastl::chrono::high_resolution_clock;                            /**< Type for clock. */
        using TimePoint = eastl::chrono::time_point<Clock>;                              /**< Type for a point in time. */

        explicit TimeService(const TimeServiceCreateInfo& option);

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto Tick() -> void;

        /** Share the selected analysis budget between the statistics panel and renderer overlays. */
        auto SetFrameBudget( core::f64 milliseconds ) -> void;

        MKT_NODISCARD auto GetFrameBudget() const -> core::f64;

        MKT_NODISCARD auto GetDefaultUnit() const -> core::TimeUnit;
        MKT_NODISCARD auto GetTime( core::TimeUnit unit = core::TimeUnit::eSeconds ) const -> double;
        MKT_NODISCARD auto GetTimeStep( core::TimeUnit unit = core::TimeUnit::eSeconds) const -> double;

        MKT_NODISCARD static auto TransformToSeconds( double time, core::TimeUnit unit ) -> double;
        MKT_NODISCARD static auto ToString(double time, core::TimeUnit unit = core::TimeUnit::eSeconds) -> eastl::string;

        ~TimeService() override = default;

    private:
        core::f64 mFrameBudget{ 1000.0 / 60.0 };
        double mTimeStep{};
        TimePoint mLastFrameTime{};
        TimePoint mInitTimePoint{};

        core::TimeUnit mDefaultUnits{ core::TimeUnit::eSeconds };
    };
}

#endif// MIKOTO_CORE_TIME_SERVICE_HH
