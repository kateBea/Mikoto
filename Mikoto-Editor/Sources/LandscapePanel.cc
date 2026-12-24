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

#include <cstdio>

#include <imgui.h>

#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Application/PropertyWidgets.hh>
#include <Application/TerrainProperties.hh>
#include <Application/TerrainTiles.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/Utility.hh>

#include <Core/Core.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/EditorState.hh>

#include <Panels/LandscapePanel.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Terrain/TerrainFiles.hh>
#include <Renderer/Terrain/TerrainStroke.hh>

namespace mikoto::editor {

    // The mode tabs, in frame heights.
    static constexpr core::f32 kModeButtonHeight{ 1.3f };

    static auto FitTerrainToHeightmap( scene::LandscapeComponent &landscape ) -> bool {
        const auto heightmap{ landscape.GetHeightmap() };

        if ( !heightmap ) {
            return false;
        }

        auto world{ landscape.GetWorldDescription() };

        // Prefer an exact pixel-to-vertex match, including rectangular images.
        // Nonstandard section sizes remain valid and display their actual value.
        for ( core::u32 quads{ 255 }; quads > 0; --quads ) {
            if ( ( heightmap->GetWidth() - 1 ) % quads || ( heightmap->GetHeight() - 1 ) % quads ) {
                continue;
            }

            world.mQuadsPerSection = quads;
            world.mSectionsPerComponent = 1;
            world.mComponentsX = ( heightmap->GetWidth() - 1 ) / quads;
            world.mComponentsY = ( heightmap->GetHeight() - 1 ) / quads;

            if ( !renderer::IsTerrainDescriptionValid( world ) ) {
                continue;
            }

            landscape.SetComponentCount( 1, 1 );
            landscape.SetSectionsPerComponent( 1 );
            landscape.SetTerrainSection( quads );
            landscape.SetComponentCount( world.mComponentsX, world.mComponentsY );

            return true;
        }

        return false;
    }

    LandscapePanel::LandscapePanel( const LandscapePanelCreateInfo &info )
        : Panel{ "Landscape", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();

        const eastl::string icon{ imgui::GetStringFromUnicode( 58359 ) };
        mPanelHeaderName = imgui::widget::MakeIconTitle( icon.c_str(), mPanelName );

        mPanelIsVisible = false;
    }

    auto LandscapePanel::UpdateHeightmapPreview( const eastl::shared_ptr<const asset::Heightmap> &heightmap ) -> void {
        if ( mPreviewSource == heightmap ) {
            return;
        }

        mPreviewSource = heightmap;
        mHeightmapPreview.Reset();
        mPreviewError.clear();
        mMapSaveMessage.clear();

        if ( !heightmap ) {
            return;
        }

        try {
            // Build a small preview from the exact samples used by geometry.
            // Large heightmaps stay on the CPU; the UI needs at most 512 pixels per axis.
            const float factor{ glm::min( 1.0f, 512.0f / glm::max( heightmap->GetWidth(), heightmap->GetHeight() ) ) };
            const auto width{ glm::max( 1u, static_cast<core::u32>( heightmap->GetWidth() * factor ) ) };
            const auto height{ glm::max( 1u, static_cast<core::u32>( heightmap->GetHeight() * factor ) ) };
            eastl::vector<core::ubyte> pixels( static_cast<core::usize>( width ) * height * 4 );

            for ( core::u32 row{}; row < height; ++row ) {
                for ( core::u32 col{}; col < width; ++col ) {
                    const core::float2 uv{ static_cast<float>( col ) / glm::max( 1u, width - 1 ),
                        static_cast<float>( row ) / glm::max( 1u, height - 1 ) };
                    const auto value{ static_cast<core::ubyte>( glm::clamp( heightmap->Sample( uv ), 0.0f, 1.0f ) * 255.0f + 0.5f ) };
                    const core::usize pixel{ ( static_cast<core::usize>( row ) * width + col ) * 4 };
                    pixels[pixel] = pixels[pixel + 1] = pixels[pixel + 2] = value;
                    pixels[pixel + 3] = 255;
                }
            }

            auto image{ asset::ImageHandle::New() };
            image->mWidth = width;
            image->mHeight = height;
            image->mChannels = 4;
            image->mFormat = asset::ImageFormat::eRGBA8_UINT;
            image->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
            mHeightmapPreview = renderer::RenderSystem::Get()->GetGpuDevice()->CreateTexture(
                renderer::rhi::TextureCreateDescription{}
                    .SetName( "Landscape_HeightmapPreview" )
                    .SetImageData( image )
                    .SetWidth( width )
                    .SetHeight( height )
                    .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                    .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource )
                    .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) );
        } catch ( const std::exception &error ) {
            mPreviewError = error.what();
        }
    }

    auto LandscapePanel::AddTerrain() -> void {
        if ( CreateTerrain( *mEditorState ) ) {
            SetMode( TerrainEditMode::eManage );
        }
    }

    auto LandscapePanel::SetMode( const TerrainEditMode mode ) -> void {
        mEditorState->mTerrainGesture.End( *mEditorState );
        mEditorState->mTerrainTool.mMode = mode;
        mEditorState->mTerrainTool.mEnabled = mode != TerrainEditMode::eManage;
    }

    auto LandscapePanel::DrawTerrains( const scene::Actor &current ) -> bool {
        const auto &style{ ImGui::GetStyle() };
        const auto label{ imgui::widget::LocalizedLabel( "landscape_new_terrain" ) };
        const float buttonWidth{ ImGui::CalcTextSize( label.c_str(), nullptr, true ).x + 2.0f * style.FramePadding.x };
        ImGui::SetNextItemWidth( glm::max( ImGui::GetContentRegionAvail().x - buttonWidth - style.ItemSpacing.x, 1.0f ) );

        if ( ImGui::BeginCombo( "##CurrentTerrain", current.GetComponent<scene::TagComponent>().GetTag().c_str() ) ) {
            for ( auto [entity, landscape, tag]: mEditorState->mActiveScene->GetRegistry().view<scene::LandscapeComponent, scene::TagComponent>().each() ) {
                const auto *terrain{ mEditorState->mActiveScene->FindByID( tag.GetGuid() ) };

                // Tiles can share a name.
                ImGui::PushID( static_cast<int>( entt::to_integral( entity ) ) );

                if ( terrain && ImGui::Selectable( tag.GetTag().c_str(), terrain == MKT_ADDRESSOF( current ) ) ) {
                    mEditorState->SetCurrentTerrain( *terrain );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "landscape_current_terrain_help" ).c_str() );
        ImGui::SameLine();
        return ImGui::Button( label.c_str() );
    }

    auto LandscapePanel::DrawModes() -> void {
        static constexpr eastl::array<core::cstr, static_cast<core::usize>( TerrainEditMode::eCount )> kModes{
            "terrain_mode_manage", "terrain_mode_sculpt", "terrain_mode_paint" };
        const auto current{ mEditorState->mTerrainTool.mMode };

        if ( !ImGui::BeginTable( "##TerrainModeTabs", static_cast<int>( kModes.size() ), ImGuiTableFlags_SizingStretchSame ) ) {
            return;
        }

        for ( core::u32 index{}; index < kModes.size(); ++index ) {
            const auto mode{ static_cast<TerrainEditMode>( index ) };
            const bool isSelected{ current == mode };
            ImGui::TableNextColumn();

            if ( isSelected ) {
                const auto color{ ImGui::GetStyleColorVec4( ImGuiCol_SliderGrabActive ) };
                ImGui::PushStyleColor( ImGuiCol_Button, color );
                ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color );
                ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
            }

            if ( ImGui::Button( MKT_LOC( kModes[index] ).c_str(), { -1.0f, ImGui::GetFrameHeight() * kModeButtonHeight } ) ) {
                SetMode( mode );
                mSelectGeneratedNoise = !isSelected && mode == TerrainEditMode::eManage;
            }

            if ( isSelected ) {
                ImGui::PopStyleColor( 3 );
            }
        }

        ImGui::EndTable();
    }

    auto LandscapePanel::DrawMirror() -> void {
        static constexpr eastl::array<core::cstr, 2> kAxes{ "terrain_mirror_x", "terrain_mirror_z" };
        static constexpr eastl::array<core::cstr, 2> kHalves{ "terrain_mirror_from_lower", "terrain_mirror_from_higher" };

        if ( !ImGui::CollapsingHeader( MKT_LOC( "terrain_mirror" ).c_str() ) ) {
            return;
        }

        if ( BeginTerrainTable( "##TerrainMirror" ) ) {
            DrawTerrainChoice( "terrain_mirror_axis", mMirrorAxis, kAxes );
            DrawTerrainChoice( "terrain_mirror_half", mMirrorHalf, kHalves );
            ImGui::EndTable();
        }

        if ( ImGui::Button( MKT_LOC( "terrain_mirror_apply" ).c_str(), { -1.0f, 0.0f } ) ) {
            mEditorState->mTerrainGesture.Mirror( *mEditorState, mMirrorAxis, mMirrorHalf == 1 );
        }
    }

    auto LandscapePanel::DrawSculpt( scene::Actor &entity ) -> void {
        mBrushInspector.DrawTools( *mEditorState );
        mBrushInspector.DrawToolSettings( *mEditorState );
        mBrushInspector.DrawBrush( *mEditorState );
        mLayerList.Draw( *mEditorState, entity );
        DrawMirror();
    }

    auto LandscapePanel::DrawPaint( scene::Actor &entity ) -> void {
        auto &landscape{ entity.GetComponent<scene::LandscapeComponent>() };
        DrawTerrainSurfaceLayers( landscape, mEditorState->mTerrainTool.mSettings.mPaintLayer, mLayerPreviews );
        DrawLayerFiles( landscape );
        mBrushInspector.DrawToolSettings( *mEditorState );
        mBrushInspector.DrawBrush( *mEditorState );
        mLayerList.Draw( *mEditorState, entity );

        if ( ImGui::CollapsingHeader( MKT_LOC( "terrain_grass" ).c_str() ) ) {
            mGrassInspector.Draw( landscape );
        }
    }

    // The chosen material layer as a grey picture, for other programs.
    auto LandscapePanel::DrawLayerFiles( scene::LandscapeComponent &landscape ) -> void {
        const auto layer{ mEditorState->mTerrainTool.mSettings.mPaintLayer };
        const float half{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };
        const bool imports{ ImGui::Button( MKT_LOC( "terrain_layer_import" ).c_str(), { half, 0.0f } ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_import_help" ).c_str() );
        ImGui::SameLine();
        const bool exports{ ImGui::Button( MKT_LOC( "terrain_layer_export" ).c_str(), { half, 0.0f } ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_export_help" ).c_str() );

        if ( imports || exports ) {
            mLayerFileMessage.clear();
            const auto name{ string::Format( "Terrain_{}.png", landscape.GetSurfaceSettings().mLayers[layer].mName ) };
            const auto file{ imports ? filesystem::OpenFileDialog( { { "Image", "png,jpg,jpeg,bmp,tga,hdr" } } )
                                     : filesystem::SaveFileDialog( name, { { "PNG", "png" } } ) };

            if ( !file.IsEmpty() ) {
                try {
                    // Unpainted ground has the weights its height and slope give.
                    renderer::TerrainStroke stroke{ landscape.GetWorldDescription(), landscape.GetSurfaceSettings(), landscape.GetMaps() };

                    if ( imports ) {
                        mEditorState->mTerrainGesture.SetPaint( *mEditorState, renderer::LoadTerrainLayer( file, stroke.GetPaint(), layer ) );
                    }
                    else {
                        renderer::SaveTerrainLayer( file, stroke.GetPaint(), layer );
                        mLayerFileMessage = string::Format( "{} {}", MKT_LOC( "terrain_saved" ), file.GetAbsolute() );
                    }
                } catch ( const std::exception &error ) {
                    mLayerFileMessage = error.what();
                }
            }
        }

        if ( !mLayerFileMessage.empty() ) {
            ImGui::TextWrapped( "%s", mLayerFileMessage.c_str() );
        }
    }

    auto LandscapePanel::DrawSplit( const scene::Actor &entity ) -> void {
        // The tile counts a side is offered in.
        static constexpr eastl::array<core::u32, 4> kSides{ 2, 4, 8, 16 };
        const auto sideLabel{ string::Format( "{} x {}", mSplitSide, mSplitSide ) };
        ImGui::SeparatorText( MKT_LOC( "terrain_split" ).c_str() );
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * 0.4f );

        if ( ImGui::BeginCombo( "##TerrainSplitSide", sideLabel.c_str() ) ) {
            for ( const auto side: kSides ) {
                if ( ImGui::Selectable( string::Format( "{} x {}", side, side ).c_str(), side == mSplitSide ) ) {
                    mSplitSide = side;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !CanSplitTerrain( entity, mSplitSide ) );
        mWantsSplit |= ImGui::Button( MKT_LOC( "terrain_split_apply" ).c_str(), { -1.0f, 0.0f } );
        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_split_help" ).c_str() );
    }

    auto LandscapePanel::DrawExport( const scene::LandscapeComponent &landscape ) -> void {
        const auto heightmap{ landscape.GetHeightmap() };
        ImGui::Spacing();
        ImGui::BeginDisabled( !heightmap );
        const bool saves{ ImGui::Button( MKT_LOC( "terrain_height_export" ).c_str(), { -1.0f, 0.0f } ) };
        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_height_export_help" ).c_str() );

        if ( saves ) {
            const auto file{ filesystem::SaveFileDialog( "TerrainHeights.png", { { "16-bit PNG", "png" }, { "16-bit raw", "r16,raw" } } ) };

            if ( !file.IsEmpty() ) {
                mMapSaveMessage.clear();
                mPreviewError.clear();

                try {
                    renderer::SaveTerrainHeights( file, *heightmap );

                    // What another program needs to read the heights back in metres.
                    const auto world{ landscape.GetWorldDescription() };
                    const auto range{ world.mBaseElevation + heightmap->GetRange() * world.mHeightScale };
                    mMapSaveMessage = string::Format( "{} {}\n{:.2f} m - {:.2f} m, {:.1f} x {:.1f} m", MKT_LOC( "terrain_saved" ), file.GetAbsolute(),
                        range.x, range.y, world.GetWorldSize().x, world.GetWorldSize().y );
                } catch ( const std::exception &error ) {
                    mPreviewError = error.what();
                }
            }
        }

        if ( !mMapSaveMessage.empty() ) {
            ImGui::TextWrapped( "%s", mMapSaveMessage.c_str() );
        }
    }

    auto LandscapePanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto requested{ mEditorState->mOpen.mLandscape.Take() } ) {
            SetVisible( true );
            SetMode( *requested );
            ImGui::SetNextWindowFocus();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 680.0f, 650.0f }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }

        auto *scene{ mEditorState->mActiveScene };
        auto *entity{ mEditorState->GetCurrentTerrain() };

        if ( !entity ) {
            UpdateHeightmapPreview( {} );
            ImGui::TextWrapped( "%s", MKT_LOC( "landscape_no_terrain" ).c_str() );
            ImGui::BeginDisabled( !scene );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "landscape_new_terrain" ).c_str(), { -1.0f, 0.0f } ) ) {
                AddTerrain();
            }

            ImGui::EndDisabled();
            ImGui::End();
            return;
        }

        auto &landscape{ entity->GetComponent<scene::LandscapeComponent>() };
        const auto id{ entity->GetComponent<scene::TagComponent>().GetGuid() };

        if ( mEditedScene != scene || mEditedEntity != id ) {
            mEditedScene = scene;
            mEditedEntity = id;
            mImportPath = landscape.GetHeightmapReference().GetPath();
            mEditError.clear();
            mPreviewSelected = false;
        }

        if ( DrawTerrains( *entity ) ) {
            AddTerrain();
            ImGui::End();
            return;
        }

        DrawModes();

        const auto mode{ mEditorState->mTerrainTool.mMode };

        if ( mode == TerrainEditMode::eManage ) {
            DrawManage( *entity );

            // After the panel's own undo gesture: a split records itself.
            if ( mWantsSplit ) {
                mWantsSplit = false;
                SplitTerrain( *mEditorState, *entity, mSplitSide );
            }

            ImGui::End();
            return;
        }

        // The tools' targets are the panel's too, so its buttons work with the brush put away.
        mEditorState->mTerrainGesture.SetTarget( *mEditorState, entity );
        const auto capture{ [&]() -> eastl::optional<TerrainSnapshot> { return CaptureTerrain( landscape ); } };
        mTerrainUndoGesture.Begin( mEditorState->mUndo, capture );
        ImGui::BeginDisabled( scene->IsPlaying() || scene->IsSimulating() );

        if ( mode == TerrainEditMode::eSculpt ) {
            DrawSculpt( *entity );
        }
        else {
            DrawPaint( *entity );
        }

        ImGui::EndDisabled();
        mTerrainUndoGesture.End( mEditorState->mUndo, capture, [&]( TerrainSnapshot before, TerrainSnapshot after ) {
            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "undo_edit_landscape" ), eastl::make_unique<TerrainEditCommand>( id, eastl::move( before ), eastl::move( after ) ) );
        } );
        ImGui::End();
    }

    auto LandscapePanel::DrawManage( scene::Actor &entity ) -> void {
        auto &landscape{ entity.GetComponent<scene::LandscapeComponent>() };

        // One undo step of the whole actor per finished edit: its transform is here too.
        const auto captureLandscape = [this]() -> eastl::optional<ActorSnapshot> {
            if ( !mEditorState->mActiveScene || mEditedEntity == 0 ) {
                return eastl::nullopt;
            }

            return CaptureActors( *mEditorState->mActiveScene, eastl::span<const core::u64>{ &mEditedEntity, 1 } );
        };

        mUndoGesture.Begin( mEditorState->mUndo, captureLandscape );

        if ( !ImGui::BeginTable( "##LandscapeLayout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV ) ) {
            return;
        }

        ImGui::TableSetupColumn( "Preview", ImGuiTableColumnFlags_WidthStretch, 0.30f );
        ImGui::TableSetupColumn( "Settings", ImGuiTableColumnFlags_WidthStretch, 0.70f );
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::TextUnformatted( "Heightmap / Noise" );
        UpdateHeightmapPreview( landscape.GetHeightmap() );

        if ( mHeightmapPreview ) {
            const float width{ glm::max( 1.0f, ImGui::GetContentRegionAvail().x - 4.0f ) };
            const float ratio{ static_cast<float>( mHeightmapPreview->GetHeight() ) / mHeightmapPreview->GetWidth() };
            // Preserve aspect ratio without making tall sources consume the whole panel.
            const float shownWidth{ glm::min( width, 300.0f / ratio ) };
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { 2.0f, 2.0f } );

            if ( imgui::widget::PushImageButton( "##TerrainHeightmapPreview", imgui::ImGuiService::Get()->GetTextureID( mHeightmapPreview ),
                     { shownWidth, shownWidth * ratio } ) ) {
                mPreviewSelected = !mPreviewSelected;
            }

            ImGui::PopStyleVar();

            if ( mPreviewSelected || ImGui::IsItemHovered() ) {
                ImGui::GetWindowDrawList()->AddRect( ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                    ImGui::GetColorU32( ImGuiCol_HeaderActive ), ImGui::GetStyle().FrameRounding, 0, 2.0f );
            }

            ImGui::Text( "%u x %u", mPreviewSource->GetWidth(), mPreviewSource->GetHeight() );
            ImGui::TextWrapped( "Red channel supplies height. Preview clips values outside 0..1; HDR terrain heights remain unchanged." );
        }
        else {
            ImGui::TextWrapped( "Import a heightmap or use Generated Noise to preview it here." );
        }

        DrawExport( landscape );

        if ( const auto request{ landscape.GetNoiseGeneration() }; request && !request->GetHeightmap() && request->GetError().empty() ) {
            ImGui::TextWrapped( "Generating noise..." );
        }

        if ( !mPreviewError.empty() ) {
            ImGui::TextWrapped( "%s", mPreviewError.c_str() );
        }

        ImGui::SeparatorText( MKT_LOC( "render_debug_view" ).c_str() );
        eastl::array debugViews{ MKT_LOC( "render_debug_none" ).c_str(),
            MKT_LOC( "render_debug_vertices" ).c_str(),
            MKT_LOC( "render_debug_grid" ).c_str(),
            MKT_LOC( "render_debug_vertices_grid" ).c_str() };
        int debugView{ ( landscape.AreVerticesVisible() ? 1 : 0 ) | ( landscape.IsGridVisible() ? 2 : 0 ) };
        ImGui::SetNextItemWidth( -1.0f );

        if ( ImGui::Combo( "##LandscapeDebugView", &debugView, debugViews.data(), debugViews.size() ) ) {
            landscape.SetShowVertices( ( debugView & 1 ) != 0 );
            landscape.SetShowGrid( ( debugView & 2 ) != 0 );
        }

        const auto grid{ landscape.GetWorldDescription() };
        ImGui::Text( "%u vertices", grid.GetResolutionX() * grid.GetResolutionY() );
        ImGui::Text( "%u triangles", ( grid.GetResolutionX() - 1 ) * ( grid.GetResolutionY() - 1 ) * 2 );

        ImGui::TableSetColumnIndex( 1 );
        ImGui::SeparatorText( MKT_LOC( "terrain_height_source" ).c_str() );

        bool importTab{};
        bool generatedTab{};
        bool noiseChanged{};
        auto noise{ landscape.GetNoiseSettings() };

        if ( ImGui::BeginTabBar( "##TerrainSource" ) ) {
            if ( ImGui::BeginTabItem( "Create New" ) ) {
                ImGui::TextWrapped( "Edit the selected landscape below. Create Flat clears its heightmap." );
                ImGui::EndTabItem();
            }

            if ( ImGui::BeginTabItem( "Import from File" ) ) {
                importTab = true;
                ImGui::TextWrapped( "%s", MKT_LOC( "terrain_import_help" ).c_str() );
                ImGui::EndTabItem();
            }

            if ( ImGui::BeginTabItem( "Generated Noise", nullptr, mSelectGeneratedNoise ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None ) ) {
                generatedTab = true;
                ImGui::TextWrapped( "Generate a height texture from fBm and Perlin. Editing parameters updates the terrain and the preview automatically." );
                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
            mSelectGeneratedNoise = false;
        }

        const auto accept{ [this]( bool success ) {
            mEditError = success ? "" : "Invalid terrain size. Use positive component counts and at most 4,194,304 vertices per landscape.";
        } };
        auto world{ landscape.GetWorldDescription() };

        if ( ImGui::BeginTable( "##TerrainSettings", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp ) ) {
            ImGui::TableSetupColumn( "Property", ImGuiTableColumnFlags_WidthStretch, 0.42f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, 0.58f );

            if ( generatedTab ) {
                DrawTerrainRow( "fBm Frequency" );
                noiseChanged |= imgui::widget::CircleSlider( "##NoiseFrequency", &noise.mFBM.mFrequency, 0.01f, 64.0f, "%.2f" );
                DrawTerrainRow( "fBm Amplitude" );
                noiseChanged |= imgui::widget::CircleSlider( "##NoiseAmplitude", &noise.mFBM.mAmplitude, 0.0f, 4.0f, "%.2f" );
                DrawTerrainRow( "Persistence" );
                noiseChanged |= imgui::widget::CircleSlider( "##NoisePersistence", &noise.mFBM.mPersistence, 0.0f, 1.0f, "%.2f" );
                DrawTerrainRow( "Lacunarity" );
                noiseChanged |= imgui::widget::CircleSlider( "##NoiseLacunarity", &noise.mFBM.mLacunarity, 1.0f, 4.0f, "%.2f" );
                DrawTerrainRow( "Octaves" );
                int octaves{ static_cast<int>( noise.mFBM.mOctaves ) };

                if ( ImGui::DragInt( "##NoiseOctaves", &octaves, 1.0f, 1, 12, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                    noise.mFBM.mOctaves = static_cast<core::u32>( octaves );
                    noiseChanged = true;
                }

                DrawTerrainRow( "Perlin Frequency" );
                noiseChanged |= imgui::widget::CircleSlider( "##PerlinFrequency", &noise.mPerlinFrequency, 0.01f, 64.0f, "%.2f" );
                DrawTerrainRow( "Perlin Amplitude" );
                noiseChanged |= imgui::widget::CircleSlider( "##PerlinAmplitude", &noise.mPerlinAmplitude, 0.0f, 4.0f, "%.2f" );
                DrawTerrainRow( "Perlin Blend" );
                noiseChanged |= imgui::widget::CircleSlider( "##PerlinBlend", &noise.mPerlinBlend, 0.0f, 1.0f, "%.2f" );

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetTooltip( "0: fBm only. 1: Perlin only. Values between blend both layers." );
                }

                DrawTerrainRow( "Noise Offset X" );
                noiseChanged |= imgui::widget::CircleSlider( "##NoiseOffsetX", &noise.mOffset.x, -256.0f, 256.0f, "%.2f" );
                DrawTerrainRow( "Noise Offset Y" );
                noiseChanged |= imgui::widget::CircleSlider( "##NoiseOffsetY", &noise.mOffset.y, -256.0f, 256.0f, "%.2f" );
                DrawTerrainRow( "Generated Resolution" );
                ImGui::TextUnformatted( "1024 x 1024" );
            }

            if ( importTab ) {
                DrawTerrainRow( "Heightmap File" );
                auto path{ mImportPath.GetAbsolute() };
                ImGui::InputText( "##HeightmapPath", path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly );

                if ( ImGui::Button( "Browse...", { -1.0f, 0.0f } ) ) {
                    const auto selected{ filesystem::OpenFileDialog( { { "Heightmap", "png,r16,raw,jpg,jpeg,bmp,tga,hdr" } } ) };

                    if ( !selected.IsEmpty() ) {
                        mImportPath = selected;
                    }
                }

                DrawTerrainRow( "Heightmap Resolution" );

                if ( const auto image{ landscape.GetHeightmap() } ) {
                    ImGui::Text( "%u x %u (loaded)", image->GetWidth(), image->GetHeight() );
                }
                else {
                    ImGui::TextDisabled( "No heightmap loaded" );
                }
            }

            auto &transform{ entity.GetComponent<scene::TransformComponent>() };
            auto location{ transform.GetTranslation() };
            auto rotation{ transform.GetRotation() };
            auto scale{ transform.GetScale() };

            DrawTerrainRow( "Location" );

            // Positions are double ( large worlds ), so the location is edited as doubles.
            if ( ImGui::DragScalarN( "##TerrainLocation", ImGuiDataType_Double, &location.x, 3, 0.1f, nullptr, nullptr, "%.3f" ) ) {
                transform.SetTranslation( location );
            }

            DrawTerrainRow( "Rotation" );

            if ( ImGui::DragFloat3( "##TerrainRotation", &rotation.x, 0.1f ) ) {
                transform.SetRotation( rotation );
            }

            DrawTerrainRow( "Scale" );

            if ( ImGui::DragFloat3( "##TerrainScale", &scale.x, 0.01f, 0.001f, 10000.0f ) ) {
                transform.SetScale( scale );
            }

            DrawTerrainRow( "Origin (local XZ)" );

            if ( ImGui::DragFloat2( "##TerrainOrigin", &world.mOrigin.x, 0.1f ) ) {
                landscape.SetOrigin( world.mOrigin );
                accept( landscape.GetWorldDescription().mOrigin == world.mOrigin );
            }

            DrawTerrainRow( "Vertex Spacing" );

            if ( imgui::widget::CircleSlider( "##TerrainSpacing", &world.mVertexSpacing, 0.001f, 10000.0f, "%.3f" ) ) {
                landscape.SetVertexSpacing( world.mVertexSpacing );
                accept( landscape.GetWorldDescription().mVertexSpacing == world.mVertexSpacing );
            }

            DrawTerrainRow( "Height Scale" );

            if ( imgui::widget::CircleSlider( "##TerrainHeight", &world.mHeightScale, 0.0f, 100000.0f, "%.2f" ) ) {
                landscape.SetHeightScale( world.mHeightScale );
                accept( landscape.GetWorldDescription().mHeightScale == world.mHeightScale );
            }

            DrawTerrainRow( "Base Elevation" );

            if ( imgui::widget::CircleSlider( "##TerrainElevation", &world.mBaseElevation, -100000.0f, 100000.0f, "%.2f" ) ) {
                landscape.SetBaseElevation( world.mBaseElevation );
                accept( landscape.GetWorldDescription().mBaseElevation == world.mBaseElevation );
            }

            // The same two settings as other programs export them: the heights of black and white.
            if ( importTab ) {
                DrawTerrainRow( MKT_LOC( "terrain_import_heights" ).c_str() );
                core::float2 heights{ world.mBaseElevation, world.mBaseElevation + world.mHeightScale };

                if ( ImGui::DragFloat2( "##TerrainImportHeights", &heights.x, 0.5f, -100000.0f, 100000.0f, "%.2f m" ) ) {
                    landscape.SetBaseElevation( heights.x );
                    landscape.SetHeightScale( glm::max( heights.y - heights.x, 0.0f ) );
                    world = landscape.GetWorldDescription();
                }

                DrawTerrainRow( MKT_LOC( "terrain_import_size" ).c_str() );
                auto width{ world.GetWorldSize().x };

                if ( ImGui::DragFloat( "##TerrainImportSize", &width, 1.0f, 1.0f, 1000000.0f, "%.1f m" ) ) {
                    landscape.SetVertexSpacing( width / static_cast<float>( world.GetResolutionX() - 1 ) );
                    world = landscape.GetWorldDescription();
                }
            }

            DrawTerrainRow( MKT_LOC( "terrain_precision" ).c_str() );
            bool isPrecise{ world.mPrecision == asset::HeightPrecision::e32Bit };

            if ( imgui::widget::ToggleSwitch( "##TerrainPrecision", isPrecise ) ) {
                landscape.SetHeightPrecision( isPrecise ? asset::HeightPrecision::e32Bit : asset::HeightPrecision::e16Bit );
            }

            imgui::widget::TooltipText( MKT_LOC( "terrain_precision_help" ) );

            DrawTerrainRow( MKT_LOC( "landscape_low_color" ).c_str() );

            if ( ImGui::ColorEdit3( "##TerrainLowColor", &world.mLowColor.x ) ) {
                landscape.SetLowColor( world.mLowColor );
            }

            DrawTerrainRow( MKT_LOC( "landscape_middle_color" ).c_str() );

            if ( ImGui::ColorEdit3( "##TerrainMiddleColor", &world.mMiddleColor.x ) ) {
                landscape.SetMiddleColor( world.mMiddleColor );
            }

            DrawTerrainRow( MKT_LOC( "landscape_high_color" ).c_str() );

            if ( ImGui::ColorEdit3( "##TerrainHighColor", &world.mHighColor.x ) ) {
                landscape.SetHighColor( world.mHighColor );
            }

            DrawTerrainRow( "Section Size" );
            const auto sectionLabel{ string::Format( "{} x {} Quads", world.mQuadsPerSection, world.mQuadsPerSection ) };

            if ( ImGui::BeginCombo( "##TerrainSection", sectionLabel.c_str() ) ) {
                for ( const core::u32 quads: { 7u, 15u, 31u, 63u, 127u, 255u } ) {
                    const auto label{ string::Format( "{} x {} Quads", quads, quads ) };

                    if ( ImGui::Selectable( label.c_str(), quads == world.mQuadsPerSection ) ) {
                        landscape.SetTerrainSection( quads );
                        accept( landscape.GetWorldDescription().mQuadsPerSection == quads );
                    }
                }

                ImGui::EndCombo();
            }

            DrawTerrainRow( "Sections Per Component" );
            int sections{ static_cast<int>( world.mSectionsPerComponent ) - 1 };

            if ( ImGui::Combo( "##TerrainSections", &sections,
                     "1 x 1 Section\0"
                     "2 x 2 Sections\0" ) ) {
                const auto sectionCount{ core::as<core::u32>( sections + 1 ) };
                landscape.SetSectionsPerComponent( sectionCount );
                accept( landscape.GetWorldDescription().mSectionsPerComponent == sectionCount );
            }

            DrawTerrainRow( "Number of Components" );
            int counts[2]{ static_cast<int>( world.mComponentsX ), static_cast<int>( world.mComponentsY ) };

            if ( ImGui::DragInt2( "##TerrainComponents", counts, 1.0f, 1, 256, "%d", ImGuiSliderFlags_AlwaysClamp ) ) {
                const auto x{ core::as<core::u32>( counts[0] ) };
                const auto y{ core::as<core::u32>( counts[1] ) };
                landscape.SetComponentCount( x, y );

                const auto applied{ landscape.GetWorldDescription() };
                accept( applied.mComponentsX == x && applied.mComponentsY == y );
            }

            world = landscape.GetWorldDescription();
            DrawTerrainRow( "Overall Resolution" );
            int resolution[2]{ static_cast<int>( world.GetResolutionX() ), static_cast<int>( world.GetResolutionY() ) };
            ImGui::InputInt2( "##TerrainResolution", resolution, ImGuiInputTextFlags_ReadOnly );
            DrawTerrainRow( "Total Components" );
            int count{ static_cast<int>( world.GetTotalComponents() ) };
            ImGui::InputInt( "##TerrainComponentTotal", &count, 0, 0, ImGuiInputTextFlags_ReadOnly );
            DrawTerrainRow( "World Size (local XZ)" );
            const auto size{ world.GetWorldSize() };
            ImGui::Text( "%.2f x %.2f", size.x, size.y );
            ImGui::EndTable();
        }

        ImGui::Spacing();

        if ( generatedTab ) {
            const bool generate{ ImGui::Button( "Generate / Apply", { -1.0f, 0.0f } ) };

            if ( noiseChanged || generate ) {
                if ( noise.IsValid() ) {
                    landscape.SetGeneratedNoise( noise );
                    mEditError.clear();
                }
                else {
                    mEditError = "Invalid noise parameters.";
                }

                mImportPath = {};
            }
        }
        else if ( importTab ) {
            const float half{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };
            ImGui::BeginDisabled( !landscape.GetHeightmap() );

            if ( ImGui::Button( "Fit to Data", { half, 0.0f } ) ) {
                mEditError = FitTerrainToHeightmap( landscape ) ? "" : "An exact fit exceeds the grid limits. The current grid still samples the full image.";
            }

            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled( mImportPath.IsEmpty() );

            if ( ImGui::Button( "Import / Reload", { -1.0f, 0.0f } ) ) {
                landscape.SetHeightmap( asset::AssetRef<asset::Texture>{ mImportPath } );
                mEditError.clear();
            }

            ImGui::EndDisabled();
        }
        else if ( ImGui::Button( "Create Flat", { -1.0f, 0.0f } ) ) {
            landscape.ClearHeightmap();
            mImportPath = {};
            mEditError.clear();
        }

        if ( !mEditError.empty() ) {
            ImGui::TextWrapped( "%s", mEditError.c_str() );
        }

        if ( !landscape.GetHeightmapError().empty() ) {
            ImGui::TextWrapped( "%s", landscape.GetHeightmapError().c_str() );
        }

        DrawSplit( entity );
        ImGui::TextWrapped( "%s", MKT_LOC( "terrain_manage_help" ).c_str() );
        ImGui::EndTable();

        mUndoGesture.End( mEditorState->mUndo, captureLandscape, [this]( ActorSnapshot before, ActorSnapshot after ) {
            mEditorState->mUndo.Push( *mEditorState, MKT_LOC( "undo_edit_landscape" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }
}// namespace mikoto::editor
