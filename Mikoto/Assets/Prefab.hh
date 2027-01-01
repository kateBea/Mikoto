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

#ifndef MIKOTO_ASSETS_PREFAB_HH
#define MIKOTO_ASSETS_PREFAB_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Serializer.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

#include <Scene/ActorArchive.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}// namespace mikoto::scene

namespace mikoto::asset {

    /** Parsed scene-format archive owned by a prefab, independent of live scene systems. */
    struct PrefabData {
        scene::ActorArchive mArchive{};
    };

    /** Placement of one independent prefab hierarchy in a destination world. */
    struct PrefabInstantiateDescription {
        /** Borrowed destination-world parent, or null to create a world root. */
        scene::Actor* mParent{};

        /** Replaces the root's local transform relative to mParent; omission retains the authored transform. */
        eastl::optional<core::float4x4> mRootTransform{};

        /** The ids its actors get, in the file's order; empty makes new ones ( World::InstantiateHierarchy ). */
        eastl::span<const core::u64> mActorIDs{};
    };

    /**
     * Reusable, single-root actor hierarchy stored as .mktprefab or .mktprefab.zst.
     * Uses the world component codec for capture and reconstruction.
     * PrefabData owns the archive, with no live registry, physics world or renderer.
     * Instances receive independent actor IDs, and those of a file follow it ( scene::PrefabLinks ).
     */
    class Prefab final : public core::ISerializable {
    public:
        /**
         * Creates an empty prefab asset without creating a runtime world.
         *
         * @param name Asset name; the captured root retains its own actor name.
         * @param compressOnSave Whether subsequent saves should use Zstd storage.
         */
        explicit Prefab( eastl::string_view name = "New Prefab", bool compressOnSave = false );

        /**
         * Changes the prefab asset's name without renaming existing instances.
         *
         * @param name New asset name.
         */
        auto SetName( eastl::string_view name ) -> void;

        /**
         * Selects the storage encoding used by subsequent saves.
         *
         * @param enabled True selects .mktprefab.zst; false selects .mktprefab.
         */
        auto SetCompressionEnabled( bool enabled ) -> void override;

        /**
         * Captures one actor hierarchy using the shared scene component codec.
         * Internal references are retained; other external actor references are rejected.
         * Assets remain shared references and the source world is not modified.
         *
         * @param source World owning root, borrowed for this call.
         * @param root Actor to capture with its hierarchy; its external parent is detached.
         * @param keepsLink The prefab goes on following the one that root is an instance of: a variant.
         * @pre Called on the source world's owning thread.
         */
        auto Capture( const scene::World& source, const scene::Actor& root, bool keepsLink = false ) -> void;

        /** Takes actors that were captured before, and keeps its name. Throws if they aren't one hierarchy. */
        auto SetContents( scene::ActorArchive archive ) -> void;

        /** Discards archived actors while retaining the asset name and compression setting. */
        auto Clear() -> void;

        /**
         * Saves the archive through the common scene codec and File storage API.
         * Reuses scene component records and asset-path handling without instantiating entities.
         *
         * @param filename Requested destination, normalized by GetSavePath().
         */
        auto Serialize( const filesystem::Path& filename ) const -> void override;

        /**
         * Loads archived scene data without constructing a live scene.
         * Compression is detected from the contents and adopted on a successful load.
         * Failure retains the previous archive.
         *
         * @param filename Source prefab file.
         */
        auto Deserialize( const filesystem::Path& filename ) -> void override;

        /**
         * Saves the archive using a supplied file reference.
         * GetSavePath() determines the actual destination filename.
         *
         * @param file File identifying the requested destination.
         */
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        /**
         * Loads an archive from a supplied file reference.
         * The resulting archive is owned independently of the caller's file handle.
         *
         * @param file Shared source file handle.
         */
        auto Deserialize( filesystem::FileHandle file ) -> void override;

        /**
         * Appends a fresh hierarchy without replacing the destination world's settings.
         * Internal references are remapped to fresh actor IDs and the archive stays unchanged.
         * Failure removes the actors created by this call.
         *
         * @param destination World receiving the new hierarchy.
         * @param description Optional parent and root placement in destination-local space.
         * @return Borrowed root owned by destination, valid until the hierarchy is destroyed.
         * @pre Called on destination's owning thread with a nonempty archive.
         * description.mParent belongs to destination when supplied.
         */
        MKT_NODISCARD auto Instantiate( scene::World& destination, const PrefabInstantiateDescription& description = {} ) const -> scene::Actor*;

        /**
         * Retrieves the prefab asset's name.
         *
         * @return Borrowed name, invalidated by renaming, loading or destruction.
         */
        MKT_NODISCARD auto GetName() const -> eastl::string_view;

        /**
         * Checks whether an archived hierarchy is available for instantiation.
         *
         * @return True when a hierarchy is available; false for an empty asset.
         */
        MKT_NODISCARD auto HasContents() const -> bool;

        /** The prefabs in it, each once. */
        MKT_NODISCARD auto GetLinkedPrefabs() const -> std::vector<filesystem::Path>;

        /**
         * Retrieves the archived hierarchy's actor count.
         *
         * @return Actor count including the root, or zero for an empty asset.
         */
        MKT_NODISCARD auto GetActorCount() const -> core::usize;

        /**
         * Queries the storage encoding selected for subsequent saves.
         *
         * @return True for Zstd storage; false for raw scene-format storage.
         */
        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        /**
         * Resolves a destination using the selected prefab storage format.
         *
         * @param filename Requested destination.
         * @return Destination normalized to .mktprefab or .mktprefab.zst.
         */
        MKT_NODISCARD auto GetSavePath( const filesystem::Path& filename ) const -> filesystem::Path;

        /** Releases archived data; existing world instances remain owned by their worlds. */
        ~Prefab() override;

    private:
        PrefabData mData{};
        eastl::string mName{};
        bool mCompressionEnabled{};
    };

    using PrefabHandle = core::Ref<Prefab>;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_PREFAB_HH
