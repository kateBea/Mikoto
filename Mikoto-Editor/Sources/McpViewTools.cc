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


#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <vector>

#include <glm/glm.hpp>

#include <fmt/format.h>

#include <Math/Bounds.hh>

#include <Project/Project.hh>

#include <Graphics/Core/SceneRenderer.hh>

#include <Scene/GameView.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

#include <Application/EditorState.hh>
#include <Application/RenderOutputViews.hh>
#include <Application/SettingsUndo.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpPictures.hh>
#include <Mcp/McpSceneAccess.hh>
#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i64 kDefaultImageWidth{ 1024 };
    static constexpr core::i64 kMinImageWidth{ 64 };

    // The view must render a frame within this time, or it is hidden.
    static constexpr std::chrono::seconds kCaptureTimeout{ 10 };

    // Framing: the actor's bounding sphere fills the view with this margin, seen from above and in front.
    static constexpr core::f32 kFrameMargin{ 1.4f };
    static constexpr core::f32 kMinimumRadius{ 0.5f };
    static constexpr core::float3 kFrameDirection{ 0.6f, 0.5f, 0.8f };

    static auto RegisterCaptureTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "screenshot",
            .mTitle = "Screenshot",
            .mDescription = "The scene view ( the editor camera ) or the game view ( the scene's main camera, as Play shows it ) as a PNG image. The view's panel must be open; in Play the game view shows the running game.",
            .mGroup = "View",
            .mInputSchema = SchemaBuilder{}
                                .Enum( "view", "Which view ( default scene ).", { "scene", "game" } )
                                .Integer( "max_width", "Scales the image down to at most this width ( default 1024 ).", false )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const bool game{ call.Get<std::string>( "view", "scene" ) == "game" };
                auto* renderer{ context.mEditorState ? ( game ? context.mEditorState->mGameRenderer : context.mEditorState->mEditorRenderer ) : nullptr };
                auto* capture{ renderer ? renderer->GetCapture() : nullptr };

                if ( !capture ) {
                    call.Finish( ToolResult::Error( "That view cannot capture images ( no scene, or the compatibility renderer )." ) );
                    return;
                }

                const auto path{ MakeCapturePath() };
                const auto maxWidth{ static_cast<core::i32>( std::max( kMinImageWidth, call.Get<core::i64>( "max_width", kDefaultImageWidth ) ) ) };
                bool requested{ false };

                // The capture writes the next frame the view renders, once the GPU finished it.
                call.Wait( [capture, path, maxWidth, requested]( ToolCall& waiting ) mutable {
                    if ( waiting.GetElapsed() > kCaptureTimeout ) {
                        waiting.Finish( ToolResult::Error( "The view rendered no frame: open its panel ( Scene or Game ) and try again." ) );
                        return;
                    }

                    if ( !requested ) {
                        requested = capture->RequestCapture( { .mFile = filesystem::Path{ path } } );
                        return;
                    }

                    const auto picture{ ReadPicture( path, maxWidth ) };

                    if ( !picture ) {
                        return;
                    }

                    std::error_code error{};
                    std::filesystem::remove( path, error );
                    auto result{ ToolResult::Text( fmt::format( "{} × {} pixels.", picture->mWidth, picture->mHeight ) ) };
                    result.AddImage( picture->mData, "image/png" );
                    waiting.Finish( std::move( result ) );
                } );
            },
        } );
    }

    static auto RegisterCameraTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "focus",
            .mTitle = "Frame an actor",
            .mDescription = "Moves the editor camera to frame an actor and its children, and selects it. Then screenshot shows it.",
            .mGroup = "View",
            .mInputSchema = SchemaBuilder{}
                                .Property( "actor", ActorReferenceSchema( "The actor." ), true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                const auto* world{ GetReadableScene( context, call ) };
                auto* camera{ context.mEditorCamera.get() };
                std::string error{};

                if ( !world || !camera ) {
                    if ( world ) {
                        call.Finish( ToolResult::Error( "The editor camera is not ready." ) );
                    }

                    return;
                }

                const auto id{ ResolveActor( *world, call.Argument( "actor" ), error ) };

                if ( id == 0 ) {
                    call.Finish( ToolResult::Error( error ) );
                    return;
                }

                const auto bounds{ scene::GetActorBounds( *world, id ) };

                const auto& transform{ world->FindByID( id )->GetComponent<scene::TransformComponent>() };
                const core::float3 center{ bounds.mIsValid ? ( bounds.mMinimum + bounds.mMaximum ) * 0.5f : core::float3{ transform.GetWorldTransform()[3] } };
                const core::f32 radius{ bounds.mIsValid ? glm::max( glm::length( bounds.mMaximum - bounds.mMinimum ) * 0.5f, kMinimumRadius ) : kMinimumRadius };
                const core::f32 fieldOfView{ glm::radians( camera->GetFOV() ) };
                const core::f32 distance{ radius * kFrameMargin / glm::sin( fieldOfView * 0.5f ) };

                camera->LookAt( center + glm::normalize( kFrameDirection ) * distance, center );
                context.mEditorState->SelectEntities( { id } );
                call.Finish( ToolResult::Text( fmt::format( "Framed {}.", GetActorPath( *world, id ) ) ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "set_editor_camera",
            .mTitle = "Place the editor camera",
            .mDescription = "Puts the scene view's camera at a position, looking at a target. Coordinates are world metres.",
            .mGroup = "View",
            .mInputSchema = SchemaBuilder{}
                                .Vector3( "position", "Where the camera is.", true )
                                .Vector3( "target", "The point it looks at.", true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* camera{ context.mEditorCamera.get() };
                const auto position = call.Argument( "position" );
                const auto target = call.Argument( "target" );

                if ( !camera ) {
                    call.Finish( ToolResult::Error( "The editor camera is not ready." ) );
                    return;
                }

                const auto read{ []( const nlohmann::json& value, core::float3& vector ) {
                    if ( !value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number() ) {
                        return false;
                    }

                    vector = { value[0].get<core::f32>(), value[1].get<core::f32>(), value[2].get<core::f32>() };
                    return true;
                } };

                core::float3 from{};
                core::float3 to{};

                if ( !read( position, from ) || !read( target, to ) || from == to ) {
                    call.Finish( ToolResult::Error( "position and target must be three numbers each, and differ." ) );
                    return;
                }

                camera->LookAt( from, to );
                call.Finish( ToolResult::Text( "Camera placed." ) );
            },
        } );
    }

    static auto RegisterRenderTools( Catalog& catalog, EditorContext& context ) -> void {
        catalog.Register( Tool{
            .mName = "get_render_settings",
            .mTitle = "Read the render settings",
            .mDescription = "The renderer settings, the editor camera and the scene view's grid and selection outline, as the project file saves them ( YAML ).",
            .mGroup = "View",
            .mHandler = [&context]( ToolCall& call ) {
                const auto text{ context.mEditorState ? CaptureProjectSettings( *context.mEditorState ) : eastl::nullopt };

                if ( !text ) {
                    call.Finish( ToolResult::Error( "No scene view is open." ) );
                    return;
                }

                call.Finish( ToolResult::Text( text->c_str() ) );
            },
        } );

        catalog.Register( Tool{
            .mName = "set_render_settings",
            .mTitle = "Change the render settings",
            .mDescription = "Sets renderer, editor camera or scene view settings by the keys get_render_settings writes, as one undo step. Nested maps merge; unknown keys are refused.",
            .mGroup = "View",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Object( "renderer", "Fields of the Renderer map." )
                                .Object( "camera", "Fields of the EditorCamera map." )
                                .Object( "scene_view", "Fields of the SceneView map: the grid and the outline of the selection." )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                if ( !GetEditableScene( context, call ) ) {
                    return;
                }

                auto* state{ context.mEditorState.get() };
                const auto before{ CaptureProjectSettings( *state ) };

                if ( !before ) {
                    call.Finish( ToolResult::Error( "No scene view is open." ) );
                    return;
                }

                auto document{ core::YamlParser::Parse( before->c_str() ) };

                try {
                    if ( call.Has( "renderer" ) ) {
                        MergeFields( document["Renderer"], call.Argument( "renderer" ), "Renderer" );
                    }

                    if ( call.Has( "camera" ) ) {
                        MergeFields( document["EditorCamera"], call.Argument( "camera" ), "EditorCamera" );
                    }

                    if ( call.Has( "scene_view" ) ) {
                        MergeFields( document["SceneView"], call.Argument( "scene_view" ), "SceneView" );
                    }
                } catch ( const std::exception& error ) {
                    call.Finish( ToolResult::Error( error.what() ) );
                    return;
                }

                const std::string text{ core::YamlParser::Write( document ) };
                ApplyProjectSettings( *state, eastl::string{ text.data(), text.size() } );
                state->mFinalComposition = state->mEditorRenderer->GetFinalImage();

                if ( auto after{ CaptureProjectSettings( *state ) }; after && *after != *before ) {
                    state->mUndo.BeginTransaction( *state, eastl::string{ MakeUndoLabel( "Change render settings" ).c_str() } );
                    RecordProjectSettings( *state, *before, eastl::move( *after ) );
                    state->mUndo.EndTransaction( *state );
                }

                call.Finish( ToolResult::Text( "Applied." ) );
            },
        } );

        nlohmann::json views = nlohmann::json::array();

        for ( const auto& name: GetRenderOutputNames() ) {
            views.push_back( std::string{ name.c_str() } );
        }

        catalog.Register( Tool{
            .mName = "set_debug_view",
            .mTitle = "Show a debug view",
            .mDescription = "Shows one of the scene view's outputs ( G-buffer, overdraw, light clusters… ), as the view menu does; \"Default\" returns to the final image.",
            .mGroup = "View",
            .mInputSchema = SchemaBuilder{}
                                .Property( "view", { { "type", "string" }, { "description", "The output to show." }, { "enum", std::move( views ) } }, true )
                                .Build(),
            .mHandler = [&context]( ToolCall& call ) {
                auto* state{ context.mEditorState.get() };
                const auto name{ call.Get<std::string>( "view", {} ) };

                if ( !state || !state->mEditorRenderer ) {
                    call.Finish( ToolResult::Error( "No scene view is open." ) );
                    return;
                }

                if ( !SetRenderOutput( *state->mEditorRenderer, state->mFinalComposition, eastl::string_view{ name.data(), name.size() } ) ) {
                    call.Finish( ToolResult::Error( fmt::format( "Unknown view \"{}\".", name ) ) );
                    return;
                }

                call.Finish( ToolResult::Text( fmt::format( "Showing {}.", name ) ) );
            },
        } );
    }

    auto RegisterViewTools( Catalog& catalog, EditorContext& context ) -> void {
        RegisterCaptureTools( catalog, context );
        RegisterCameraTools( catalog, context );
        RegisterRenderTools( catalog, context );
    }
}// namespace mikoto::editor::mcp
