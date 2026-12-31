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


#ifndef MIKOTO_EDITOR_APPLICATION_EDITOR_RESTART_HH
#define MIKOTO_EDITOR_APPLICATION_EDITOR_RESTART_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/FrameDebugger.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::editor {

    /** How the editor starts again. */
    struct RestartRequest {
        renderer::FrameDebuggerType mDebugger{ renderer::FrameDebuggerType::eNone }; /**< watches it from the start */
        filesystem::Path mProject{}; /**< to open then */
        eastl::optional<renderer::rhi::GraphicsAPI> mApi{}; /**< empty for the one in the preferences */
    };

    /** Has the editor start again once it is closed. Closing is up to the caller. */
    auto RequestRestart( RestartRequest request ) -> void;

    /** The editor stays open after all. */
    auto CancelRestart() -> void;

    /** The very last thing the program does. Without a request it does nothing. */
    auto RunRequestedRestart() -> void;

    /** The project a restart asked for; empty when the editor was started by hand, and from the second call on. */
    MKT_NODISCARD auto TakeStartupProject() -> filesystem::Path;

    /** Whether TakeStartupProject still has one to give. */
    MKT_NODISCARD auto HasStartupProject() -> bool;

    /** The graphics API a restart asked for, which goes over the preferences; empty when it left that open. */
    MKT_NODISCARD auto GetStartupGraphicsApi() -> eastl::optional<renderer::rhi::GraphicsAPI>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_EDITOR_RESTART_HH
