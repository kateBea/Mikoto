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

#ifndef MIKOTO_APPLICATION_PREFAB_EDITING_HH
#define MIKOTO_APPLICATION_PREFAB_EDITING_HH

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include <ankerl/unordered_dense.h>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scene/PrefabLinks.hh>

namespace mikoto::scene {
    class Actor;
    class PrefabInstanceComponent;
    class World;
}// namespace mikoto::scene

namespace mikoto::editor {
    struct EditorState;

    /** A placed prefab, as the Inspector and the Hierarchy show it. */
    struct PlacedPrefab {
        core::u64 mRoot{};
        filesystem::Path mFile{};
        eastl::string mName{};
        eastl::string mBase{}; /**< the prefab that this one is a variant of */

        bool mIsLinked{};
        bool mIsMissing{}; /**< there is no file that it could follow */

        /** How many of this prefab are in the scene. Of copies that don't follow it, how many of those. */
        core::usize mCount{};

        /** What it has differently. */
        std::vector<scene::PrefabChange> mChanges{};
    };

    /**
     * Linked prefabs in the edited scene: they follow their files, and give changes back to them.
     *
     * Changing the scene replaces actors, so what the panels ask for happens at the next Update.
     */
    class PrefabEditing final {
    public:
        /** The outermost placed prefab that an actor is in, or 0. */
        MKT_NODISCARD static auto FindRoot( const scene::World &world, core::u64 actor ) -> core::u64;

        /** Does what was asked for, and brings placed prefabs to what their files say. Between frames, like undo. */
        auto Update( EditorState &state ) -> void;

        /** The placed prefab that the actor is in; null for none. Good until the next call. */
        auto Find( EditorState &state, const scene::Actor &actor ) -> const PlacedPrefab *;

        /** The placed prefab takes the file's values for @p changes, or the file takes those. Undo steps. */
        auto TakeBack( core::u64 root, std::vector<scene::PrefabChange> changes ) -> void;
        auto Apply( core::u64 root, std::vector<scene::PrefabChange> changes ) -> void;

        /** Makes the copies of a prefab in the scene, which older editors placed, follow it. What differs in them stays. */
        auto LinkCopies( const filesystem::Path &file ) -> void;

        /** Writes an actor and all below it as a prefab, which it then follows. Saving onto its own prefab applies its changes. */
        auto Save( core::u64 actor, const filesystem::Path &file ) -> void;

        /** Writes a placed prefab as a variant, which goes on following that prefab. Here it then is the variant. */
        auto SaveVariant( core::u64 actor, const filesystem::Path &file ) -> void;
        /** Makes a variant beside a prefab, and opens it. */
        auto MakeVariant( const filesystem::Path &prefab ) -> void;

        auto Place( const filesystem::Path &prefab ) -> void;

    private:
        // [Internal types]
        using Request = eastl::function<void( EditorState & )>;
        using Clock = std::chrono::steady_clock;

    private:
        // [Internal usage]
        auto FollowFiles( EditorState &state ) -> void;
        auto Refresh( const EditorState &state, core::u64 root ) -> void;
        MKT_NODISCARD auto IsUpToDate( const scene::PrefabInstanceComponent &instance ) -> bool;

    private:
        eastl::vector<Request> mRequests{};

        // What was last compared with the files.
        const scene::World *mWorld{};
        core::u64 mUndoVersion{};
        Clock::time_point mFollowed{};

        // Files that couldn't be read, with the time they were written: they are tried again when they change.
        ankerl::unordered_dense::map<std::string, std::filesystem::file_time_type> mUnreadable{};

        PlacedPrefab mPlaced{};
        core::u64 mPlacedVersion{};
        Clock::time_point mPlacedTime{};
        Clock::duration mPlacedCost{};
    };

    /** "Back to scene", or to the prefab that the open one was opened from. */
    MKT_NODISCARD auto GetLeavePrefabLabel( const EditorState &state ) -> eastl::string;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_PREFAB_EDITING_HH
