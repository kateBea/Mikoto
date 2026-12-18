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

#include <stb_image.h>
#include <stb_image_write.h>

#include <Math/Bounds.hh>

#include <Project/Project.hh>

#include <Renderer/Core/SceneRenderer.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

#include <Application/EditorState.hh>
#include <Application/RenderOutputViews.hh>
#include <Application/SettingsUndo.hh>

#include <Layers/EditorContext.hh>

#include <Mcp/McpSceneAccess.hh>
#include <Mcp/McpTools.hh>

namespace mikoto::editor::mcp {

    static constexpr core::i64 kDefaultImageWidth{ 1024 };
    static constexpr core::i64 kMinImageWidth{ 64 };
    static constexpr core::i32 kRgbaChannels{ 4 };

    // The view must render a frame within this time, or it is hidden.
    static constexpr std::chrono::seconds kCaptureTimeout{ 10 };

    // Framing: the actor's bounding sphere fills the view with this margin, seen from above and in front.
    static constexpr core::f32 kFrameMargin{ 1.4f };
    static constexpr core::f32 kMinimumRadius{ 0.5f };
    static constexpr core::float3 kFrameDirection{ 0.6f, 0.5f, 0.8f };

    struct Image {
        std::vector<core::u8> mPixels{};
        core::i32 mWidth{};
        core::i32 mHeight{};
    };

    // Averages blocks of factor × factor pixels; the factor makes the width at most maxWidth.
    static auto Downscale( const Image& source, const core::i32 maxWidth ) -> Image {
        const core::i32 factor{ ( source.mWidth + maxWidth - 1 ) / maxWidth };

        if ( factor <= 1 ) {
            return source;
        }

        Image result{ .mWidth = source.mWidth / factor, .mHeight = source.mHeight / factor };
        result.mPixels.resize( static_cast<core::usize>( result.mWidth ) * result.mHeight * kRgbaChannels );
        const core::u32 samples{ static_cast<core::u32>( factor * factor ) };

        for ( core::i32 y{}; y < result.mHeight; ++y ) {
            for ( core::i32 x{}; x < result.mWidth; ++x ) {
                for ( core::i32 channel{}; channel < kRgbaChannels; ++channel ) {
                    core::u32 sum{};

                    for ( core::i32 dy{}; dy < factor; ++dy ) {
                        for ( core::i32 dx{}; dx < factor; ++dx ) {
                            const auto index{ ( static_cast<core::usize>( y * factor + dy ) * source.mWidth + x * factor + dx ) * kRgbaChannels + channel };
                            sum += source.mPixels[index];
                        }
                    }

                    result.mPixels[( static_cast<core::usize>( y ) * result.mWidth + x ) * kRgbaChannels + channel] = static_cast<core::u8>( sum / samples );
                }
            }
        }

        return result;
    }

    // A whole PNG: decoding fails while the capture is still being written.
    static auto LoadImage( const std::filesystem::path& path ) -> eastl::optional<Image> {
        core::i32 width{};
        core::i32 height{};
        core::i32 channels{};
        auto* pixels{ stbi_load( path.string().c_str(), &width, &height, &channels, kRgbaChannels ) };

        if ( !pixels ) {
            return eastl::nullopt;
        }

        Image image{ .mPixels = std::vector<core::u8>( pixels, pixels + static_cast<core::usize>( width ) * height * kRgbaChannels ), .mWidth = width, .mHeight = height };
        stbi_image_free( pixels );
        return image;
    }

    static auto EncodePng( const Image& image ) -> std::vector<core::u8> {
        std::vector<core::u8> png{};
        stbi_write_png_to_func(
            []( void* context, void* data, const int size ) {
                auto& bytes{ *static_cast<std::vector<core::u8>*>( context ) };
                const auto* begin{ static_cast<const core::u8*>( data ) };
                bytes.insert( bytes.end(), begin, begin + size );
            },
            &png, image.mWidth, image.mHeight, kRgbaChannels, image.mPixels.data(), image.mWidth * kRgbaChannels );
        return png;
    }

    static auto MakeCapturePath() -> std::filesystem::path {
        std::error_code error{};
        const auto folder{ std::filesystem::temp_directory_path( error ) / "MikotoMcp" };
        std::filesystem::create_directories( folder, error );
        return folder / fmt::format( "capture-{}.png", std::chrono::steady_clock::now().time_since_epoch().count() );
    }

    // The bounds of the actor's meshes and its descendants', in the world's origin-relative space.
    static auto GetActorBounds( const scene::World& world, const core::u64 id, math::Bounds& bounds ) -> void {
        const auto* actor{ world.FindByID( id ) };

        if ( !actor ) {
            return;
        }

        const auto& transform{ actor->GetComponent<scene::TransformComponent>() };

        if ( actor->HasComponent<scene::MeshComponent>() ) {
            const auto& mesh{ actor->GetComponent<scene::MeshComponent>() };

            if ( mesh.HasMesh() ) {
                if ( const auto meshBounds{ mesh.GetMesh()->GetTransformedBounds( transform.GetWorldTransform() ) }; meshBounds.mIsValid ) {
                    bounds.Include( meshBounds.mMinimum );
                    bounds.Include( meshBounds.mMaximum );
                }
            }
        }

        for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
            GetActorBounds( world, child, bounds );
        }
    }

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
                        requested = capture->RequestCapture( filesystem::Path{ path } );
                        return;
                    }

                    const auto image{ LoadImage( path ) };

                    if ( !image ) {
                        return;
                    }

                    std::error_code error{};
                    std::filesystem::remove( path, error );

                    const auto scaled{ Downscale( *image, maxWidth ) };
                    const auto png{ EncodePng( scaled ) };
                    auto result{ ToolResult::Text( fmt::format( "{} × {} pixels.", scaled.mWidth, scaled.mHeight ) ) };
                    result.AddImage( EncodeBase64( eastl::span<const core::u8>{ png.data(), png.size() } ), "image/png" );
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

                math::Bounds bounds{};
                GetActorBounds( *world, id, bounds );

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
            .mDescription = "The scene view's renderer settings and editor camera settings, as the project file saves them ( YAML ).",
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
            .mDescription = "Sets renderer or editor camera settings by the keys get_render_settings writes, as one undo step. Nested maps merge; unknown keys are refused.",
            .mGroup = "View",
            .mAccess = ToolAccess::eWrite,
            .mInputSchema = SchemaBuilder{}
                                .Object( "renderer", "Fields of the Renderer map." )
                                .Object( "camera", "Fields of the EditorCamera map." )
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

                auto document{ YAML::Load( before->c_str() ) };

                try {
                    if ( call.Has( "renderer" ) ) {
                        MergeFields( document["Renderer"], call.Argument( "renderer" ), "Renderer" );
                    }

                    if ( call.Has( "camera" ) ) {
                        MergeFields( document["EditorCamera"], call.Argument( "camera" ), "EditorCamera" );
                    }
                } catch ( const std::exception& error ) {
                    call.Finish( ToolResult::Error( error.what() ) );
                    return;
                }

                const std::string text{ YAML::Dump( document ) };
                auto settings{ state->mEditorRenderer->GetSettings() };
                project::Project::ApplyEditorSettings( eastl::string_view{ text.data(), text.size() }, *state->mEditorCamera, settings, state->mActiveScene );
                state->mEditorRenderer->ApplySettings( settings );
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
