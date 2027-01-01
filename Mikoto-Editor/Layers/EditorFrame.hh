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

#ifndef MIKOTO_LAYERS_EDITOR_FRAME_HH
#define MIKOTO_LAYERS_EDITOR_FRAME_HH

#include <functional>

namespace mikoto::editor {

    /** The application's frame, for a part that has to go on drawing while everything else waits for it. */
    struct EditorFrame {
        std::function<bool()> mIsRunning{};

        /** Returns false while the window is minimized: then there is no frame, unless @p isNeeded. */
        std::function<bool( bool isNeeded )> mBegin{};
        std::function<void()> mEnd{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_LAYERS_EDITOR_FRAME_HH
