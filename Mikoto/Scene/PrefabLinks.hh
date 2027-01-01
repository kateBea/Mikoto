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

#ifndef MIKOTO_SCENE_PREFAB_LINKS_HH
#define MIKOTO_SCENE_PREFAB_LINKS_HH

// Actors that follow a prefab's file. In a world they are actors like all others, and the root's PrefabInstanceComponent
// knows which is which in the file. A document that is saved only holds what differs:
//
//   - Type: 0
//     ID: 71
//     Prefab:
//       PrefabPath: ../Prefabs/Demon.mktprefab
//       Name: Demon
//       Actors: [[12, 80]]                 # ids that aren't the ones of MakePrefabActorID
//       Removed: [14]
//       Changes:
//         - Actor: 0                       # the root
//           Values: { TransformComponent: { Position: [1, 0, 2] }, LightComponent: { Intensity: 5 } }
//           Components: { AudioSourceComponent: { ... } }   # that the prefab doesn't have
//           Without: [OutlineComponent, LightComponent/IesProfile]
//     Children: []                         # added here; PrefabParent says below which of the prefab's actors
//
// Reading a document puts the prefab's actors in place of that, and the rest of the engine only sees whole records.

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

#include <Scene/ActorArchive.hh>
#include <Scene/PrefabFiles.hh>

namespace mikoto::scene {

    /** The first version of documents that can have linked prefabs. Those without any are written as before. */
    inline constexpr core::i32 kPrefabLinksVersion{ 6 };

    /** The id of an actor that came from a prefab: always the same for a root and an actor of the file. */
    MKT_NODISCARD auto MakePrefabActorID( core::u64 root, core::u64 fileID ) -> core::u64;

    /** Puts the actors of linked prefabs into a document. One whose file is missing becomes an empty actor that remembers it. */
    auto ExpandPrefabs( yaml::Node document, const filesystem::Path &file ) -> void;

    /**
     * A behaviour's fields with other ids of actors: @p find gives the new one, or the same. Empty when nothing changes.
     * Fields don't say what is an actor, but ids are random numbers that nothing else equals.
     */
    MKT_NODISCARD auto MapFieldReferences( std::string_view fields, const std::function<core::u64( core::u64 )> &find ) -> eastl::optional<std::string>;

    /** Whether a document has prefabs that ExpandPrefabs would put in place. */
    MKT_NODISCARD auto HasPrefabLinks( const yaml::Node &objects ) -> bool;

    /**
     * The opposite, for an actor's record with its children: only what differs stays of a linked prefab.
     * @param materials The files that MaterialComponent's numbers mean.
     */
    MKT_NODISCARD auto CollapsePrefabs( const yaml::Node &record, const std::vector<std::string> &materials ) -> yaml::Node;

    /** The files of a document's material table, with their whole paths. */
    MKT_NODISCARD auto GetMaterialFiles( const yaml::Node &document, const filesystem::Path &file ) -> std::vector<std::string>;
    /** The same for captured actors, which keep their materials themselves. @param owner Whose materials without a file are. */
    MKT_NODISCARD auto GetMaterialFiles( const ActorArchive &archive, const filesystem::Path &owner ) -> std::vector<std::string>;

    /** The prefabs that are linked in a whole record, each once. */
    MKT_NODISCARD auto FindLinkedPrefabs( const yaml::Node &record ) -> std::vector<filesystem::Path>;

    /** New ids of actors by their old ones. */
    using ActorIds = ankerl::unordered_dense::map<core::u64, core::u64>;

    /** Gives the actors of a whole record other ids, and everything that means them. */
    auto MapPrefabActors( const yaml::Node &record, const ActorIds &ids ) -> void;

    /** A prefab as a document of its own, whose files have whole paths. */
    MKT_NODISCARD auto MakePrefabDocument( const PrefabFile &prefab ) -> yaml::Node;

    /** Something that an actor has differently from its prefab. */
    struct PrefabChange {
        enum class Kind : core::u8 {
            eValue,
            eAddedComponent,
            eRemovedComponent,
            eAddedActor,
            eRemovedActor,
        };

        Kind mKind{};
        core::u64 mActor{};               /**< in the world; of a removed one, its id in the file */
        std::string mActorName{};
        std::vector<std::string> mPath{}; /**< the component, and the names that lead to the value */
        std::string mValue{};             /**< as text, for people */
        std::string mPrefabValue{};

        MKT_NODISCARD auto operator==( const PrefabChange & ) const -> bool = default;
    };

    /** What is different in a linked prefab's whole record. Where its root is, and its name, doesn't count. */
    MKT_NODISCARD auto FindPrefabChanges( const yaml::Node &record, const std::vector<std::string> &materials ) -> std::vector<PrefabChange>;

    /** Gives back the prefab's value of each of @p changes, in a record that CollapsePrefabs made. */
    auto RevertPrefabChanges( yaml::Node collapsed, const std::vector<PrefabChange> &changes ) -> void;

    /** A document with one record of CollapsePrefabs, whole again. Materials that the prefab has in addition come last in its table. */
    MKT_NODISCARD auto ExpandRecord( const yaml::Node &collapsed, const std::vector<std::string> &materials, const filesystem::Path &file ) -> yaml::Node;

    /**
     * What the prefab's file has to be for @p changes of an instance to be its own, as a document with whole paths.
     * Actors that were added there keep their ids, so that the instance recognizes them. Throws if the prefab would be
     * in itself.
     */
    MKT_NODISCARD auto ApplyPrefabChanges( const yaml::Node &record, const std::vector<std::string> &materials, const std::vector<PrefabChange> &changes ) -> yaml::Node;

    /** What somebody did to an actor, as its records before and after. */
    struct ActorEdit {
        const yaml::Node &mBefore;
        const yaml::Node &mAfter;

        /** Names that tell materials apart, by their numbers in the records. */
        std::vector<std::string> mMaterialsBefore{};
        std::vector<std::string> mMaterialsAfter{};

        /** The number that a material of the record after has where the other actor is. */
        std::function<core::u32( core::u32 )> mFindMaterial{};
    };

    /**
     * Does the same to another actor's record: the values that changed, and the components that came or went. Of
     * its place, rotation and scale only the numbers that changed. Its name, its children and what it doesn't have stay as they are.
     * @return Whether anything of it is different now.
     */
    MKT_NODISCARD auto CopyActorEdit( const ActorEdit &edit, yaml::Node target ) -> bool;

    /** Makes a whole record follow a prefab that it is a copy of. Actors are recognized by their ids, or by their names. */
    auto LinkPrefabCopy( yaml::Node record, const PrefabFile &prefab ) -> void;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_PREFAB_LINKS_HH
