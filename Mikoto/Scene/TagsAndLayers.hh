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

#ifndef MIKOTO_SCENE_TAGS_AND_LAYERS_HH
#define MIKOTO_SCENE_TAGS_AND_LAYERS_HH

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::yaml {
    class Emitter;
    class Node;
}// namespace mikoto::yaml

namespace mikoto::scene {

    /** Layers, after Unity's: 32 of them, so a set of layers fits one mask bit each. */
    inline constexpr core::u32 kLayerCount{ 32 };
    inline constexpr core::u32 kDefaultLayer{ 0 };      // every new actor's
    inline constexpr core::u32 kIgnoreRaycastLayer{ 1 };// queries skip it unless their mask asks for it
    inline constexpr core::u32 kFirstUserLayer{ 2 };    // the ones before are built in and keep their names
    inline constexpr core::u32 kAllLayers{ ~core::u32{} };
    inline constexpr core::u32 kDefaultRaycastLayers{ ~( 1u << kIgnoreRaycastLayer ) };// Unity's Physics.DefaultRaycastLayers

    /** For each layer, one bit per layer it collides with; the same from both sides. */
    using LayerCollisions = eastl::array<core::u32, kLayerCount>;

    /** Every layer collides with every other. */
    MKT_NODISCARD constexpr auto MakeAllLayerCollisions() -> LayerCollisions {
        LayerCollisions collisions{};

        for ( auto &row: collisions ) {
            row = kAllLayers;
        }

        return collisions;
    }

    constexpr auto SetLayersCollide( LayerCollisions &collisions, const core::u32 a, const core::u32 b, const bool collide ) -> void {
        collisions[a] = collide ? collisions[a] | ( 1u << b ) : collisions[a] & ~( 1u << b );
        collisions[b] = collide ? collisions[b] | ( 1u << a ) : collisions[b] & ~( 1u << a );
    }

    MKT_NODISCARD constexpr auto DoLayersCollide( const LayerCollisions &collisions, const core::u32 a, const core::u32 b ) -> bool {
        return ( collisions[a] & ( 1u << b ) ) != 0;
    }

    /** The tag of an actor with none; actors store no tag for it. */
    inline constexpr eastl::string_view kUntagged{ "Untagged" };

    /** The project's tags and layer names ( Unity's Tags and Layers settings ). An actor holds one
     * tag, which scripts compare and search for, and one layer, which decides what its
     * bodies collide with and filters physics queries.
     */
    struct TagsAndLayers {
        eastl::vector<eastl::string> mTags{};             /**< besides Untagged, which every project has */
        eastl::array<eastl::string, kLayerCount> mLayers{}; /**< an empty name is an unused layer */
        LayerCollisions mCollisions{ MakeAllLayerCollisions() };

        auto operator==( const TagsAndLayers &other ) const -> bool = default;

        /** Whether an actor may carry @p tag: Untagged, or one of the project's tags. */
        MKT_NODISCARD auto HasTag( eastl::string_view tag ) const -> bool;

        /** The layer named @p name, or -1 when no layer has that name. */
        MKT_NODISCARD auto FindLayer( eastl::string_view name ) const -> core::i32;

        /** Puts the built-in layer names back and drops empty and repeated tags. */
        auto Normalize() -> void;

        auto Serialize( yaml::Emitter &out ) const -> void;
        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> TagsAndLayers;
    };

    /** A new project's table: Unity's usual tags and the built-in layers. */
    MKT_NODISCARD auto MakeDefaultTagsAndLayers() -> TagsAndLayers;

    /** The open project's table, set by the editor and the runtime when a project opens and when
     * its settings change, as the input actions are; scripts and query filters read it.
     */
    class ProjectTagsAndLayers {
    public:
        static auto Set( const TagsAndLayers &table ) -> void;
        MKT_NODISCARD static auto Get() -> const TagsAndLayers &;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_TAGS_AND_LAYERS_HH
