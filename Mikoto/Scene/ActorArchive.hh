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

#ifndef MIKOTO_SCENE_ACTOR_ARCHIVE_HH
#define MIKOTO_SCENE_ACTOR_ARCHIVE_HH

#include <EASTL/vector.h>

#include <Core/Types.hh>
#include <Core/YamlParser.hh>
#include <Filesystem/Path.hh>
#include <Material/Material.hh>

namespace mikoto::scene {

    /** The version of documents with whole records of actors: scenes, prefabs and streamed cells. */
    inline constexpr core::i32 kActorDocumentVersion{ 5 };

    /** Serialized actors and shared assets, without a live world or simulation systems. */
    struct ActorArchive {
        yaml::Node mDocument{};

        /** Updated after a successful save so subsequent instances link to that asset. */
        mutable filesystem::Path mSourcePath{};

        eastl::vector<material::MaterialHandle> mMaterials{};
        /** Of the prefab file it is, whose instances follow it ( PrefabFiles ); 0 for anything else. */
        mutable core::u32 mRevision{};

        core::u64 mRootActorID{};
        core::usize mActorCount{};

        /**
         * Checks a single connected hierarchy and its internal actor/animator references.
         * Rebuilds cached metadata after capture or load. Linked prefabs in it have to be in place ( ExpandPrefabs ).
         */
        auto RebuildMetadata() -> void;

        /**
         * Produces portable component records, saving retained materials beside the prefab.
         * The in-memory archive and its shared material references remain unchanged.
         *
         * @param filename Destination anchoring relative asset paths and material sidecars.
         * @param isLinked Whether only what differs is written of prefabs that are linked.
         * @return Independent YAML document ready for raw or compressed storage.
         */
        MKT_NODISCARD auto GetStorageDocument( const filesystem::Path &filename, bool isLinked = false ) const -> yaml::Node;
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_ACTOR_ARCHIVE_HH
