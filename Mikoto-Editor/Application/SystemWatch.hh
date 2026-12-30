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

#ifndef MIKOTO_EDITOR_APPLICATION_SYSTEM_WATCH_HH
#define MIKOTO_EDITOR_APPLICATION_SYSTEM_WATCH_HH

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::editor {
    class Notifications;

    /** Tells the user before memory, graphics memory or the disk of the project runs out. */
    class SystemWatch final {
    public:
        /**
         * Looks every few seconds; every other call returns at once.
         * @param project Its file, or empty without a project.
         */
        auto Update( Notifications &notifications, const renderer::rhi::IGpuDevice *device, const filesystem::Path &project ) -> void;

    private:
        // [Internal types]
        /** Speaks once when something runs low, and again only after it has recovered. */
        class Alarm {
        public:
            MKT_NODISCARD auto IsNew( core::f64 free, core::f64 smallest ) -> bool;

        private:
            bool mIsLow{};
        };

    private:
        // [Internal usage]
        auto CheckMemory( Notifications &notifications ) -> void;
        auto CheckDisk( Notifications &notifications, const filesystem::Path &project ) -> void;
        auto CheckGraphicsMemory( Notifications &notifications, const renderer::rhi::IGpuDevice &device ) -> void;

    private:
        Alarm mMemory{};
        Alarm mGraphicsMemory{};
        Alarm mDisk{};
        core::f64 mNextLook{}; /**< in ImGui's seconds */
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SYSTEM_WATCH_HH
