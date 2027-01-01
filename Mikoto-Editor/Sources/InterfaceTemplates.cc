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
#include <system_error>

#include <EASTL/string.h>
#include <EASTL/utility.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Application/BehaviourInspector.hh>
#include <Application/InterfaceTemplates.hh>
#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Gui/Canvas.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/ScriptingService.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using renderer::Canvas;
    using renderer::CanvasCommand;
    using renderer::CanvasCommandType;
    using renderer::CanvasElementId;
    using renderer::CanvasLayoutMode;
    using renderer::CanvasRectTransform;
    using renderer::rhi::Color;

    // Games find the menu by this name, and the script its elements by theirs: they are the same in all languages.
    static constexpr cstr kMenuName{ "Controls menu" };
    static constexpr cstr kMenuScript{ "ControlsMenu.luau" };
    static constexpr cstr kMapScript{ "MapCamera.luau" };

    static constexpr i32 kRows{ 8 };
    static constexpr i32 kKeysPerRow{ 3 };

    // In the canvas's pixels, 1920 by 1080.
    static constexpr float2 kPanelSize{ 960.0f, 800.0f };
    static constexpr f32 kMargin{ 40.0f };
    static constexpr f32 kPanelRounding{ 12.0f };
    static constexpr f32 kButtonRounding{ 6.0f };
    static constexpr f32 kTitleSize{ 40.0f };
    static constexpr f32 kTextSize{ 24.0f };
    static constexpr f32 kHintSize{ 20.0f };
    static constexpr f32 kFirstRow{ 112.0f };
    static constexpr f32 kRowStep{ 64.0f };
    static constexpr f32 kTextDrop{ 10.0f }; // a text beside a button sits at the height of its label
    static constexpr float2 kKeySize{ 196.0f, 48.0f };
    static constexpr f32 kKeyGap{ 12.0f };
    static constexpr float2 kButtonSize{ 196.0f, 52.0f };

    static constexpr f32 kMapSize{ 256.0f };
    static constexpr f32 kMapFrame{ 6.0f };
    static constexpr f32 kMapInset{ 32.0f };
    static constexpr f32 kMarkerSize{ 14.0f };
    static constexpr f32 kMapMeters{ 40.0f }; // what the map shows from one side to the other
    static constexpr f32 kMapCameraHeight{ 50.0f };
    static constexpr u32 kMapFrameRate{ 20 };

    static constexpr float4 kShadeColor{ 0.0f, 0.0f, 0.0f, 0.6f };
    static constexpr float4 kPanelColor{ 0.11f, 0.11f, 0.12f, 1.0f };
    static constexpr float4 kKeyColor{ 0.21f, 0.21f, 0.23f, 1.0f };
    static constexpr float4 kButtonColor{ 0.29f, 0.29f, 0.32f, 1.0f };
    static constexpr float4 kTextColor{ 0.92f, 0.92f, 0.92f, 1.0f };
    static constexpr float4 kMarkerColor{ 0.91f, 0.75f, 0.49f, 1.0f };
    static constexpr float4 kHintColor{ 0.65f, 0.65f, 0.67f, 1.0f };

    static auto MakePlace( const float2 &position, const float2 &size ) -> CanvasRectTransform {
        return {
            .mPivot = float2{ 0.0f },
            .mAnchoredPosition = position,
            .mSizeDelta = size,
            .mLayoutMode = CanvasLayoutMode::eAnchored,
        };
    }

    static auto AddBox( Canvas &canvas, const cstr name, const CanvasElementId parent, const CanvasRectTransform &place, const float4 &color, const f32 rounding ) -> CanvasElementId {
        CanvasCommand element{};
        element.mType = CanvasCommandType::eQuad;
        element.mName = name;
        element.mTransform = place;
        element.mColor = Color{ color };
        element.mRounding = rounding;
        return canvas.AddElement( eastl::move( element ), parent );
    }

    static auto AddText( Canvas &canvas, eastl::string name, const CanvasElementId parent, const CanvasRectTransform &place, const cstr text, const float4 &color, const f32 size ) -> void {
        CanvasCommand element{};
        element.mType = CanvasCommandType::eText;
        element.mName = eastl::move( name );
        element.mTransform = place;
        element.mText = text;
        element.mColor = Color{ color };
        element.mFontSize = size;
        ( void )canvas.AddElement( eastl::move( element ), parent );
    }

    static auto AddButton( Canvas &canvas, eastl::string name, const CanvasElementId parent, const CanvasRectTransform &place, const cstr text, const float4 &color ) -> void {
        CanvasCommand element{};
        element.mType = CanvasCommandType::eButton;
        element.mName = eastl::move( name );
        element.mTransform = place;
        element.mText = text;
        element.mColor = Color{ color };
        element.mRounding = kButtonRounding;
        element.mFontSize = kHintSize;
        ( void )canvas.AddElement( eastl::move( element ), parent );
    }

    static auto FillCanvas( Canvas &canvas ) -> void {
        canvas.SetOverlay( true );

        const CanvasRectTransform everywhere{
            .mAnchorMin = { 0.0f, 0.0f },
            .mAnchorMax = { 1.0f, 1.0f },
            .mLayoutMode = CanvasLayoutMode::eStretched,
        };
        const CanvasRectTransform middle{
            .mAnchorMin = { 0.5f, 0.5f },
            .mAnchorMax = { 0.5f, 0.5f },
            .mSizeDelta = kPanelSize,
            .mLayoutMode = CanvasLayoutMode::eAnchored,
        };

        ( void )AddBox( canvas, "Shade", {}, everywhere, kShadeColor, 0.0f );
        const auto panel{ AddBox( canvas, "Panel", {}, middle, kPanelColor, kPanelRounding ) };
        const auto width{ kPanelSize.x - kMargin * 2.0f };
        const auto firstKey{ kPanelSize.x - kMargin - kKeySize.x * kKeysPerRow - kKeyGap * ( kKeysPerRow - 1 ) };
        AddText( canvas, "Title", panel, MakePlace( float2{ kMargin }, { width, kTitleSize } ), "Controls", kTextColor, kTitleSize );

        for ( i32 row{}; row < kRows; ++row ) {
            const auto top{ kFirstRow + kRowStep * static_cast<f32>( row ) };
            AddText( canvas, string::Format( "Action {}", row + 1 ), panel, MakePlace( { kMargin, top + kTextDrop }, { firstKey - kMargin, kTextSize } ), "Action", kTextColor, kTextSize );

            for ( i32 key{}; key < kKeysPerRow; ++key ) {
                const auto left{ firstKey + ( kKeySize.x + kKeyGap ) * static_cast<f32>( key ) };
                AddButton( canvas, string::Format( "Key {}.{}", row + 1, key + 1 ), panel, MakePlace( { left, top }, kKeySize ), "Key", kKeyColor );
            }
        }

        const auto hintTop{ kFirstRow + kRowStep * kRows + kTextDrop };
        const auto bottom{ kPanelSize.y - kMargin - kButtonSize.y };
        AddText( canvas, "Hint", panel, MakePlace( { kMargin, hintTop }, { width, kHintSize } ), "Choose a key to change it.", kHintColor, kHintSize );

        AddButton( canvas, "Back", panel, MakePlace( { kMargin, bottom }, kButtonSize ), "Back", kButtonColor );
        AddButton( canvas, "Reset all", panel, MakePlace( { kMargin + kButtonSize.x + kKeyGap, bottom }, kButtonSize ), "Reset all", kButtonColor );
        AddButton( canvas, "Previous", panel, MakePlace( { kPanelSize.x - kMargin - kButtonSize.x * 2.0f - kKeyGap, bottom }, kButtonSize ), "Previous", kButtonColor );
        AddButton( canvas, "Next", panel, MakePlace( { kPanelSize.x - kMargin - kButtonSize.x, bottom }, kButtonSize ), "Next", kButtonColor );
    }

    // The project's own copy, to change as the game needs it.
    static auto InstallScript( const cstr name ) -> filesystem::Path {
        const auto folder{ scripting::ScriptingService::Get()->GetScriptDirectory( scripting::ScriptLanguage::eLua ).GetPathTyped<std::filesystem::path>() };
        const auto path{ folder / name };
        std::error_code error{};

        if ( !folder.empty() && !std::filesystem::exists( path, error ) ) {
            std::filesystem::create_directories( folder, error );
            std::filesystem::copy_file( GetEditorPaths().mTemplates / "Ui" / name, path, error );
        }

        if ( folder.empty() || error ) {
            MKT_THROW_RUNTIME_ERROR( MKT_LOC( "interface_script_failed" ).c_str() );
        }

        return filesystem::Path{ path };
    }

    auto CreateControlsMenu( EditorState &state, scene::Actor *parent ) -> scene::Actor * {
        const auto script{ InstallScript( kMenuScript ) };
        auto *actor{ state.mActiveScene ? state.mActiveScene->CreateActor( scene::ActorCreateInfo{ .mRoot = parent, .mName = kMenuName } ) : nullptr };

        if ( !actor ) {
            return nullptr;
        }

        FillCanvas( actor->AddComponent<scene::CanvasComponent>().GetCanvas() );
        ( void )BehaviourInspector::AddScript( *actor, script );
        RecordCreatedActor( state, *actor );
        state.SelectEntity( actor );
        return actor;
    }

    // A camera that looks down and draws for a screen instead of the game.
    static auto AddMapCamera( scene::Actor &actor, const filesystem::Path &script ) -> void {
        auto &component{ actor.AddComponent<scene::CameraComponent>() };
        component.SetMainCamera( false );
        auto &camera{ component.GetCamera() };
        camera.SetProjectionType( scene::ProjectionType::eOrthographic );
        camera.SetOrthographicHeight( kMapMeters );
        actor.GetComponent<scene::TransformComponent>().SetTranslation( { 0.0, kMapCameraHeight, 0.0 } );
        actor.GetComponent<scene::TransformComponent>().SetRotation( glm::angleAxis( -glm::half_pi<f32>(), float3{ 1.0f, 0.0f, 0.0f } ) );

        auto &capture{ actor.AddComponent<scene::TextureRenderComponent>() };
        capture.SetCameraEntityID( actor.GetComponent<scene::TagComponent>().GetGuid() );
        capture.SetResolution( renderer::rhi::RenderResolution::eSquare512 );
        capture.SetFrameRate( kMapFrameRate );
        ( void )BehaviourInspector::AddScript( actor, script );
    }

    static auto FillMap( Canvas &canvas, const u64 camera ) -> void {
        canvas.SetOverlay( true );

        const auto makeMiddle{ []( const f32 size ) {
            return CanvasRectTransform{
                .mAnchorMin = { 0.5f, 0.5f },
                .mAnchorMax = { 0.5f, 0.5f },
                .mSizeDelta = float2{ size },
                .mLayoutMode = CanvasLayoutMode::eAnchored,
            };
        } };

        const auto frameSize{ kMapSize + kMapFrame * 2.0f };
        const CanvasRectTransform corner{
            .mAnchorMin = { 1.0f, 0.0f },
            .mAnchorMax = { 1.0f, 0.0f },
            .mPivot = { 1.0f, 0.0f },
            .mAnchoredPosition = { -kMapInset, kMapInset },
            .mSizeDelta = float2{ frameSize },
            .mLayoutMode = CanvasLayoutMode::eAnchored,
        };

        // A rounding of half its size makes a circle. Without one it is a square.
        const auto frame{ AddBox( canvas, "Frame", {}, corner, kPanelColor, frameSize * 0.5f ) };

        CanvasCommand picture{};
        picture.mType = CanvasCommandType::eSprite;
        picture.mName = "Map";
        picture.mTransform = makeMiddle( kMapSize );
        picture.mColor = Color{ 1.0f, 1.0f, 1.0f, 1.0f };
        picture.mRounding = kMapSize * 0.5f;
        picture.mPictureActor = camera;
        ( void )canvas.AddElement( eastl::move( picture ), frame );

        ( void )AddBox( canvas, "Marker", frame, makeMiddle( kMarkerSize ), kMarkerColor, kMarkerSize * 0.5f );
    }

    auto CreateCornerMap( EditorState &state, scene::Actor *parent ) -> scene::Actor * {
        const auto script{ InstallScript( kMapScript ) };
        auto *world{ state.mActiveScene };
        auto *actor{ world ? world->CreateActor( scene::ActorCreateInfo{ .mRoot = parent, .mName = MKT_LOC( "hierarchy_corner_map" ).c_str() } ) : nullptr };
        auto *camera{ actor ? world->CreateActor( scene::ActorCreateInfo{ .mRoot = actor, .mName = MKT_LOC( "hierarchy_map_camera" ).c_str() } ) : nullptr };

        if ( !camera ) {
            return actor;
        }

        AddMapCamera( *camera, script );
        FillMap( actor->AddComponent<scene::CanvasComponent>().GetCanvas(), camera->GetComponent<scene::TagComponent>().GetGuid() );

        const u64 created[]{ actor->GetComponent<scene::TagComponent>().GetGuid(), camera->GetComponent<scene::TagComponent>().GetGuid() };
        RecordCreatedActors( state, MKT_LOC( "hierarchy_corner_map" ), created );
        state.SelectEntity( actor );
        return actor;
    }
}// namespace mikoto::editor
