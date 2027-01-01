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

#include <cfloat>
#include <string>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Material/TextMaterial.hh>

#include <Renderer/Gui/Canvas.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

#include <Text/Utility.hh>

namespace mikoto::scene {

    static auto CanvasVector( core::float2 value ) -> yaml::Node {
        yaml::Node n;
        n.push_back( value.x );
        n.push_back( value.y );
        return n;
    }

    static auto CanvasScalar( const yaml::Node &n, float fallback = 0 ) -> float {
        float value = n ? n.as<float>() : fallback;
        return value;
    }

    static auto CanvasVector( const yaml::Node &n, core::float2 fallback = {} ) -> core::float2 {
        if ( !n ) {
            return fallback;
        }

        if ( !n.IsSequence() || n.size() != 2 ) {
            MKT_THROW_RUNTIME_ERROR( "Canvas vector must contain two numbers." );
        }

        return { CanvasScalar( n[0] ), CanvasScalar( n[1] ) };
    }

    static auto SerializeCanvas( const renderer::Canvas &canvas ) -> yaml::Node {
        yaml::Node n;
        n["Version"] = 2;
        n["Overlay"] = canvas.IsOverlay();
        n["ReferenceSize"] = CanvasVector( canvas.GetReferenceSize() );
        n["WorldScale"] = canvas.GetWorldScale();
        n["SortOrder"] = canvas.GetSortOrder();
        n["Elements"] = yaml::Node( yaml::NodeType::eSequence );

        for ( const auto &command: canvas.GetCommands() ) {
            yaml::Node c;
            c["Id"] = command.mId;
            c["Parent"] = command.mParentId;
            c["Name"] = command.mName.c_str();
            c["Interactable"] = command.mInteractable;
            c["Type"] = static_cast<int>( command.mType );
            c["Visible"] = command.mVisible;
            c["Enabled"] = command.mEnabled;
            const auto &t = command.mTransform;
            c["Layout"] = static_cast<int>( t.mLayoutMode );
            c["UniformResize"] = t.mUniformResize;
            c["AnchorMin"] = CanvasVector( t.mAnchorMin );
            c["AnchorMax"] = CanvasVector( t.mAnchorMax );
            c["Pivot"] = CanvasVector( t.mPivot );
            c["Position"] = CanvasVector( t.mAnchoredPosition );
            c["Size"] = CanvasVector( t.mSizeDelta );
            c["Scale"] = CanvasVector( t.mScale );
            c["Rotation"] = t.mRotation;
            c["Edges"].push_back( t.mEdges.mLeft );
            c["Edges"].push_back( t.mEdges.mTop );
            c["Edges"].push_back( t.mEdges.mRight );
            c["Edges"].push_back( t.mEdges.mBottom );
            c["Color"].push_back( command.mColor.mR );
            c["Color"].push_back( command.mColor.mG );
            c["Color"].push_back( command.mColor.mB );
            c["Color"].push_back( command.mColor.mA );
            c["Start"] = CanvasVector( command.mStart );
            c["End"] = CanvasVector( command.mEnd );
            c["Text"] = command.mText.c_str();
            c["FontSize"] = command.mFontSize;
            c["OutlineWidth"] = command.mOutlineWidth;

            for ( core::u32 channel{}; channel < 4; ++channel ) {
                c["OutlineColor"].push_back( command.mOutlineColor[channel] );
            }

            c["Thickness"] = command.mThickness;
            c["Rounding"] = command.mRounding;
            c["Value"] = command.mValue;

            if ( command.mIsPixelArt ) {
                c["PixelArt"] = true;
            }

            if ( command.mPictureActor != 0 ) {
                c["PictureActor"] = command.mPictureActor;
            }

            if ( command.mGamepadControl != renderer::kNoGamepadControl ) {
                c["GamepadControl"] = command.mGamepadControl;
            }

            if ( command.mIsForTouch ) {
                c["ForTouch"] = true;
            }

            if ( command.mType == renderer::CanvasCommandType::eDropdown || command.mType == renderer::CanvasCommandType::eList ) {
                c["Selected"] = command.mSelected;
            }

            if ( !command.GetTextureAsset().GetRef().GetPath().IsEmpty() ) {
                c["TexturePath"] = command.GetTextureAsset().GetRef().GetPath().GetC_Str();
            }

            if ( !command.mFont.IsEmpty() ) {
                c["FontPath"] = command.mFont->GetPath().GetC_Str();
            }

            n["Elements"].push_back( c );
        }

        return n;
    }

    static auto DeserializeCanvas( const yaml::Node &n ) -> renderer::Canvas {
        renderer::Canvas result;
        const auto version{ n["Version"].as<core::u32>( 1 ) };

        if ( version < 1 || version > 2 ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported Canvas version." );
        }

        result.SetOverlay( n["Overlay"].as<bool>( true ) );
        result.SetReferenceSize( CanvasVector( n["ReferenceSize"], { 1920, 1080 } ) );
        result.SetWorldScale( CanvasScalar( n["WorldScale"], 0.001f ) );
        result.SetSortOrder( n["SortOrder"].as<int>( 0 ) );
        const auto elements = n["Elements"];

        if ( !elements ) {
            return result;
        }

        if ( !elements.IsSequence() || elements.size() > 65536 ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid Canvas element list." );
        }

        for ( const auto &c: elements ) {
            renderer::CanvasCommand command;

            if ( version >= 2 ) {
                command.mId = c["Id"].as<renderer::CanvasElementId>();
                command.mParentId = c["Parent"].as<renderer::CanvasElementId>( 0 );

                if ( !command.mId ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas widget requires a nonzero ID." );
                }
            }

            command.mName = c["Name"].as<std::string>( "" ).c_str();
            const int type = c["Type"].as<int>();
            const int layout = c["Layout"].as<int>( 0 );

            if ( type < 0 || type > static_cast<int>( renderer::CanvasCommandType::eStick ) || layout < 0 || layout > 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid Canvas element type or layout." );
            }

            command.mType = static_cast<renderer::CanvasCommandType>( type );
            command.mInteractable = c["Interactable"].as<bool>( version >= 2 || command.mType >= renderer::CanvasCommandType::eButton );
            command.mVisible = c["Visible"].as<bool>( true );
            command.mEnabled = c["Enabled"].as<bool>( true );
            auto &t = command.mTransform;
            t.mLayoutMode = static_cast<renderer::CanvasLayoutMode>( layout );
            t.mUniformResize = c["UniformResize"].as<bool>( false );
            t.mAnchorMin = CanvasVector( c["AnchorMin"] );
            t.mAnchorMax = CanvasVector( c["AnchorMax"] );
            t.mPivot = CanvasVector( c["Pivot"], { 0.5f, 0.5f } );
            t.mAnchoredPosition = CanvasVector( c["Position"] );
            t.mSizeDelta = CanvasVector( c["Size"] );
            t.mScale = CanvasVector( c["Scale"], { 1, 1 } );
            t.mRotation = CanvasScalar( c["Rotation"] );

            if ( const auto edges = c["Edges"] ) {
                if ( !edges.IsSequence() || edges.size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas edges require four numbers." );
                }

                t.mEdges = { CanvasScalar( edges[0] ), CanvasScalar( edges[1] ), CanvasScalar( edges[2] ), CanvasScalar( edges[3] ) };
            }

            if ( const auto color = c["Color"] ) {
                if ( !color.IsSequence() || color.size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas color requires four numbers." );
                }

                command.mColor = { CanvasScalar( color[0] ), CanvasScalar( color[1] ), CanvasScalar( color[2] ), CanvasScalar( color[3] ) };
            }

            command.mStart = CanvasVector( c["Start"] );
            command.mEnd = CanvasVector( c["End"] );
            // Legacy lines stored endpoints in canvas coordinates. New widgets
            // store them locally so parenting does not apply translation twice.
            if ( version == 1 && command.mType == renderer::CanvasCommandType::eLine ) {
                const auto origin{ t.Resolve( result.GetReferenceSize() ).mPosition };
                command.mStart -= origin;
                command.mEnd -= origin;
            }

            command.mText = c["Text"].as<std::string>( "" ).c_str();
            command.mFontSize = glm::clamp( CanvasScalar( c["FontSize"], 24 ), 1.0f, 2048.0f );

            // Older canvases retain a disabled outline; width is in target pixels.
            command.mOutlineWidth = glm::clamp( CanvasScalar( c["OutlineWidth"] ), 0.0f, 8.0f );

            if ( const auto outline = c["OutlineColor"] ) {
                if ( !outline.IsSequence() || outline.size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas outline color requires four numbers." );
                }

                for ( core::u32 channel{}; channel < 4; ++channel ) {
                    command.mOutlineColor[channel] = glm::clamp( CanvasScalar( outline[channel] ), 0.0f, 1.0f );
                }
            }

            command.mThickness = glm::max( 0.0f, CanvasScalar( c["Thickness"] ) );
            command.mRounding = glm::max( 0.0f, CanvasScalar( c["Rounding"] ) );
            command.mValue = glm::clamp( CanvasScalar( c["Value"] ), 0.0f, 1.0f );
            command.mIsPixelArt = c["PixelArt"].as<bool>( false );
            command.mPictureActor = c["PictureActor"].as<core::u64>( 0 );
            command.mIsForTouch = c["ForTouch"].as<bool>( false );
            command.mGamepadControl = glm::clamp( c["GamepadControl"].as<int>( renderer::kNoGamepadControl ), renderer::kNoGamepadControl,
                static_cast<int>( platform::GamepadButton::eCount ) - 1 );
            command.mSelected = glm::max( 0, c["Selected"].as<int>( 0 ) );
            const auto texture = c["TexturePath"].as<std::string>( "" );
            const auto font = c["FontPath"].as<std::string>( "" );

            if ( !texture.empty() ) {
                command.SetTexture( asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( filesystem::Path{ texture.c_str() }, renderer::rhi::TextureDimension::eTexture2D ) );
            }

            if ( !font.empty() ) {
                command.mFont = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ font.c_str() } ).GetResource();
            }

            result.GetEditableCommands().push_back( command );
        }
        // Reject ambiguous IDs, missing parents and cycles at the load boundary.
        // Transient hover/focus/capture state deliberately never enters YAML.
        if ( !result.IsHierarchyValid() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid Canvas widget hierarchy." );
        }

        return result;
    }

    static auto SerializeComponent( const CanvasComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << SerializeCanvas( component.GetCanvas() );
    }

    static auto SerializeComponent( const TextComponent &textComponent, yaml::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << yaml::kBeginMap;

        emitter << yaml::kKey << "Contents" << yaml::kValue << textComponent.GetContents().c_str();

        const auto &style{ textComponent.GetStyle() };
        emitter << yaml::kKey << "Color" << yaml::kValue << style.mColor;
        emitter << yaml::kKey << "OutlineWidth" << yaml::kValue << style.mOutlineWidth;
        emitter << yaml::kKey << "OutlineColor" << yaml::kValue << style.mOutlineColor;
        emitter << yaml::kKey << "ShadowColor" << yaml::kValue << style.mShadowColor;
        emitter << yaml::kKey << "ShadowOffset" << yaml::kValue;
        EmitFloats( emitter, { style.mShadowOffset.x, style.mShadowOffset.y } );
        emitter << yaml::kKey << "ShadowBlur" << yaml::kValue << style.mShadowBlur;
        emitter << yaml::kKey << "GlowColor" << yaml::kValue << style.mGlowColor;
        emitter << yaml::kKey << "GlowRadius" << yaml::kValue << style.mGlowRadius;

        emitter << yaml::kKey << "CastShadows" << yaml::kValue << textComponent.IsCastingShadows();
        emitter << yaml::kKey << "Depth" << yaml::kValue << textComponent.GetDepth();
        emitter << yaml::kKey << "Bevel" << yaml::kValue << textComponent.GetBevel();

        const auto emitSurface{ [&]( const char *key, const material::MaterialHandle &material ) {
            if ( material ) {
                emitter << yaml::kKey << key << yaml::kValue << yaml::kBeginMap;
                emitter << yaml::kKey << "MaterialPath" << yaml::kValue << materialFiles.Save( material ).GetC_Str();
                emitter << yaml::kEndMap;
            }
        } };

        emitSurface( "FrontMaterial", textComponent.GetFrontMaterial() );
        emitSurface( "SideMaterial", textComponent.GetSideMaterial() );

        emitter << yaml::kKey << "BackgroundColor" << yaml::kValue << textComponent.GetBackground();
        emitter << yaml::kKey << "BackgroundPadding" << yaml::kValue << textComponent.GetBackgroundPadding();

        if ( const auto material{ textComponent.GetMaterial() } ) {
            emitter << yaml::kKey << "MaterialPath" << yaml::kValue << materialFiles.Save( material ).GetC_Str();
        }

        emitter << yaml::kKey << "IsWorldText" << yaml::kValue << textComponent.IsWorldText();
        emitter << yaml::kKey << "Size" << yaml::kValue << textComponent.GetSize();
        emitter << yaml::kKey << "Spacing" << yaml::kValue << textComponent.GetSpacing();
        emitter << yaml::kKey << "WorldSize" << yaml::kValue << textComponent.GetSize( true );
        emitter << yaml::kKey << "ScreenSize" << yaml::kValue << textComponent.GetSize( false );
        emitter << yaml::kKey << "WorldSpacing" << yaml::kValue << textComponent.GetSpacing( true );
        emitter << yaml::kKey << "ScreenSpacing" << yaml::kValue << textComponent.GetSpacing( false );

        const auto &screen = textComponent.GetScreenPlacement();
        emitter << yaml::kKey << "ScreenPosition" << yaml::kValue << mikoto::core::float3{ screen.mPosition, 0 };
        emitter << yaml::kKey << "ScreenScale" << yaml::kValue << mikoto::core::float3{ screen.mScale, 1 };
        emitter << yaml::kKey << "ScreenRotation" << yaml::kValue << screen.mRotation;
        emitter << yaml::kKey << "LineSpacing" << yaml::kValue << textComponent.GetLineSpacing();
        emitter << yaml::kKey << "Alignment" << yaml::kValue << static_cast<int>( textComponent.GetAlignment() );

        if ( textComponent.HasFont() ) {
            emitter << yaml::kKey << "FontPath" << yaml::kValue << textComponent.GetFont()->GetPath().GetC_Str();
        }

        emitter << yaml::kEndMap;
    }

    // Written only where it isn't left to the sheet, so older scenes stay as they are.
    static constexpr core::cstr kLookKey{ "Look" };
    static constexpr core::cstr kPixelLook{ "Pixels" };
    static constexpr core::cstr kSmoothLook{ "Smooth" };

    static auto WriteLook( const eastl::optional<SpriteLook> &look, yaml::Emitter &emitter ) -> void {
        if ( look ) {
            emitter << yaml::kKey << kLookKey << yaml::kValue << ( *look == SpriteLook::ePixels ? kPixelLook : kSmoothLook );
        }
    }

    static constexpr core::cstr kLitKey{ "Lit" };

    static auto WriteLit( const bool isLit, yaml::Emitter &emitter ) -> void {
        if ( isLit ) {
            emitter << yaml::kKey << kLitKey << yaml::kValue << true;
        }
    }

    static auto ReadLook( const yaml::Node &node ) -> eastl::optional<SpriteLook> {
        const auto text{ node[kLookKey].as<std::string>( "" ) };
        return text == kPixelLook ? eastl::make_optional( SpriteLook::ePixels ) : text == kSmoothLook ? eastl::make_optional( SpriteLook::eSmooth ) : eastl::nullopt;
    }

    // Sources use the TexturePath key, which ConvertSceneAssetPaths keeps relative to the scene.
    static auto SerializeComponent( const SpriteRendererComponent &sprite, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "TexturePath" << yaml::kValue << sprite.mSource.GetC_Str();
        emitter << yaml::kKey << "Frame" << yaml::kValue << sprite.mFrame.c_str();
        emitter << yaml::kKey << "Color" << yaml::kValue;
        EmitFloats( emitter, { sprite.mColor.r, sprite.mColor.g, sprite.mColor.b, sprite.mColor.a } );
        emitter << yaml::kKey << "PixelsPerUnit" << yaml::kValue << sprite.mPixelsPerUnit;
        emitter << yaml::kKey << "Pivot" << yaml::kValue;
        EmitFloats( emitter, { sprite.mPivot.x, sprite.mPivot.y } );
        emitter << yaml::kKey << "SortingOrder" << yaml::kValue << sprite.mSortingOrder;
        emitter << yaml::kKey << "FlipX" << yaml::kValue << sprite.mFlipX;
        emitter << yaml::kKey << "FlipY" << yaml::kValue << sprite.mFlipY;
        WriteLook( sprite.mLook, emitter );
        WriteLit( sprite.mIsLit, emitter );

        if ( sprite.mFlash != core::float4{} ) {
            emitter << yaml::kKey << "Flash" << yaml::kValue;
            EmitFloats( emitter, { sprite.mFlash.r, sprite.mFlash.g, sprite.mFlash.b, sprite.mFlash.a } );
        }

        emitter << yaml::kKey << "DefaultAnimation" << yaml::kValue << sprite.mDefaultAnimation.c_str();
        emitter << yaml::kKey << "Animations" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &animation: sprite.mAnimations ) {
            WriteSpriteAnimation( emitter, animation );
        }

        emitter << yaml::kEndSequence << yaml::kEndMap;
    }

    static auto DeserializeSprite( const yaml::Node &node ) -> SpriteRendererComponent {
        SpriteRendererComponent sprite{};
        sprite.mSource = filesystem::Path{ node["TexturePath"].as<std::string>( "" ).c_str() };
        sprite.mFrame = node["Frame"].as<std::string>( "" ).c_str();
        sprite.mColor = ReadFloat4( node["Color"], core::float4{ 1.0f } );
        sprite.mPixelsPerUnit = std::max( node["PixelsPerUnit"].as<core::f32>( sprite.mPixelsPerUnit ), 0.001f );

        if ( const auto pivot{ node["Pivot"] }; pivot && pivot.IsSequence() && pivot.size() == 2 ) {
            sprite.mPivot = { pivot[0].as<core::f32>(), pivot[1].as<core::f32>() };
        }

        sprite.mSortingOrder = node["SortingOrder"].as<core::i32>( 0 );
        sprite.mFlipX = node["FlipX"].as<bool>( false );
        sprite.mFlipY = node["FlipY"].as<bool>( false );
        sprite.mLook = ReadLook( node );
        sprite.mIsLit = node[kLitKey].as<bool>( false );
        sprite.mFlash = ReadFloat4( node["Flash"], core::float4{} );
        sprite.mDefaultAnimation = node["DefaultAnimation"].as<std::string>( "" ).c_str();

        if ( const auto animations{ node["Animations"] }; animations && animations.IsSequence() ) {
            for ( const auto &entry: animations ) {
                sprite.mAnimations.push_back( ReadSpriteAnimation( entry ) );
            }
        }

        return sprite;
    }

    static constexpr eastl::array<core::cstr, static_cast<core::usize>( TileKind::eCount )> kTileKinds{ "Single", "Edges", "Mix" };

    // Only what a plain tile doesn't have.
    static auto WriteTileKind( const TileLegendEntry &tile, yaml::Emitter &emitter ) -> void {
        if ( tile.mKind != TileKind::eSingle ) {
            emitter << yaml::kKey << "Kind" << yaml::kValue << kTileKinds[static_cast<core::usize>( tile.mKind )];
            emitter << yaml::kKey << "Frames" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence;

            for ( const auto &frame: tile.mFrames ) {
                emitter << frame.c_str();
            }

            emitter << yaml::kEndSequence;
        }

        if ( const auto &motion{ tile.mMotion }; motion.mPictures > 1 ) {
            emitter << yaml::kKey << "Pictures" << yaml::kValue << motion.mPictures;
            emitter << yaml::kKey << "PicturesPerSecond" << yaml::kValue << motion.mPicturesPerSecond;
            emitter << yaml::kKey << "PictureStepX" << yaml::kValue << motion.mStep.x;
            emitter << yaml::kKey << "PictureStepY" << yaml::kValue << motion.mStep.y;
        }
    }

    static auto ReadTileKind( const yaml::Node &node, TileLegendEntry &tile ) -> void {
        const auto kind{ node["Kind"].as<std::string>( "" ) };
        const auto found{ eastl::find_if( kTileKinds.begin(), kTileKinds.end(), [&kind]( const core::cstr name ) { return kind == name; } ) };
        tile.mKind = found != kTileKinds.end() ? static_cast<TileKind>( found - kTileKinds.begin() ) : TileKind::eSingle;

        if ( const auto frames{ node["Frames"] }; frames && frames.IsSequence() ) {
            for ( const auto &frame: frames ) {
                tile.mFrames.push_back( frame.as<std::string>( "" ).c_str() );
            }
        }

        tile.mMotion = {
            .mPictures = std::max( node["Pictures"].as<core::u32>( 1u ), 1u ),
            .mPicturesPerSecond = node["PicturesPerSecond"].as<core::f32>( tile.mMotion.mPicturesPerSecond ),
            .mStep = { node["PictureStepX"].as<core::i32>( 0 ), node["PictureStepY"].as<core::i32>( 0 ) },
        };
    }

    static auto SerializeComponent( const TilemapComponent &tilemap, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "TexturePath" << yaml::kValue << tilemap.mSource.GetC_Str();
        emitter << yaml::kKey << "CellSize" << yaml::kValue << tilemap.mCellSize;
        emitter << yaml::kKey << "Color" << yaml::kValue;
        EmitFloats( emitter, { tilemap.mColor.r, tilemap.mColor.g, tilemap.mColor.b, tilemap.mColor.a } );
        emitter << yaml::kKey << "SortingOrder" << yaml::kValue << tilemap.mSortingOrder;
        WriteLook( tilemap.mLook, emitter );
        WriteLit( tilemap.mIsLit, emitter );

        if ( tilemap.mFirstCell != core::int2{} ) {
            emitter << yaml::kKey << "FirstCellX" << yaml::kValue << tilemap.mFirstCell.x;
            emitter << yaml::kKey << "FirstCellY" << yaml::kValue << tilemap.mFirstCell.y;
        }

        emitter << yaml::kKey << "Legend" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &entry: tilemap.mLegend ) {
            emitter << yaml::kFlow << yaml::kBeginMap;
            emitter << yaml::kKey << "Symbol" << yaml::kValue << WriteTileSymbols( { &entry.mSymbol, 1 } ).c_str();
            emitter << yaml::kKey << "Frame" << yaml::kValue << entry.mFrame.c_str();
            emitter << yaml::kKey << "Solid" << yaml::kValue << entry.mSolid;
            WriteTileKind( entry, emitter );
            emitter << yaml::kEndMap;
        }

        emitter << yaml::kEndSequence;
        emitter << yaml::kKey << "Rows" << yaml::kValue << yaml::kBeginSequence;

        // Quoted, so leading spaces survive.
        for ( const auto &row: tilemap.mRows ) {
            emitter << yaml::kDoubleQuoted << WriteTileSymbols( row ).c_str();
        }

        emitter << yaml::kEndSequence;

        if ( eastl::any_of( tilemap.mTurns.begin(), tilemap.mTurns.end(), []( const eastl::string &row ) { return row.find_first_not_of( '0' ) != eastl::string::npos; } ) ) {
            emitter << yaml::kKey << "Turns" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &row: tilemap.mTurns ) {
                emitter << yaml::kDoubleQuoted << row.c_str();
            }

            emitter << yaml::kEndSequence;
        }

        emitter << yaml::kEndMap;
    }

    static auto DeserializeTilemap( const yaml::Node &node ) -> TilemapComponent {
        TilemapComponent tilemap{};
        tilemap.mSource = filesystem::Path{ node["TexturePath"].as<std::string>( "" ).c_str() };
        tilemap.mCellSize = std::max( node["CellSize"].as<core::f32>( 1.0f ), 0.001f );
        tilemap.mColor = ReadFloat4( node["Color"], core::float4{ 1.0f } );
        tilemap.mSortingOrder = node["SortingOrder"].as<core::i32>( 0 );
        tilemap.mLook = ReadLook( node );
        tilemap.mIsLit = node[kLitKey].as<bool>( false );
        tilemap.mFirstCell = { node["FirstCellX"].as<core::i32>( 0 ), node["FirstCellY"].as<core::i32>( 0 ) };

        if ( const auto legend{ node["Legend"] }; legend && legend.IsSequence() ) {
            for ( const auto &entry: legend ) {
                const auto symbol{ ReadTileSymbols( entry["Symbol"].as<std::string>( "" ).c_str() ) };

                if ( !symbol.empty() ) {
                    auto &tile{ tilemap.mLegend.push_back() };
                    tile.mSymbol = symbol.front();
                    tile.mFrame = entry["Frame"].as<std::string>( "" ).c_str();
                    tile.mSolid = entry["Solid"].as<bool>( true );
                    ReadTileKind( entry, tile );
                }
            }
        }

        if ( const auto rows{ node["Rows"] }; rows && rows.IsSequence() ) {
            for ( const auto &row: rows ) {
                tilemap.mRows.push_back( ReadTileSymbols( row.as<std::string>( "" ).c_str() ) );
            }
        }

        if ( const auto turns{ node["Turns"] }; turns && turns.IsSequence() ) {
            for ( const auto &row: turns ) {
                tilemap.mTurns.push_back( row.as<std::string>( "" ).c_str() );
            }
        }

        return tilemap;
    }

    static auto SerializeComponent( const UiDocumentComponent &document, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Path" << yaml::kValue << document.mPath.c_str();
        emitter << yaml::kKey << "Order" << yaml::kValue << document.mOrder;
        emitter << yaml::kKey << "Visible" << yaml::kValue << document.mVisible;
        emitter << yaml::kKey << "Space" << yaml::kValue << static_cast<core::u32>( document.mSpace );
        emitter << yaml::kKey << "WorldWidth" << yaml::kValue << document.mWorldSize.x;
        emitter << yaml::kKey << "WorldHeight" << yaml::kValue << document.mWorldSize.y;
        emitter << yaml::kKey << "ResolutionX" << yaml::kValue << document.mResolution.x;
        emitter << yaml::kKey << "ResolutionY" << yaml::kValue << document.mResolution.y;
        emitter << yaml::kKey << "Interactive" << yaml::kValue << document.mInteractive;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeUiDocument( const yaml::Node &node ) -> UiDocumentComponent {
        UiDocumentComponent document{};
        document.mPath = node["Path"].as<std::string>( "" ).c_str();
        document.mOrder = node["Order"].as<core::i32>( 0 );
        document.mVisible = node["Visible"].as<bool>( true );
        document.mSpace = node["Space"].as<core::u32>( 0 ) == static_cast<core::u32>( UiDocumentSpace::eWorld ) ? UiDocumentSpace::eWorld : UiDocumentSpace::eScreen;
        document.mWorldSize.x = node["WorldWidth"].as<core::f32>( kUiPanelDefaultSize.x );
        document.mWorldSize.y = node["WorldHeight"].as<core::f32>( kUiPanelDefaultSize.y );
        document.mResolution.x = eastl::clamp( node["ResolutionX"].as<core::u32>( kUiPanelDefaultResolution.x ), 1u, kUiPanelMaxResolution );
        document.mResolution.y = eastl::clamp( node["ResolutionY"].as<core::u32>( kUiPanelDefaultResolution.y ), 1u, kUiPanelMaxResolution );
        document.mInteractive = node["Interactive"].as<bool>( true );
        return document;
    }

    static auto ReadText( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &text{ reader.mNode };
        auto &materialFiles{ reader.mMaterialFiles };
        TextComponent component{ text["Contents"].as<std::string>().c_str(), text["Size"].as<float>(),
            text["Spacing"].as<float>(), text["IsWorldText"].as<bool>() };

        if ( text["WorldSize"] ) {
            component.SetSize( text["WorldSize"].as<float>(), true );
        }

        if ( text["ScreenSize"] ) {
            component.SetSize( text["ScreenSize"].as<float>(), false );
        }

        if ( text["WorldSpacing"] ) {
            component.SetSpacing( text["WorldSpacing"].as<float>(), true );
        }

        if ( text["ScreenSpacing"] ) {
            component.SetSpacing( text["ScreenSpacing"].as<float>(), false );
        }

        auto &screenPlacement = component.GetScreenPlacement();

        if ( text["ScreenPosition"] ) {
            screenPlacement.mPosition = mikoto::core::float2{ ReadVector( text["ScreenPosition"] ) };

            if ( text["ScreenScale"] ) {
                screenPlacement.mScale = mikoto::core::float2{ ReadVector( text["ScreenScale"] ) };
            }

            if ( text["ScreenRotation"] ) {
                screenPlacement.mRotation = ReadScalar( text["ScreenRotation"], -FLT_MAX, FLT_MAX );
            }
        }

        // Older screen text used the actor's accumulated transform: its 2D placement is made from it
        // once, when its actor stands in the hierarchy. World Z no longer clips it.
        const bool placeFromTransform{ !text["ScreenPosition"] && !component.IsWorldText() };

        // Effects a scene doesn't have stay as a new text's.
        auto style{ component.GetStyle() };
        style.mColor = text["Color"].as<core::float4>( style.mColor );
        style.mOutlineWidth = text["OutlineWidth"].as<core::f32>( style.mOutlineWidth );
        style.mOutlineColor = text["OutlineColor"].as<core::float4>( style.mOutlineColor );
        style.mShadowColor = text["ShadowColor"].as<core::float4>( style.mShadowColor );
        style.mShadowBlur = text["ShadowBlur"].as<core::f32>( style.mShadowBlur );
        style.mGlowColor = text["GlowColor"].as<core::float4>( style.mGlowColor );
        style.mGlowRadius = text["GlowRadius"].as<core::f32>( style.mGlowRadius );

        if ( const auto offset = text["ShadowOffset"]; offset && offset.IsSequence() && offset.size() == 2 ) {
            style.mShadowOffset = { offset[0].as<core::f32>(), offset[1].as<core::f32>() };
        }

        component.SetStyle( style );
        component.SetCastShadows( text["CastShadows"].as<bool>( false ) );
        component.SetDepth( text["Depth"].as<core::f32>( 0.0f ) );
        component.SetBevel( text["Bevel"].as<core::f32>( 0.0f ) );

        if ( const auto front = text["FrontMaterial"] ) {
            component.SetFrontMaterial( materialFiles.Load( front ) );
        }

        if ( const auto side = text["SideMaterial"] ) {
            component.SetSideMaterial( materialFiles.Load( side ) );
        }

        if ( text["MaterialPath"] || text["Material"] ) {
            auto loaded{ text["MaterialPath"] ? materialFiles.Load( text ) : materialFiles.ImportLegacy( text["Material"], "TextMaterial" ) };

            if ( !dynamic_cast<material::TextMaterial *>( loaded.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Text component requires a text material." );
            }

            component.SetMaterial( loaded.As<material::TextMaterial>() );
        }

        if ( text["BackgroundColor"] ) {
            component.SetBackground( text["BackgroundColor"].as<mikoto::core::float4>() );
        }

        if ( text["BackgroundPadding"] ) {
            component.SetBackgroundPadding( text["BackgroundPadding"].as<float>() );
        }

        if ( text["LineSpacing"] ) {
            component.SetLineSpacing( text["LineSpacing"].as<float>() );
        }

        if ( text["Alignment"] ) {
            const int alignment = text["Alignment"].as<int>();

            if ( alignment < 0 || alignment > 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid text alignment." );
            }

            component.SetAlignment( static_cast<TextAlignment>( alignment ) );
        }

        if ( text["FontPath"] ) {
            const auto path = text["FontPath"].as<std::string>();

            if ( !path.empty() ) {
                component.SetFont(
                    asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ path.c_str() } ).GetResource() );
            }
        }

        return [component = eastl::move( component ), placeFromTransform]( ComponentTarget &target ) {
            auto &result{ target.mActor.AddComponent<TextComponent>( component ) };

            if ( !placeFromTransform ) {
                return;
            }

            auto model{ target.mActor.GetComponent<TransformComponent>().GetTransform() };
            auto parent{ target.mActor.GetComponent<RelationComponent>().GetParent() };

            while ( parent ) {
                const auto *ancestor{ target.mWorld.FindByID( *parent ) };
                model = ancestor->GetComponent<TransformComponent>().GetTransform() * model;
                parent = ancestor->GetComponent<RelationComponent>().GetParent();
            }

            text::SetScreenTextModel( result.GetScreenPlacement(), model );
        };
    }

    static auto ReadCanvas( const ComponentReader &reader ) -> ComponentInstaller {
        CanvasComponent component{};
        component.GetCanvas() = DeserializeCanvas( reader.mNode );
        return InstallComponent( component );
    }

    // An image may show what an actor's camera sees.
    static auto ReconnectCanvas( ActorReferences &references ) -> void {
        if ( !references.mActor.HasComponent<CanvasComponent>() ) {
            return;
        }

        for ( auto &command: references.mActor.GetComponent<CanvasComponent>().GetCanvas().GetEditableCommands() ) {
            if ( command.mPictureActor != 0 ) {
                command.mPictureActor = references.mFind( command.mPictureActor );
            }
        }
    }

    auto AddUiSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "SpriteRendererComponent",
            .mHas = &HasComponentToWrite<SpriteRendererComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SpriteRendererComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeSprite( reader.mNode ) );
            },
            .mCopy = &CopyComponent<SpriteRendererComponent>,
        } );

        serializers.Add( {
            .mKey = "TilemapComponent",
            .mHas = &HasComponentToWrite<TilemapComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<TilemapComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeTilemap( reader.mNode ) );
            },
            .mCopy = &CopyComponent<TilemapComponent>,
        } );

        serializers.Add( {
            .mKey = "ShadowCaster2DComponent",
            .mHas = &HasComponentToWrite<ShadowCaster2DComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                writer.mOutput << yaml::kBeginMap;
                writer.mOutput << yaml::kKey << "Height" << yaml::kValue << writer.mActor.GetComponent<ShadowCaster2DComponent>().mHeight;
                writer.mOutput << yaml::kEndMap;
            },
            .mRead = []( const ComponentReader &reader ) {
                ShadowCaster2DComponent caster{};
                caster.mHeight = std::max( reader.mNode["Height"].as<core::f32>( caster.mHeight ), 0.0f );
                return InstallComponent( caster );
            },
            .mCopy = &CopyComponent<ShadowCaster2DComponent>,
        } );

        serializers.Add( {
            .mKey = "UiDocumentComponent",
            .mHas = &HasComponentToWrite<UiDocumentComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<UiDocumentComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeUiDocument( reader.mNode ) );
            },
            .mCopy = &CopyComponent<UiDocumentComponent>,
        } );

        serializers.Add( {
            .mKey = "TextComponent",
            .mHas = &HasComponentToWrite<TextComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<TextComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadText,
            .mCopy = &CopyComponent<TextComponent>,
        } );

        serializers.Add( {
            .mKey = "CanvasComponent",
            .mHas = &HasComponentToWrite<CanvasComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<CanvasComponent>(), writer.mOutput );
            },
            .mRead = &ReadCanvas,
            .mCopy = &CopyComponent<CanvasComponent>,
            .mReconnect = &ReconnectCanvas,
        } );
    }
}// namespace mikoto::scene
