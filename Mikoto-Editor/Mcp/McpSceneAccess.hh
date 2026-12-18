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


#ifndef MIKOTO_MCP_MCP_SCENE_ACCESS_HH
#define MIKOTO_MCP_MCP_SCENE_ACCESS_HH

#include <functional>
#include <string>
#include <string_view>

#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Mcp/McpCatalog.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::editor {
    struct EditorContext;
    struct EditorState;
}

// What the tools share to find actors, describe them and change their scene records.
namespace mikoto::editor::mcp {

    // Undo steps agents make start with this, so the History panel tells them apart.
    inline constexpr std::string_view kUndoPrefix{ "Assistant: " };

    /** @brief The schema of an actor reference: a GUID, a path "Parent/Child" or a unique name. */
    MKT_NODISCARD auto ActorReferenceSchema( std::string_view description ) -> nlohmann::json;

    /**
     * @brief Finds the actor a reference names.
     * @param reference A GUID ( number or digits ), a path of names from a root, or a name used once.
     * @param[out] error Why nothing was found.
     * @returns The actor's GUID, or 0.
     */
    MKT_NODISCARD auto ResolveActor( const scene::World& world, const nlohmann::json& reference, std::string& error ) -> core::u64;

    /** @brief Resolves one reference or an array of them; fails on the first that names nothing. */
    MKT_NODISCARD auto ResolveActors( const scene::World& world, const nlohmann::json& references, eastl::vector<core::u64>& ids, std::string& error ) -> bool;

    /** @brief Names from the root to the actor, joined by "/". */
    MKT_NODISCARD auto GetActorPath( const scene::World& world, core::u64 id ) -> std::string;

    /** @brief The scene-file keys of the actor's components ( TagComponent and TransformComponent omitted ). */
    MKT_NODISCARD auto GetComponentNames( const scene::Actor& actor ) -> nlohmann::json;

    /** @brief GUID, name, path, parent, children, components and local transform. */
    MKT_NODISCARD auto DescribeActor( const scene::World& world, core::u64 id ) -> nlohmann::json;

    /**
     * @brief The actor's record as the scene file writes it, as JSON; children listed by GUID unless included.
     *
     * Results carry it as structured content: clients that read structured content skip the text blocks.
     */
    MKT_NODISCARD auto GetActorRecord( const scene::World& world, core::u64 id, bool includeChildren ) -> nlohmann::json;

    MKT_NODISCARD auto ToYaml( const nlohmann::json& value ) -> YAML::Node;
    MKT_NODISCARD auto ToJson( const YAML::Node& node ) -> nlohmann::json;

    /**
     * @brief Sets fields of a record from a JSON object; nested objects merge into nested maps.
     * @param what Names the record in errors ( "RigidBodyComponent" ).
     * @throws std::runtime_error For a key the record lacks, listing the keys it has.
     */
    auto MergeFields( YAML::Node record, const nlohmann::json& fields, std::string_view what ) -> void;

    /** @brief The record of one actor inside a scene document's Objects tree. */
    MKT_NODISCARD auto FindActorRecord( YAML::Node objects, core::u64 id ) -> YAML::Node;

    /**
     * @brief The scene agents may edit: open, and not playing.
     * @returns Null after finishing the call with the reason.
     */
    MKT_NODISCARD auto GetEditableScene( EditorContext& context, ToolCall& call ) -> scene::World*;

    /** @brief The open scene to read, Play included; null after finishing the call with the reason. */
    MKT_NODISCARD auto GetReadableScene( EditorContext& context, ToolCall& call ) -> scene::World*;

    /** @brief How EditActorRecords changes the actors: in place first, then through their records. */
    struct RecordEdit {
        // Runs on the live actors ( adding a component with its defaults ).
        std::function<void()> mLive{};

        // Changes the records of the scene document's Objects tree; throws to reject.
        std::function<void( YAML::Node objects )> mRecords{};
    };

    /**
     * @brief Changes actors as one undo step, restoring them when the scene rejects the change.
     * @param ids Actors to capture; their children come with them.
     * @param[out] error Why the change was rejected.
     */
    MKT_NODISCARD auto EditActorRecords( EditorState& state, std::string_view label, eastl::span<const core::u64> ids, const RecordEdit& edit, std::string& error ) -> bool;

    MKT_NODISCARD auto MakeUndoLabel( std::string_view action ) -> std::string;
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_SCENE_ACCESS_HH
