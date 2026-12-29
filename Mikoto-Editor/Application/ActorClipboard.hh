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

#ifndef MIKOTO_EDITOR_APPLICATION_ACTOR_CLIPBOARD_HH
#define MIKOTO_EDITOR_APPLICATION_ACTOR_CLIPBOARD_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/ActorArchive.hh>

namespace mikoto::editor {
    struct EditorState;

    /** Actors that were copied or cut, with their children. They stay while other scenes are opened. */
    class ActorClipboard final {
    public:
        /** Takes the selected actors in place of the ones it had. */
        auto Copy( const EditorState &state ) -> void;

        /** Copies the selected actors, and deletes the ones that could be copied. */
        auto Cut( EditorState &state ) -> void;

        /** Puts new actors where the copied ones were, below the same parent if the scene still has it, and selects them. */
        auto Paste( EditorState &state ) const -> void;

        MKT_NODISCARD auto IsEmpty() const -> bool;

    private:
        struct Entry {
            eastl::string mName{};
            scene::ActorArchive mActors{};
            core::u64 mID{};
            core::u64 mParentID{}; /**< none for an actor at the top of the scene */
        };

    private:
        eastl::vector<Entry> mEntries{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_ACTOR_CLIPBOARD_HH
