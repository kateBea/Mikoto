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


#ifndef MIKOTO_SCENE_COMPONENTS_SEQUENCE_PLAYER_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_SEQUENCE_PLAYER_COMPONENT_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>

namespace mikoto::scene {

    /** Who takes a part in a sequence, instead of the actor its file names. */
    struct SequenceRole {
        eastl::string mName{};
        core::u64 mActor{};

        auto operator==( const SequenceRole & ) const -> bool = default;
    };

    /**
     * Plays a sequence in this scene ( Unity's Playable Director, Unreal's Level Sequence Actor ). Only data: the
     * SequencePlayerSystem plays it, and scripts reach it through the actor ( SequencePlayer ).
     */
    struct SequencePlayerComponent {
        filesystem::Path mSequence{};
        eastl::vector<SequenceRole> mBindings{};
        bool mPlayOnStart{ true };
        bool mLoops{};
        core::f32 mSpeed{ 1.0f };
        /** Scripts read no input while it plays. */
        bool mDisablesInput{};
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_SEQUENCE_PLAYER_COMPONENT_HH
