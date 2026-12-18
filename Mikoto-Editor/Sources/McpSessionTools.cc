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


#include <filesystem>
#include <vector>

#include <EASTL/sort.h>

#include <fmt/format.h>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Application/EditorState.hh>

#include <Layers/EditorContext.hh>
#include <Layers/EditorWorkspace.hh>

#include <Mcp/McpSceneAccess.hh>
#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i64 kDefaultSnapshotActors{ 300 };
    static constexpr core::usize kIndentWidth{ 2 };

    static auto ToString( const eastl::string_view text ) -> std::string {
        return std::string{ text.data(), text.size() };
    }

    static auto ResolveProjectPath( const EditorContext& context, const std::string& relative ) -> filesystem::Path {
        const std::filesystem::path path{ relative };

        if ( path.is_absolute() || !context.mProject ) {
            return filesystem::Path{ path };
        }

        return filesystem::Path{ context.mProject->GetLocation().GetPathTyped<std::filesystem::path>().parent_path() / path };
    }

    static auto MakeStatus( const EditorContext& context ) -> nlohmann::json {
        const auto& state{ *context.mEditorState };
        const auto& undo{ state.mUndo };
        nlohmann::json status{
            { "project", context.mProject ? nlohmann::json( ToString( context.mProject->GetName() ) ) : nlohmann::json( nullptr ) },
            { "projectFolder", context.mProject ? nlohmann::json( context.mProject->GetLocation().GetPathTyped<std::filesystem::path>().parent_path().string() ) : nlohmann::json( nullptr ) },
            { "playing", state.mRuntimeActive },
            { "unsavedChanges", state.mHasUnsavedChanges },
            { "selection", nlohmann::json( std::vector<core::u64>{ state.mSelectedEntityIDs.begin(), state.mSelectedEntityIDs.end() } ) },
            { "undo", {
                          { "canUndo", undo.CanUndo() },
                          { "undoLabel", ToString( undo.GetUndoLabel() ) },
                          { "canRedo", undo.CanRedo() },
                          { "redoLabel", ToString( undo.GetRedoLabel() ) },
                      } },
        };

        if ( const auto* world{ state.mActiveScene } ) {
            status["scene"] = {
                { "name", ToString( world->GetName() ) },
                { "path", state.mActiveScenePath.GetC_Str() },
                { "actors", world->GetActorCount() },
            };
        }

        return status;
    }

    static auto SortedChildren( const scene::Actor& actor ) -> eastl::vector<core::u64> {
        eastl::vector<core::u64> ids{};

        for ( const auto child: actor.GetComponent<scene::RelationComponent>().GetChildren() ) {
            ids.push_back( child );
        }

        eastl::sort( ids.begin(), ids.end() );
        return ids;
    }

    // One line an actor: "- Name [guid] Components", children indented below.
    static auto WriteTree( const scene::World& world, const core::u64 id, const core::usize depth, core::i64& budget, std::string& text ) -> void {
        const auto* actor{ world.FindByID( id ) };

        if ( !actor || budget <= 0 ) {
            return;
        }

        --budget;
        std::string components{};

        for ( const auto& name: GetComponentNames( *actor ) ) {
            components += components.empty() ? " " : ", ";
            components += name.get<std::string>();
        }

        const auto& tag{ actor->GetComponent<scene::TagComponent>() };
        text += fmt::format( "{}- {} [{}]{}{}\n", std::string( depth * kIndentWidth, ' ' ), ToString( tag.GetTag() ), id, tag.IsActive() ? "" : " (inactive)", components );

        for ( const auto child: SortedChildren( *actor ) ) {
            WriteTree( world, child, depth + 1, budget, text );
        }
    }

    auto RegisterSessionTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "status",
            .mTitle = "Editor status",
            .mDescription = "The open project and scene, whether the editor is in Play, the selection, unsaved changes and the next undo and redo steps.",
            .mGroup = "Session",
            .mHandler = [&context]( ToolCall& call ) {
                if ( !context.mEditorState ) {
                    call.Finish( ToolResult::Error( "The editor is starting." ) );
                    return;
                }

                call.Finish( ToolResult::Json( MakeStatus( context ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "context_snapshot",
            .mTitle = "Scene overview",
            .mDescription = "The scene tree in a few lines an actor: name, GUID and components. Read this first to learn the scene; use get_actor for an actor's fields.",
            .mGroup = "Session",
            .mInputSchema = SchemaBuilder{}
                                .Integer( "max_actors", "Lines to write before stopping ( default 300 )." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };

                if ( !world ) {
                    return;
                }

                const auto limit{ call.Get<core::i64>( "max_actors", kDefaultSnapshotActors ) };
                auto budget{ limit };
                std::string text{ fmt::format( "Scene \"{}\" ( {} ), {} actors{}. Units are metres, Y is up; rotations are Euler degrees.\n",
                    ToString( world->GetName() ), context.mEditorState->mActiveScenePath.GetC_Str(), world->GetActorCount(),
                    context.mEditorState->mRuntimeActive ? ", in Play" : "" ) };

                eastl::vector<core::u64> roots{};

                for ( const auto* root: world->GetRootActors() ) {
                    roots.push_back( root->GetComponent<scene::TagComponent>().GetGuid() );
                }

                eastl::sort( roots.begin(), roots.end() );

                for ( const auto root: roots ) {
                    WriteTree( *world, root, 0, budget, text );
                }

                if ( budget <= 0 ) {
                    text += fmt::format( "… stopped after {} actors; use find_actors to page through the rest.\n", limit );
                }

                call.Finish( ToolResult::Text( text ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "save",
            .mTitle = "Save the scene",
            .mDescription = "Saves the open scene to its file, as Ctrl+S does.",
            .mGroup = "Session",
            .mAccess = ToolAccess::eExecute,
            .mHandler = [&context]( ToolCall& call ) {
                if ( !GetEditableScene( context, call ) ) {
                    return;
                }

                if ( context.mEditorState->mActiveScenePath.IsEmpty() ) {
                    call.Finish( ToolResult::Error( "The scene has no file yet: ask the user to save it once." ) );
                    return;
                }

                context.mWorkflowError.clear();
                context.mWorkspace->SaveScene();

                call.Wait( [&context]( ToolCall& waiting ) {
                    if ( context.mWorkspace->IsWorkspaceBusy() ) {
                        return;
                    }

                    if ( !context.mWorkflowError.empty() ) {
                        waiting.Finish( ToolResult::Error( context.mWorkflowError.c_str() ) );
                        return;
                    }

                    waiting.Finish( ToolResult::Text( fmt::format( "Saved {}.", context.mEditorState->mActiveScenePath.GetC_Str() ) ) );
                } );
            },
        } );

        catalog.Register( Tool{
            .mName = "open_scene",
            .mTitle = "Open a scene",
            .mDescription = "Opens a scene file of the project. Fails when the open scene has unsaved changes: save first, or ask the user.",
            .mGroup = "Session",
            .mAccess = ToolAccess::eExecute,
            .mInputSchema = SchemaBuilder{}
                                .String( "path", "The .mktscn file, relative to the project folder or absolute.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                if ( !context.mEditorState || context.mEditorState->mRuntimeActive ) {
                    call.Finish( ToolResult::Error( "Stop Play before opening a scene." ) );
                    return;
                }

                if ( context.mEditorState->mHasUnsavedChanges ) {
                    call.Finish( ToolResult::Error( "The open scene has unsaved changes: call save first, or ask the user." ) );
                    return;
                }

                const auto path{ ResolveProjectPath( context, call.Get<std::string>( "path", {} ) ) };

                if ( !path.Exists() ) {
                    call.Finish( ToolResult::Error( fmt::format( "{} does not exist.", path.GetC_Str() ) ) );
                    return;
                }

                context.mWorkflowError.clear();
                context.mWorkspace->OpenScene( path );

                call.Wait( [&context, path]( ToolCall& waiting ) {
                    if ( context.mWorkspace->IsWorkspaceBusy() ) {
                        return;
                    }

                    if ( !context.mWorkflowError.empty() ) {
                        waiting.Finish( ToolResult::Error( context.mWorkflowError.c_str() ) );
                        return;
                    }

                    waiting.Finish( ToolResult::Json( MakeStatus( context ) ) );
                } );
            },
        } );
    }

    // Steps an agent made carry the assistant prefix; the user's own are never undone by an agent.
    static auto IsAgentStep( const eastl::string_view label ) -> bool {
        const eastl::string_view prefix{ kUndoPrefix.data(), kUndoPrefix.size() };
        return label.size() >= prefix.size() && label.substr( 0, prefix.size() ) == prefix;
    }

    static auto RegisterHistoryTool( Catalog& catalog, EditorContext& context, const bool redo ) -> void {
        catalog.Register( Tool{
            .mName = redo ? "redo" : "undo",
            .mTitle = redo ? "Redo" : "Undo",
            .mDescription = redo ? "Redoes the next step if an agent made it." : "Undoes the newest step if an agent made it ( its label starts with \"Assistant:\" ). The user's own steps are left alone.",
            .mGroup = "History",
            .mAccess = ToolAccess::eWrite,
            .mHandler = [&context, redo]( ToolCall& call ) {
                if ( !GetEditableScene( context, call ) ) {
                    return;
                }

                auto& undo{ context.mEditorState->mUndo };
                const bool available{ redo ? undo.CanRedo() : undo.CanUndo() };
                const auto label{ redo ? undo.GetRedoLabel() : undo.GetUndoLabel() };

                if ( !available ) {
                    call.Finish( ToolResult::Error( redo ? "Nothing to redo." : "Nothing to undo." ) );
                    return;
                }

                if ( !IsAgentStep( label ) ) {
                    call.Finish( ToolResult::Error( fmt::format( "The step \"{}\" is the user's; ask them to undo it.", ToString( label ) ) ) );
                    return;
                }

                const auto index{ undo.GetIndex() };
                if ( redo ) {
                    undo.RequestRedo();
                }
                else {
                    undo.RequestUndo();
                }

                // Applied between frames, before the next update.
                call.Wait( [&context, index, label = ToString( label ), redo]( ToolCall& waiting ) {
                    if ( context.mEditorState->mUndo.GetIndex() == index ) {
                        return;
                    }

                    waiting.Finish( ToolResult::Text( fmt::format( "{} {}.", redo ? "Redid" : "Undid", label ) ) );
                } );
            },
        } );
    }

    auto RegisterHistoryTools( Catalog& catalog, EditorContext& context ) -> void {
        RegisterHistoryTool( catalog, context, false );
        RegisterHistoryTool( catalog, context, true );
    }
}// namespace mikoto::editor::mcp
