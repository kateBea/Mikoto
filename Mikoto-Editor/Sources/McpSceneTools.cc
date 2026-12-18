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
#include <cctype>
#include <filesystem>
#include <stdexcept>

#include <EASTL/sort.h>

#include <fmt/format.h>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Application/ComponentCatalog.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpSceneAccess.hh>
#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i64 kDefaultPageSize{ 50 };
    static constexpr core::i64 kMaxPageSize{ 500 };
    static constexpr core::usize kVectorSize{ 3 };
    static constexpr std::string_view kTagComponent{ "TagComponent" };
    static constexpr std::string_view kTransformComponent{ "TransformComponent" };

    static auto ToLower( std::string text ) -> std::string {
        std::ranges::transform( text, text.begin(), []( const unsigned char letter ) { return static_cast<char>( std::tolower( letter ) ); } );
        return text;
    }

    static auto ReadVector( const nlohmann::json& value, core::double3& vector ) -> bool {
        if ( !value.is_array() || value.size() != kVectorSize || !std::ranges::all_of( value, []( const auto& item ) { return item.is_number(); } ) ) {
            return false;
        }

        vector = { value[0].get<double>(), value[1].get<double>(), value[2].get<double>() };
        return true;
    }

    // The actor's local transform with the given position, rotation ( Euler degrees ) and scale replaced.
    static auto ComposeTransform( const scene::TransformComponent& current, const nlohmann::json& pose, std::string& error ) -> eastl::optional<core::float4x4> {
        core::double3 position{ current.GetTranslation() };
        core::double3 rotation{ current.GetRotation() };
        core::double3 scale{ current.GetScale() };

        for ( const auto& [key, target]: { std::pair{ "position", &position }, std::pair{ "rotation", &rotation }, std::pair{ "scale", &scale } } ) {
            if ( pose.contains( key ) && !ReadVector( pose[key], *target ) ) {
                error = fmt::format( "\"{}\" must be three numbers.", key );
                return eastl::nullopt;
            }
        }

        const scene::TransformComponent composed{ position, core::float3{ scale }, core::float3{ rotation } };
        return composed.GetTransform();
    }

    static auto Describe( const scene::World& world, const eastl::span<const core::u64> ids ) -> nlohmann::json {
        nlohmann::json actors = nlohmann::json::array();

        for ( const auto id: ids ) {
            actors.push_back( DescribeActor( world, id ) );
        }

        return actors;
    }

    static auto IsDescendant( const scene::World& world, core::u64 id, const core::u64 ancestor ) -> bool {
        while ( const auto* actor{ world.FindByID( id ) } ) {
            const auto& parent{ actor->GetComponent<scene::RelationComponent>().GetParent() };

            if ( !parent || *parent == 0 ) {
                return false;
            }

            if ( *parent == ancestor ) {
                return true;
            }

            id = *parent;
        }

        return false;
    }

    static auto RegisterReadTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "find_actors",
            .mTitle = "Find actors",
            .mDescription = "Lists actors by name, component or ancestor, a page at a time, ordered by GUID.",
            .mGroup = "Scene",
            .mInputSchema = SchemaBuilder{}
                                .String( "name", "Part of the name, any case." )
                                .String( "component", "A component's scene-file key, as list_component_types names it ( \"LightComponent\" )." )
                                .Property( "under", ActorReferenceSchema( "Only descendants of this actor." ) )
                                .Integer( "offset", "Matches to skip ( default 0 )." )
                                .Integer( "limit", "Matches to return ( default 50, at most 500 )." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };

                if ( !world ) {
                    return;
                }

                std::string error{};
                const core::u64 under{ call.Has( "under" ) ? ResolveActor( *world, call.Argument( "under" ), error ) : 0 };

                if ( call.Has( "under" ) && under == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                const auto name{ ToLower( call.Get<std::string>( "name", {} ) ) };
                const auto componentName{ call.Get<std::string>( "component", {} ) };
                const auto* component{ componentName.empty() ? nullptr : FindComponentEntry( eastl::string_view{ componentName.data(), componentName.size() } ) };

                if ( !componentName.empty() && !component ) {
                    call.Finish( ToolResult::Error( fmt::format( "Unknown component \"{}\"; list_component_types names them.", componentName ) ) );
                    return;
                }

                eastl::vector<core::u64> ids{};

                for ( const auto& [id, actor]: world->GetActors() ) {
                    const auto& tag{ actor->GetComponent<scene::TagComponent>().GetTag() };

                    if ( !name.empty() && ToLower( std::string{ tag.data(), tag.size() } ).find( name ) == std::string::npos ) {
                        continue;
                    }

                    if ( component && !component->mHas( *actor ) ) {
                        continue;
                    }

                    if ( under != 0 && !IsDescendant( *world, id, under ) ) {
                        continue;
                    }

                    ids.push_back( id );
                }

                eastl::sort( ids.begin(), ids.end() );

                const auto offset{ std::clamp<core::i64>( call.Get<core::i64>( "offset", 0 ), 0, static_cast<core::i64>( ids.size() ) ) };
                const auto limit{ std::clamp<core::i64>( call.Get<core::i64>( "limit", kDefaultPageSize ), 1, kMaxPageSize ) };
                const auto end{ std::min<core::i64>( offset + limit, static_cast<core::i64>( ids.size() ) ) };

                nlohmann::json actors = nlohmann::json::array();

                for ( auto index{ offset }; index < end; ++index ) {
                    const auto* actor{ world->FindByID( ids[index] ) };
                    actors.push_back( {
                        { "guid", ids[index] },
                        { "path", GetActorPath( *world, ids[index] ) },
                        { "components", GetComponentNames( *actor ) },
                    } );
                }

                call.Finish( ToolResult::Json( { { "total", ids.size() }, { "offset", offset }, { "actors", std::move( actors ) } } ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "get_actor",
            .mTitle = "Read an actor",
            .mDescription = "An actor's summary, and in record its components as the scene file writes them, with every field. set_component_fields takes the same keys.",
            .mGroup = "Scene",
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .Boolean( "include_children", "Write the children's records too ( default false: their GUIDs only )." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };

                if ( !world ) {
                    return;
                }

                std::string error{};
                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };

                if ( id == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                auto actor = DescribeActor( *world, id );
                actor["record"] = GetActorRecord( *world, id, call.Get<bool>( "include_children", false ) );
                call.Finish( ToolResult::Json( std::move( actor ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "get_selection",
            .mTitle = "Read the selection",
            .mDescription = "The actors selected in the editor, the most recent last.",
            .mGroup = "Scene",
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };

                if ( world ) {
                    call.Finish( ToolResult::Json( Describe( *world, context.mEditorState->mSelectedEntityIDs ) ) );
                }
            },
        } );

        catalog.Register( Tool{
            .mName = "list_component_types",
            .mTitle = "List component types",
            .mDescription = "The components add_component accepts, by category. Script behaviours are added with add_behaviour.",
            .mGroup = "Scene",
            .mHandler = []( ToolCall& call ) {
                nlohmann::json types = nlohmann::json::array();

                for ( const auto& entry: GetComponentCatalog() ) {
                    types.push_back( {
                        { "name", std::string_view{ entry.mTypeName.data(), entry.mTypeName.size() } },
                        { "category", GetCategoryName( entry.mCategory ) },
                    } );
                }

                call.Finish( ToolResult::Json( std::move( types ) ) );
            },
        } );
    }

    // Kinds create_actor offers, and what the editor's menus create for each.
    static auto MakeCreateInfo( EditorState& state, const std::string& kind, const std::filesystem::path& projectFolder, const std::string& model, scene::ActorCreateInfo& info, std::string& error ) -> bool {
        using scene::ActorType;
        using renderer::LightType;

        const auto light{ [&]( const LightType type ) {
            info.mEntityType = ActorType::eLight;
            info.mLightType = type;
            return true;
        } };

        const auto prefab{ [&]( const PrefabModelType type ) {
            info.mEntityType = ActorType::eMesh;
            info.mModelAsset = state.GetPrefabReference( type );
            return true;
        } };

        if ( kind.empty() || kind == "empty" ) {
            info.mEntityType = ActorType::eEmpty;
            return true;
        }

        if ( kind == "cube" ) return prefab( PrefabModelType::eCube );
        if ( kind == "sphere" ) return prefab( PrefabModelType::eSphere );
        if ( kind == "cone" ) return prefab( PrefabModelType::eCone );
        if ( kind == "cylinder" ) return prefab( PrefabModelType::eCylinder );
        if ( kind == "directional_light" ) return light( LightType::eDirectional );
        if ( kind == "point_light" ) return light( LightType::ePoint );
        if ( kind == "spot_light" ) return light( LightType::eSpot );
        if ( kind == "sky_light" ) return light( LightType::eSkyLight );

        if ( kind == "camera" ) {
            info.mEntityType = ActorType::eCamera;
            return true;
        }

        if ( kind == "model" ) {
            const std::filesystem::path relative{ model };
            const auto path{ relative.is_absolute() ? relative : projectFolder / relative };

            if ( model.empty() || !std::filesystem::is_regular_file( path ) ) {
                error = fmt::format( "The model file \"{}\" does not exist.", path.string() );
                return false;
            }

            info.mEntityType = ActorType::eMesh;
            info.mModelAsset = asset::AssetRef<asset::Model>{ filesystem::Path{ path } };
            return true;
        }

        error = fmt::format( "Unknown kind \"{}\".", kind );
        return false;
    }

    static auto RegisterWriteTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "create_actor",
            .mTitle = "Create an actor",
            .mDescription = "Creates an actor ( empty, primitive, light, camera or a model file ), optionally under a parent and posed. Returns it once the scene holds it, selected.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .String( "name", "The actor's name; the kind's name when absent." )
                                .Enum( "kind", "What to create ( default empty ).", { "empty", "cube", "sphere", "cone", "cylinder", "directional_light", "point_light", "spot_light", "sky_light", "camera", "model" } )
                                .String( "model", "For kind model: a .gltf, .glb, .fbx or .obj file, relative to the project folder." )
                                .Property( "parent", ActorReferenceSchema( "The parent; a root actor when absent." ) )
                                .Vector3( "position", "Position relative to the parent, metres." )
                                .Vector3( "rotation", "Euler angles, degrees ( applied Y, X, Z )." )
                                .Vector3( "scale", "Scale." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };

                if ( !world ) {
                    return;
                }

                auto& state{ *context.mEditorState };
                std::string error{};
                scene::ActorCreateInfo info{};

                if ( call.Has( "parent" ) ) {
                    const auto parent{ ResolveActor( *world, call.Argument( "parent" ), error ) };

                    if ( parent == 0 ) {
                        call.Finish( ToolResult::Error( error ) );
                        return;
                    }

                    info.mRoot = world->FindByID( parent );
                }

                const auto kind{ call.Get<std::string>( "kind", "empty" ) };
                const auto projectFolder{ context.mProject ? context.mProject->GetLocation().GetPathTyped<std::filesystem::path>().parent_path() : std::filesystem::path{} };

                if ( !MakeCreateInfo( state, kind, projectFolder, call.Get<std::string>( "model", {} ), info, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                const auto name{ call.Get<std::string>( "name", kind ) };
                info.mName = eastl::string{ name.data(), name.size() };

                state.mUndo.BeginTransaction( state, eastl::string{ MakeUndoLabel( fmt::format( "Create {}", name ) ).c_str() } );
                const auto id{ PushActor( state, info ) };
                state.mUndo.EndTransaction( state );

                // The world creates queued actors during its update; models publish their meshes later still.
                call.Wait( [&context, id]( ToolCall& waiting ) {
                    auto* scene{ context.mEditorState->mActiveScene };
                    auto* actor{ scene ? scene->FindByID( id ) : nullptr };

                    if ( !actor ) {
                        return;
                    }

                    if ( waiting.Has( "position" ) || waiting.Has( "rotation" ) || waiting.Has( "scale" ) ) {
                        std::string poseError{};
                        const auto local{ ComposeTransform( actor->GetComponent<scene::TransformComponent>(), waiting.GetArguments(), poseError ) };

                        if ( !local ) {
                            waiting.Finish( ToolResult::Error( fmt::format( "Created {}, but not posed: {}", id, poseError ) ) );
                            return;
                        }

                        scene->SetLocalTransform( id, *local, true );
                    }

                    context.mEditorState->SelectEntities( { id } );
                    waiting.Finish( ToolResult::Json( DescribeActor( *scene, id ) ) );
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "delete_actors",
            .mTitle = "Delete actors",
            .mDescription = "Deletes actors with their children, as one undo step.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Array( "actors", "The actors.", ActorReferenceSchema( "An actor." ), true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                eastl::vector<core::u64> ids{};
                std::string error{};

                if ( !world ) {
                    return;
                }

                if ( !ResolveActors( *world, call.Argument( "actors" ), ids, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                auto& state{ *context.mEditorState };
                state.mUndo.BeginTransaction( state, eastl::string{ MakeUndoLabel( fmt::format( "Delete {} actors", ids.size() ) ).c_str() } );
                DeleteActors( state, ids );
                state.mUndo.EndTransaction( state );
                call.Finish( ToolResult::Text( fmt::format( "Deleted {} actors.", ids.size() ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "duplicate_actors",
            .mTitle = "Duplicate actors",
            .mDescription = "Duplicates actors with their children beside the originals; returns the copies.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Array( "actors", "The actors.", ActorReferenceSchema( "An actor." ), true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                eastl::vector<core::u64> ids{};
                std::string error{};

                if ( !world ) {
                    return;
                }

                if ( !ResolveActors( *world, call.Argument( "actors" ), ids, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                auto& state{ *context.mEditorState };
                state.mUndo.BeginTransaction( state, eastl::string{ MakeUndoLabel( fmt::format( "Duplicate {} actors", ids.size() ) ).c_str() } );
                const auto copies{ DuplicateActors( state, ids ) };
                state.mUndo.EndTransaction( state );
                call.Finish( ToolResult::Json( Describe( *world, copies ) ) );
            },
        } );

        nlohmann::json pose{ SchemaBuilder{}
                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                .Vector3( "position", "Position relative to the parent, metres." )
                .Vector3( "rotation", "Euler angles, degrees ( applied Y, X, Z )." )
                .Vector3( "scale", "Scale." )
                .Build() };

        catalog.Register( Tool{
            .mName = "set_transforms",
            .mTitle = "Move actors",
            .mDescription = "Sets the local position, rotation or scale of many actors as one undo step; what is left out keeps its value. Children move with their parents.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Array( "transforms", "One entry an actor.", std::move( pose ), true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };

                if ( !world ) {
                    return;
                }

                const auto& entries = call.Argument( "transforms" );
                eastl::vector<TransformCommand::Record> records{};
                std::string error{};

                for ( const auto& entry: entries ) {
                    const auto id{ ResolveActor( *world, GetMember<nlohmann::json>( entry, "actor", nullptr ), error ) };

                    if ( id == 0 ) {
                        call.Finish( ToolResult::Error( error ) );
                        return;
                    }

                    const auto& transform{ world->FindByID( id )->GetComponent<scene::TransformComponent>() };
                    const auto after{ ComposeTransform( transform, entry, error ) };

                    if ( !after ) {
                        call.Finish( ToolResult::Error( error ) );
                        return;
                    }

                    records.push_back( { .mID = id, .mBefore = transform.GetTransform(), .mAfter = *after } );
                }

                if ( records.empty() ) {
                    call.Finish( ToolResult::Error( "No transforms given." ) );
                    return;
                }

                for ( const auto& record: records ) {
                    world->SetLocalTransform( record.mID, record.mAfter, true );
                }

                const auto count{ records.size() };
                auto& state{ *context.mEditorState };
                const auto label{ MakeUndoLabel( fmt::format( "Move {} actors", count ) ) };
                state.mUndo.Push( state, eastl::string_view{ label.data(), label.size() }, eastl::make_unique<TransformCommand>( eastl::move( records ) ) );
                call.Finish( ToolResult::Text( fmt::format( "Moved {} actors.", count ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "reparent",
            .mTitle = "Reparent actors",
            .mDescription = "Moves actors under a new parent, or to the root when parent is null. World poses change with the parent; set_transforms after if needed.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Array( "actors", "The actors to move.", ActorReferenceSchema( "An actor." ), true )
                                .Property( "parent", ActorReferenceSchema( "The new parent; absent or null for the root." ) )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                eastl::vector<core::u64> ids{};
                std::string error{};

                if ( !world ) {
                    return;
                }

                if ( !ResolveActors( *world, call.Argument( "actors" ), ids, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                const auto& reference = call.Argument( "parent" );
                const core::u64 parent{ reference.is_null() ? 0 : ResolveActor( *world, reference, error ) };

                if ( !reference.is_null() && parent == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                {
                    const auto label{ MakeUndoLabel( fmt::format( "Reparent {} actors", ids.size() ) ) };
                    const ScopedActorEdit edit{ *context.mEditorState, eastl::string_view{ label.data(), label.size() }, ids };

                    for ( const auto id: ids ) {
                        world->MoveActorInHierarchy( id, parent );
                    }
                }

                // The world refuses cycles ( an actor under its own child ): report those.
                eastl::vector<core::u64> refused{};

                for ( const auto id: ids ) {
                    if ( world->GetHierarchyParent( id ) != parent ) {
                        refused.push_back( id );
                    }
                }

                if ( !refused.empty() ) {
                    call.Finish( ToolResult::Error( fmt::format( "{} of {} actors could not move there ( an actor cannot go under its own descendant ).", refused.size(), ids.size() ) ) );
                    return;
                }

                call.Finish( ToolResult::Json( Describe( *world, ids ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "add_component",
            .mTitle = "Add a component",
            .mDescription = "Adds a component with the editor's defaults, then sets the given fields ( keys as get_actor shows them ), as one undo step.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .String( "component", "The component's scene-file key ( list_component_types ).", true )
                                .Object( "fields", "Fields to set after adding, by their scene-file keys." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                std::string error{};

                if ( !world ) {
                    return;
                }

                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };
                const auto name{ call.Get<std::string>( "component", {} ) };
                const auto* entry{ FindComponentEntry( eastl::string_view{ name.data(), name.size() } ) };

                if ( id == 0 || !entry ) {
                    call.Finish( ToolResult::Error( id == 0 ? error : fmt::format( "Unknown component \"{}\"; list_component_types names them.", name ) ) );
                    return;
                }

                auto& actor{ *world->FindByID( id ) };

                if ( !entry->mIsAvailable( world, actor ) ) {
                    call.Finish( ToolResult::Error( fmt::format( "{} cannot take a {}: it has one, or a component that excludes it, or the scene's physics cannot simulate it.", GetActorPath( *world, id ), name ) ) );
                    return;
                }

                const auto fields = GetMember<nlohmann::json>( call.GetArguments(), "fields", nlohmann::json::object() );
                const RecordEdit edit{
                    .mLive = [&]() { entry->mAdd( actor ); },
                    .mRecords = [&]( YAML::Node objects ) {
                        if ( !fields.empty() ) {
                            MergeFields( FindActorRecord( objects, id )[name], fields, name );
                        }
                    },
                };

                if ( !EditActorRecords( *context.mEditorState, MakeUndoLabel( fmt::format( "Add {}", name ) ), eastl::span<const core::u64>{ &id, 1 }, edit, error ) ) {
                    call.Finish( ToolResult::Error( fmt::format( "The scene rejected the component: {}", error ) ) );
                    return;
                }

                call.Finish( ToolResult::Json( GetActorRecord( *world, id, false ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "remove_component",
            .mTitle = "Remove a component",
            .mDescription = "Removes a component ( or \"Behaviours\", every script behaviour ) from an actor.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .String( "component", "The component's scene-file key.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                std::string error{};

                if ( !world ) {
                    return;
                }

                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };
                const auto name{ call.Get<std::string>( "component", {} ) };

                if ( id == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                if ( name == kTagComponent || name == kTransformComponent ) {
                    call.Finish( ToolResult::Error( "Every actor keeps its TagComponent and TransformComponent." ) );
                    return;
                }

                const RecordEdit edit{
                    .mRecords = [&]( YAML::Node objects ) {
                        auto record{ FindActorRecord( objects, id ) };

                        if ( !record[name] ) {
                            throw std::runtime_error{ fmt::format( "the actor has no {}", name ) };
                        }

                        record.remove( name );
                    },
                };

                if ( !EditActorRecords( *context.mEditorState, MakeUndoLabel( fmt::format( "Remove {}", name ) ), eastl::span<const core::u64>{ &id, 1 }, edit, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                call.Finish( ToolResult::Text( fmt::format( "Removed {} from {}.", name, GetActorPath( *world, id ) ) ) );
            },
        } );

        nlohmann::json fieldEdit{ SchemaBuilder{}
                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                .String( "component", "The component's scene-file key ( TagComponent to rename: Name ).", true )
                .Object( "fields", "New values by key, as get_actor shows them; vectors are arrays of numbers, nested maps merge.", true )
                .Build() };

        catalog.Register( Tool{
            .mName = "set_component_fields",
            .mTitle = "Set component fields",
            .mDescription = "Sets fields of components on many actors as one undo step. Keys and value shapes are the ones get_actor writes; unknown keys are refused.",
            .mGroup = "Scene",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Array( "edits", "One entry an actor and component.", std::move( fieldEdit ), true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetEditableScene( context, call ) };
                std::string error{};

                if ( !world ) {
                    return;
                }

                struct FieldEdit {
                    core::u64 mID{};
                    std::string mComponent{};
                    nlohmann::json mFields{};
                };

                eastl::vector<FieldEdit> edits{};
                eastl::vector<core::u64> ids{};

                for ( const auto& entry: GetMember<nlohmann::json>( call.GetArguments(), "edits", nlohmann::json::array() ) ) {
                    const auto id{ ResolveActor( *world, GetMember<nlohmann::json>( entry, "actor", nullptr ), error ) };

                    if ( id == 0 ) {
                        call.Finish( ToolResult::Error( error ) );
                        return;
                    }

                    edits.push_back( { .mID = id, .mComponent = GetMember<std::string>( entry, "component", {} ), .mFields = GetMember<nlohmann::json>( entry, "fields", nlohmann::json::object() ) } );

                    if ( eastl::find( ids.begin(), ids.end(), id ) == ids.end() ) {
                        ids.push_back( id );
                    }
                }

                if ( edits.empty() ) {
                    call.Finish( ToolResult::Error( "No edits given." ) );
                    return;
                }

                const RecordEdit edit{
                    .mRecords = [&]( YAML::Node objects ) {
                        for ( const auto& fieldEdit: edits ) {
                            auto record{ FindActorRecord( objects, fieldEdit.mID ) };
                            auto component{ record[fieldEdit.mComponent] };

                            if ( !component ) {
                                throw std::runtime_error{ fmt::format( "{} has no {}", GetActorPath( *world, fieldEdit.mID ), fieldEdit.mComponent ) };
                            }

                            MergeFields( component, fieldEdit.mFields, fieldEdit.mComponent );
                        }
                    },
                };

                if ( !EditActorRecords( *context.mEditorState, MakeUndoLabel( fmt::format( "Edit {} actors", ids.size() ) ), ids, edit, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                call.Finish( ToolResult::Text( fmt::format( "Set {} components on {} actors.", edits.size(), ids.size() ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "select",
            .mTitle = "Select actors",
            .mDescription = "Selects actors in the editor, so the user sees what the agent means.",
            .mGroup = "Scene",
            .mInputSchema = SchemaBuilder{}
                                .Array( "actors", "The actors; empty clears the selection.", ActorReferenceSchema( "An actor." ), true )
                                .Boolean( "append", "Add to the selection instead of replacing it." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* world{ GetReadableScene( context, call ) };
                eastl::vector<core::u64> ids{};
                std::string error{};

                if ( !world ) {
                    return;
                }

                const auto& references = call.Argument( "actors" );

                if ( !references.empty() && !ResolveActors( *world, references, ids, error ) ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                context.mEditorState->SelectEntities( ids, call.Get<bool>( "append", false ) );
                call.Finish( ToolResult::Text( fmt::format( "{} actors selected.", context.mEditorState->mSelectedEntityIDs.size() ) ) );
            },
        } );
    }

    auto RegisterSceneTools( Catalog& catalog, EditorContext& context ) -> void {
        RegisterReadTools( catalog, context );
        RegisterWriteTools( catalog, context );
    }
}// namespace mikoto::editor::mcp
