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

#ifndef MIKOTO_EDITOR_INPUT_ACTIONS_EDITOR_HH
#define MIKOTO_EDITOR_INPUT_ACTIONS_EDITOR_HH

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Platform/InputActions.hh>

namespace mikoto::editor {

    /** The project's input actions in Project Settings: names, bindings captured by pressing
     * the control, and scales.
     */
    class InputActionsEditor {
    public:
        /** Draws @p actions; returns the edited map in the frame it changes. */
        MKT_NODISCARD auto Draw( const platform::InputActionMap &actions, bool editable ) -> eastl::optional<platform::InputActionMap>;

    private:
        // [Internal types]

        /** The next control pressed becomes this binding. */
        struct Capture {
            core::usize mAction{};
            core::usize mBinding{};
        };

    private:
        // [Internal usage]

        /** The controls of an action as chips that open to their settings. @return Whether one changed. */
        MKT_NODISCARD auto DrawBindings( platform::InputAction &action, core::usize index ) -> bool;

        MKT_NODISCARD static auto CaptureControl() -> eastl::optional<platform::InputBinding>;
        MKT_NODISCARD static auto DescribeControl( const platform::InputBinding &binding ) -> eastl::string;

    private:
        eastl::optional<Capture> mCapture{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_INPUT_ACTIONS_EDITOR_HH
