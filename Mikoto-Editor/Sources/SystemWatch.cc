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

#include <filesystem>

#include <glm/glm.hpp>

#include <imgui.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/SystemStats.hh>
#include <Text/LocalizationService.hh>

#include <Application/Notifications.hh>
#include <Application/SystemWatch.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr f64 kLookSeconds{ 3.0 };
    static constexpr f64 kGigabyte{ 1024.0 * 1024.0 * 1024.0 };

    // Low below these.
    static constexpr f64 kSmallestMemoryShare{ 0.08 };
    static constexpr f64 kSmallestGraphicsShare{ 0.1 };
    static constexpr f64 kSmallestDisk{ 2.0 * kGigabyte };

    // It has recovered with this many times as much, so that a value at the limit doesn't speak again and again.
    static constexpr f64 kRecovered{ 1.5 };

    auto SystemWatch::Alarm::IsNew( const f64 free, const f64 smallest ) -> bool {
        if ( mIsLow ) {
            mIsLow = free < smallest * kRecovered;
            return false;
        }

        mIsLow = free < smallest;
        return mIsLow;
    }

    auto SystemWatch::Update( Notifications &notifications, const renderer::rhi::IGpuDevice *device, const filesystem::Path &project ) -> void {
        const auto now{ ImGui::GetTime() };

        if ( now < mNextLook ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mNextLook = now + kLookSeconds;
        CheckMemory( notifications );

        if ( device ) {
            CheckGraphicsMemory( notifications, *device );
        }

        if ( !project.IsEmpty() ) {
            CheckDisk( notifications, project );
        }
    }

    auto SystemWatch::CheckMemory( Notifications &notifications ) -> void {
        const auto memory{ GetMemoryState() };
        const auto total{ static_cast<f64>( memory.mTotal ) };
        const auto free{ static_cast<f64>( memory.mAvailable ) };

        if ( total <= 0.0 || !mMemory.IsNew( free, total * kSmallestMemoryShare ) ) {
            return;
        }

        notifications.Add( {
            .mKey = "memory",
            .mLevel = NoticeLevel::eWarning,
            .mTitle = MKT_LOC( "notifications_memory" ),
            .mText = string::Format( fmt::runtime( MKT_LOC( "notifications_memory_text" ).c_str() ), free / kGigabyte, total / kGigabyte ),
        } );
    }

    auto SystemWatch::CheckGraphicsMemory( Notifications &notifications, const renderer::rhi::IGpuDevice &device ) -> void {
        const auto process{ device.GetProcessMemoryUsage() };
        const auto total{ static_cast<f64>( device.GetMemoryTotal() ) };
        const auto used{ static_cast<f64>( process.mLocalBytes ) };

        if ( !process.mAvailable || total <= 0.0 || !mGraphicsMemory.IsNew( glm::max( total - used, 0.0 ), total * kSmallestGraphicsShare ) ) {
            return;
        }

        notifications.Add( {
            .mKey = "graphics_memory",
            .mLevel = NoticeLevel::eWarning,
            .mTitle = MKT_LOC( "notifications_graphics_memory" ),
            .mText = string::Format( fmt::runtime( MKT_LOC( "notifications_graphics_memory_text" ).c_str() ), used / kGigabyte, total / kGigabyte ),
        } );
    }

    auto SystemWatch::CheckDisk( Notifications &notifications, const filesystem::Path &project ) -> void {
        std::error_code error{};
        const auto file{ project.GetPathTyped<std::filesystem::path>() };
        const auto space{ std::filesystem::space( file.parent_path(), error ) };

        if ( error || !mDisk.IsNew( static_cast<f64>( space.available ), kSmallestDisk ) ) {
            return;
        }

        notifications.Add( {
            .mKey = "disk",
            .mLevel = NoticeLevel::eWarning,
            .mTitle = MKT_LOC( "notifications_disk" ),
            .mText = string::Format( fmt::runtime( MKT_LOC( "notifications_disk_text" ).c_str() ), static_cast<f64>( space.available ) / kGigabyte, file.root_name().string() ),
        } );
    }

}// namespace mikoto::editor
