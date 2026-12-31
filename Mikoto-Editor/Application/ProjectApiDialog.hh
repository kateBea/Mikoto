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

#ifndef MIKOTO_EDITOR_APPLICATION_PROJECT_API_DIALOG_HH
#define MIKOTO_EDITOR_APPLICATION_PROJECT_API_DIALOG_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Types.hh>

namespace mikoto::editor {

    /** What happens with a project that asks for another graphics API than the one the editor runs with. */
    enum class ProjectApiAnswer : core::u8 {
        eAsk,
        eRestart, /**< the editor starts again with the project's */
        eOpen,    /**< the project opens with the one that runs */
        eCount,
    };

    /** A list of what a project can ask for: automatic, which is empty, or one of the APIs. Give it its width.
     * @return Whether another was chosen. */
    auto DrawProjectApiList( core::cstr id, eastl::optional<renderer::rhi::GraphicsAPI> &api ) -> bool;

    /** Whether the project is drawn by the simpler renderer, which leaves much out. */
    MKT_NODISCARD auto HasSimplerPicture( const eastl::optional<renderer::rhi::GraphicsAPI> &api ) -> bool;

    /** Asks for that. */
    class ProjectApiDialog final {
    public:
        /** @param api The one that the project asks for.
         * @param isProjectOpen It is open with the one that runs, because it was just made. */
        auto Ask( const filesystem::Path &project, renderer::rhi::GraphicsAPI api, bool isProjectOpen = false ) -> void;

        /** Draws the question while there is one. @returns The answer, once. */
        MKT_NODISCARD auto Draw() -> ProjectApiAnswer;

        MKT_NODISCARD auto IsOpen() const -> bool;

        MKT_NODISCARD auto IsProjectOpen() const -> bool;

        /** Whether the last answer counts from now on. */
        MKT_NODISCARD auto IsRemembered() const -> bool;

        MKT_NODISCARD auto GetProject() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetGraphicsApi() const -> renderer::rhi::GraphicsAPI;

    private:
        // [Internal usage]
        MKT_NODISCARD auto DrawContents() -> ProjectApiAnswer;

    private:
        filesystem::Path mProject{};
        renderer::rhi::GraphicsAPI mApi{ renderer::rhi::GraphicsAPI::eInvalid };

        bool mIsOpen{};
        bool mIsProjectOpen{};
        bool mIsRemembered{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PROJECT_API_DIALOG_HH
