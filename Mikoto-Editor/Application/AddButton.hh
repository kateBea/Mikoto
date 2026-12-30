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

#ifndef MIKOTO_EDITOR_APPLICATION_ADD_BUTTON_HH
#define MIKOTO_EDITOR_APPLICATION_ADD_BUTTON_HH

#include <EASTL/functional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {

    /** The button that adds something to what a panel shows, across the whole width, and the menu it opens. */
    auto DrawAddButton( core::cstr label, const eastl::function<void()> &drawMenu ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ADD_BUTTON_HH
