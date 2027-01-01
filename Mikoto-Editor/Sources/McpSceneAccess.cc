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


#include <algorithm>
#include <charconv>
#include <stdexcept>

#include <EASTL/algorithm.h>

#include <fmt/format.h>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Application/ComponentCatalog.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpSceneAccess.hh>

namespace mikoto::editor::mcp {

    static constexpr char kPathSeparator{ '/' };
    static constexpr std::string_view kObjectsKey{ "Objects" };
    static constexpr std::string_view kChildrenKey{ "Children" };
    static constexpr std::string_view kIdKey{ "ID" };
    static constexpr std::string_view kBehavioursKey{ "Behaviours" };

    // Ambiguous names list this many candidates.
    static constexpr core::usize kAmbiguityExamples{ 5 };

    static auto ToVector( const core::double3& value ) -> nlohmann::json {
        return nlohmann::json::array( { value.x, value.y, value.z } );
    }

    static auto ToVector( const core::float3& value ) -> nlohmann::json {
        return nlohmann::json::array( { value.x, value.y, value.z } );
    }

    static auto GetName( const scene::Actor& actor ) -> std::string {
        const auto& tag{ actor.GetComponent<scene::TagComponent>().GetTag() };
        return std::string{ tag.data(), tag.size() };
    }

    static auto ParseId( const std::string_view text, core::u64& id ) -> bool {
        if ( text.empty() || !std::ranges::all_of( text, []( const char digit ) { return digit >= '0' && digit <= '9'; } ) ) {
            return false;
        }

        return std::from_chars( text.data(), text.data() + text.size(), id ).ec == std::errc{};
    }

    // Actors whose name matches, among the candidates.
    static auto MatchName( const scene::World& world, const auto& candidates, const std::string_view name ) -> eastl::vector<core::u64> {
        eastl::vector<core::u64> matches{};

        for ( const core::u64 id: candidates ) {
            if ( const auto* actor{ world.FindByID( id ) }; actor && GetName( *actor ) == name ) {
                matches.push_back( id );
            }
        }

        return matches;
    }

    static auto DescribeAmbiguity( const scene::World& world, const std::string_view name, const eastl::vector<core::u64>& matches ) -> std::string {
        std::string text{ fmt::format( "{} actors are named \"{}\"; use a GUID or a path. Some: ", matches.size(), name ) };

        for ( core::usize index{}; index < matches.size() && index < kAmbiguityExamples; ++index ) {
            text += fmt::format( "{}{} ( {} )", index ? ", " : "", matches[index], GetActorPath( world, matches[index] ) );
        }

        return text;
    }

    auto ActorReferenceSchema( const std::string_view description ) -> nlohmann::json {
        return {
            { "description", fmt::format( "{} A GUID, a path of names from a root ( \"Level/Lamps/Lamp 3\" ) or a name no other actor has.", description ) },
            { "anyOf", nlohmann::json::array( { { { "type", "integer" } }, { { "type", "string" } } } ) },
        };
    }

    auto ResolveActor( const scene::World& world, const nlohmann::json& reference, std::string& error ) -> core::u64 {
        core::u64 id{};

        if ( reference.is_number_unsigned() || reference.is_number_integer() ) {
            id = reference.get<core::u64>();
        }
        else if ( !reference.is_string() ) {
            error = "An actor reference is a GUID or a name.";
            return 0;
        }

        const auto text{ reference.is_string() ? reference.get<std::string>() : std::string{} };

        if ( id != 0 || ParseId( text, id ) ) {
            if ( !world.FindByID( id ) ) {
                error = fmt::format( "No actor has the GUID {}.", id );
                return 0;
            }

            return id;
        }

        // A path walks the transform hierarchy from the roots, one name a step.
        if ( text.find( kPathSeparator ) != std::string::npos ) {
            eastl::vector<core::u64> level{};

            for ( const auto* root: world.GetRootActors() ) {
                level.push_back( root->GetComponent<scene::TagComponent>().GetGuid() );
            }

            core::u64 current{};
            core::usize start{};

            while ( start <= text.size() ) {
                const auto end{ std::min( text.find( kPathSeparator, start ), text.size() ) };
                const std::string_view name{ std::string_view{ text }.substr( start, end - start ) };
                start = end + 1;
                const auto matches{ MatchName( world, level, name ) };

                if ( matches.size() != 1 ) {
                    error = matches.empty() ? fmt::format( "Nothing named \"{}\" along the path \"{}\".", name, text ) : DescribeAmbiguity( world, name, matches );
                    return 0;
                }

                current = matches.front();
                level.clear();

                for ( const auto child: world.FindByID( current )->GetComponent<scene::RelationComponent>().GetChildren() ) {
                    level.push_back( child );
                }
            }

            return current;
        }

        eastl::vector<core::u64> all{};

        for ( const auto& [actorId, actor]: world.GetActors() ) {
            all.push_back( actorId );
        }

        const auto matches{ MatchName( world, all, text ) };

        if ( matches.size() != 1 ) {
            error = matches.empty() ? fmt::format( "No actor is named \"{}\".", text ) : DescribeAmbiguity( world, text, matches );
            return 0;
        }

        return matches.front();
    }

    auto ResolveActors( const scene::World& world, const nlohmann::json& references, eastl::vector<core::u64>& ids, std::string& error ) -> bool {
        ids.clear();

        if ( !references.is_array() ) {
            const auto id{ ResolveActor( world, references, error ) };

            if ( id != 0 ) {
                ids.push_back( id );
            }

            return id != 0;
        }

        for ( const auto& reference: references ) {
            const auto id{ ResolveActor( world, reference, error ) };

            if ( id == 0 ) {
                return false;
            }

            if ( eastl::find( ids.begin(), ids.end(), id ) == ids.end() ) {
                ids.push_back( id );
            }
        }

        if ( ids.empty() ) {
            error = "No actors given.";
        }

        return !ids.empty();
    }

    auto GetActorPath( const scene::World& world, core::u64 id ) -> std::string {
        std::string path{};

        while ( const auto* actor{ world.FindByID( id ) } ) {
            path = path.empty() ? GetName( *actor ) : GetName( *actor ) + kPathSeparator + path;
            const auto& parent{ actor->GetComponent<scene::RelationComponent>().GetParent() };

            if ( !parent || *parent == 0 ) {
                break;
            }

            id = *parent;
        }

        return path;
    }

    auto GetComponentNames( const scene::Actor& actor ) -> nlohmann::json {
        nlohmann::json names = nlohmann::json::array();

        for ( const auto& entry: GetComponentCatalog() ) {
            if ( entry.mTypeName != "TransformComponent" && entry.mHas( actor ) ) {
                names.push_back( std::string_view{ entry.mTypeName.data(), entry.mTypeName.size() } );
            }
        }

        if ( actor.HasComponent<scene::BehaviourComponent>() ) {
            names.push_back( kBehavioursKey );
        }

        return names;
    }

    auto DescribeActor( const scene::World& world, const core::u64 id ) -> nlohmann::json {
        const auto* actor{ world.FindByID( id ) };

        if ( !actor ) {
            return nullptr;
        }

        const auto& tag{ actor->GetComponent<scene::TagComponent>() };
        const auto& relation{ actor->GetComponent<scene::RelationComponent>() };
        const auto& transform{ actor->GetComponent<scene::TransformComponent>() };
        const auto& parent{ relation.GetParent() };

        nlohmann::json children = nlohmann::json::array();

        for ( const auto child: relation.GetChildren() ) {
            children.push_back( child );
        }

        return {
            { "guid", id },
            { "name", GetName( *actor ) },
            { "path", GetActorPath( world, id ) },
            { "parent", parent && *parent != 0 ? nlohmann::json( *parent ) : nlohmann::json( nullptr ) },
            { "group", world.GetActorGroup( id ) },
            { "children", std::move( children ) },
            { "active", tag.IsActiveSelf() },
            { "activeInHierarchy", tag.IsActive() },
            { "components", GetComponentNames( *actor ) },
            { "position", ToVector( transform.GetTranslation() ) },
            { "rotation", ToVector( transform.GetRotation() ) },
            { "scale", ToVector( transform.GetScale() ) },
            { "worldPosition", ToVector( transform.GetWorldPosition() ) },
        };
    }

    auto FindActorRecord( yaml::Node objects, const core::u64 id ) -> yaml::Node {
        if ( !objects || !objects.IsSequence() ) {
            return yaml::Node{ yaml::NodeType::eUndefined };
        }

        for ( auto record: objects ) {
            if ( record[kIdKey] && record[kIdKey].as<core::u64>() == id ) {
                return record;
            }

            if ( auto found{ FindActorRecord( record[kChildrenKey], id ) }; found.IsDefined() ) {
                return found;
            }
        }

        return yaml::Node{ yaml::NodeType::eUndefined };
    }

    auto GetActorRecord( const scene::World& world, const core::u64 id, const bool includeChildren ) -> nlohmann::json {
        const auto snapshot{ CaptureActors( world, eastl::span<const core::u64>{ &id, 1 } ) };
        auto record{ yaml::Clone( FindActorRecord( snapshot.mArchive.mDocument[kObjectsKey], id ) ) };

        if ( !record.IsDefined() ) {
            return nullptr;
        }

        if ( !includeChildren && record[kChildrenKey] ) {
            yaml::Node children{ yaml::NodeType::eSequence };

            for ( const auto& child: record[kChildrenKey] ) {
                children.push_back( child[kIdKey] );
            }

            record[kChildrenKey] = children;
        }

        return ToJson( record );
    }

    auto ToYaml( const nlohmann::json& value ) -> yaml::Node {
        switch ( value.type() ) {
            case nlohmann::json::value_t::boolean: return yaml::Node{ value.get<bool>() };
            case nlohmann::json::value_t::number_integer: return yaml::Node{ value.get<core::i64>() };
            case nlohmann::json::value_t::number_unsigned: return yaml::Node{ value.get<core::u64>() };
            case nlohmann::json::value_t::number_float: return yaml::Node{ value.get<double>() };
            case nlohmann::json::value_t::string: return yaml::Node{ value.get<std::string>() };
            case nlohmann::json::value_t::array: {
                yaml::Node sequence{ yaml::NodeType::eSequence };

                for ( const auto& item: value ) {
                    sequence.push_back( ToYaml( item ) );
                }

                return sequence;
            }
            case nlohmann::json::value_t::object: {
                yaml::Node map{ yaml::NodeType::eMap };

                for ( const auto& [key, item]: value.items() ) {
                    map[key] = ToYaml( item );
                }

                return map;
            }
            default: return yaml::Node{ yaml::NodeType::eNull };
        }
    }

    auto ToJson( const yaml::Node& node ) -> nlohmann::json {
        if ( node.IsSequence() ) {
            nlohmann::json array = nlohmann::json::array();

            for ( const auto& item: node ) {
                array.push_back( ToJson( item ) );
            }

            return array;
        }

        if ( node.IsMap() ) {
            nlohmann::json object = nlohmann::json::object();

            for ( const auto& item: node ) {
                object[item.first.as<std::string>()] = ToJson( item.second );
            }

            return object;
        }

        if ( !node.IsScalar() ) {
            return nullptr;
        }

        // Scene files keep no types: read booleans, then integers, then numbers, then text.
        const auto& text{ node.Scalar() };

        if ( text == "true" || text == "false" ) {
            return text == "true";
        }

        core::i64 integer{};

        if ( const auto [end, error]{ std::from_chars( text.data(), text.data() + text.size(), integer ) }; error == std::errc{} && end == text.data() + text.size() ) {
            return integer;
        }

        double number{};

        if ( const auto [end, error]{ std::from_chars( text.data(), text.data() + text.size(), number ) }; error == std::errc{} && end == text.data() + text.size() ) {
            return number;
        }

        return text;
    }

    auto MergeFields( yaml::Node record, const nlohmann::json& fields, const std::string_view what ) -> void {
        if ( !record || !record.IsMap() || !fields.is_object() ) {
            throw std::runtime_error{ fmt::format( "{} takes an object of fields", what ) };
        }

        for ( const auto& [key, value]: fields.items() ) {
            auto field{ record[key] };

            if ( !field ) {
                std::string known{};

                for ( const auto& entry: record ) {
                    known += known.empty() ? "" : ", ";
                    known += entry.first.as<std::string>();
                }

                throw std::runtime_error{ fmt::format( "{} has no field \"{}\"; it has: {}", what, key, known ) };
            }

            if ( value.is_object() && field.IsMap() ) {
                MergeFields( field, value, fmt::format( "{}.{}", what, key ) );
            }
            else {
                record[key] = ToYaml( value );
            }
        }
    }

    auto GetReadableScene( EditorContext& context, ToolCall& call ) -> scene::World* {
        auto* world{ context.mEditorState ? context.mEditorState->mActiveScene : nullptr };

        if ( !world ) {
            call.Finish( ToolResult::Error( "No scene is open." ) );
        }

        return world;
    }

    auto GetEditableScene( EditorContext& context, ToolCall& call ) -> scene::World* {
        auto* world{ GetReadableScene( context, call ) };

        if ( world && context.mEditorState->mRuntimeActive ) {
            call.Finish( ToolResult::Error( "The editor is in Play: changes made now would be lost on Stop. Call stop first." ) );
            return nullptr;
        }

        return world;
    }

    auto MakeUndoLabel( const std::string_view action ) -> std::string {
        return fmt::format( "{}{}", kUndoPrefix, action );
    }

    auto EditActorRecords( EditorState& state, const std::string_view label, const eastl::span<const core::u64> ids, const RecordEdit& edit, std::string& error ) -> bool {
        auto& world{ *state.mActiveScene };
        auto before{ CaptureActors( world, ids ) };

        if ( before.IsEmpty() ) {
            error = "None of the actors exists.";
            return false;
        }

        if ( edit.mLive ) {
            edit.mLive();
        }

        const auto current{ edit.mLive ? CaptureActors( world, ids ) : before };
        auto after{ current };
        after.mArchive.mDocument = yaml::Clone( current.mArchive.mDocument );

        try {
            if ( edit.mRecords ) {
                edit.mRecords( after.mArchive.mDocument[kObjectsKey] );
            }

            const std::string text{ core::YamlParser::Write( after.mArchive.mDocument ) };
            after.mText.assign( text.data(), text.size() );

            if ( !( after == current ) ) {
                ReplaceActors( world, current, after );
            }
        } catch ( const std::exception& exception ) {
            error = exception.what();

            // Back to the actors as they were, live changes included.
            try {
                ReplaceActors( world, after, before );
            } catch ( const std::exception& ) {
            }

            return false;
        }

        if ( !( after == before ) ) {
            state.mUndo.Push( state, eastl::string_view{ label.data(), label.size() }, eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        }

        return true;
    }
}// namespace mikoto::editor::mcp
