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

#ifndef MIKOTO_EDITOR_ACTOR_MULTI_EDIT_HH
#define MIKOTO_EDITOR_ACTOR_MULTI_EDIT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/SceneUndo.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    struct EditorState;

    /**
     * Gives an edit in the Inspector to the other selected actors: values that were changed get the same value there,
     * components come and go along. All of it is one step to undo.
     */
    class ActorMultiEdit final {
    public:
        /** An edit that is finished. */
        struct Edit {
            core::u64 mActor{};
            ActorSnapshot mBefore{};
            ActorSnapshot mAfter{};
            eastl::vector<core::u64> mOthers{};
            eastl::string mLabel{};
        };

        /** It is done before the next frame, when no panel holds on to an actor. */
        auto Queue( Edit edit ) -> void;

        /** Between frames. */
        auto Update( EditorState &state ) -> void;

    private:
        eastl::vector<Edit> mEdits{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_ACTOR_MULTI_EDIT_HH
