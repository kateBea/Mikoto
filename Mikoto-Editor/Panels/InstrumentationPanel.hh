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

#ifndef MIKOTO_PANELS_INSTRUMENTATION_PANEL_HH
#define MIKOTO_PANELS_INSTRUMENTATION_PANEL_HH

#include <EASTL/unique_ptr.h>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    /** Records and opens Tracy captures. */
    class InstrumentationPanel final : public Panel {
    public:
        InstrumentationPanel();

        auto OnRender( core::f32 timeStep ) -> void override;

        ~InstrumentationPanel() override;

    private:
        // [Internal types]
        struct State;

    private:
        // [Internal usage]
        auto OpenCapture() -> void;
        auto PollCapture() -> void;

    private:
        eastl::unique_ptr<State> mState{};
    };

}

#endif// MIKOTO_PANELS_INSTRUMENTATION_PANEL_HH
