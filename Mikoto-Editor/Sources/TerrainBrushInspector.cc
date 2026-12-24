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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <imgui.h>

#include <glm/glm.hpp>

#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/TerrainBrushInspector.hh>
#include <Application/TerrainProperties.hh>

#include <Assets/AssetRegistryService.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using renderer::TerrainBrushShape;
    using renderer::TerrainFalloff;
    using renderer::TerrainTool;

    static constexpr int kToolColumns{ 5 };

    // Buttons with a caption below their icon, in lines of text, and mask thumbnails in font sizes.
    static constexpr f32 kToolButtonHeight{ 3.2f };
    static constexpr f32 kMaskSize{ 3.0f };

    // Inside the terrain folder.
    static constexpr core::cstr kShapeFolder{ "Shapes" };
    static constexpr core::cstr kPatternFolder{ "Patterns" };

    // Icons come from one merged family: some Material Icons share code points with Font Awesome.
    auto GetTerrainToolOption( const TerrainTool tool ) -> TerrainOption {
        switch ( tool ) {
            case TerrainTool::eSmooth: return { ICON_FA_WATER, "terrain_tool_smooth" };
            case TerrainTool::eFlatten: return { ICON_FA_RULER_HORIZONTAL, "terrain_tool_flatten" };
            case TerrainTool::eRamp: return { ICON_FA_ARROW_TREND_UP, "terrain_tool_ramp" };
            case TerrainTool::eErosion: return { ICON_FA_MOUNTAIN, "terrain_tool_erosion" };
            case TerrainTool::eHydro: return { ICON_FA_DROPLET, "terrain_tool_hydro" };
            case TerrainTool::eNoise: return { ICON_FA_WAVE_SQUARE, "terrain_tool_noise" };
            case TerrainTool::eVisibility: return { ICON_FA_EYE, "terrain_tool_visibility" };
            case TerrainTool::eCopy: return { ICON_FA_CLONE, "terrain_tool_copy" };
            case TerrainTool::ePaint: return { ICON_FA_PAINTBRUSH, "terrain_tool_paint" };
            default: return { ICON_FA_BRUSH, "terrain_tool_sculpt" };
        }
    }

    auto GetTerrainShapeOption( const TerrainBrushShape shape ) -> TerrainOption {
        switch ( shape ) {
            case TerrainBrushShape::eAlpha: return { ICON_FA_IMAGE, "terrain_brush_alpha" };
            case TerrainBrushShape::ePattern: return { ICON_FA_TABLE_CELLS, "terrain_brush_pattern" };
            default: return { ICON_FA_CIRCLE, "terrain_brush_circle" };
        }
    }

    auto GetTerrainFalloffOption( const TerrainFalloff falloff ) -> TerrainOption {
        switch ( falloff ) {
            case TerrainFalloff::eLinear: return { ICON_FA_SLASH, "terrain_falloff_linear" };
            case TerrainFalloff::eSpherical: return { ICON_FA_CIRCLE_NOTCH, "terrain_falloff_spherical" };
            case TerrainFalloff::eTip: return { ICON_FA_CARET_UP, "terrain_falloff_tip" };
            default: return { ICON_FA_BELL, "terrain_falloff_smooth" };
        }
    }

    // A button with its icon above its caption. Each line is centred on its own: ImGui would centre
    // the two as one block.
    static auto DrawCaptionedButton( const TerrainOption &option, const bool isSelected ) -> bool {
        const auto &caption{ MKT_LOC( option.mLabelKey ) };

        if ( isSelected ) {
            const auto color{ ImGui::GetStyleColorVec4( ImGuiCol_SliderGrabActive ) };
            ImGui::PushStyleColor( ImGuiCol_Button, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
        }

        ImGui::PushID( option.mLabelKey );
        const bool isPressed{ ImGui::Button( "##Button", { -1.0f, ImGui::GetTextLineHeight() * kToolButtonHeight } ) };
        ImGui::PopID();

        if ( isSelected ) {
            ImGui::PopStyleColor( 3 );
        }

        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        const auto iconSize{ ImGui::CalcTextSize( option.mIcon ) };
        const auto textSize{ ImGui::CalcTextSize( caption.c_str() ) };
        const f32 gap{ ImGui::GetStyle().ItemInnerSpacing.y };
        const f32 top{ ( minimum.y + maximum.y - iconSize.y - gap - textSize.y ) * 0.5f };
        const auto color{ ImGui::GetColorU32( ImGuiCol_Text ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        draw->PushClipRect( minimum, maximum, true );
        draw->AddText( { ( minimum.x + maximum.x - iconSize.x ) * 0.5f, top }, color, option.mIcon );
        draw->AddText( { ( minimum.x + maximum.x - textSize.x ) * 0.5f, top + iconSize.y + gap }, color, caption.c_str() );
        draw->PopClipRect();
        return isPressed;
    }

    auto TerrainBrushInspector::DrawTools( EditorState &state ) -> void {
        auto &tool{ state.mTerrainTool };

        if ( !ImGui::BeginTable( "##SculptTools", kToolColumns, ImGuiTableFlags_SizingStretchSame ) ) {
            return;
        }

        for ( const auto entry: { TerrainTool::eSculpt, TerrainTool::eSmooth, TerrainTool::eFlatten, TerrainTool::eRamp, TerrainTool::eNoise,
                                  TerrainTool::eErosion, TerrainTool::eHydro, TerrainTool::eVisibility, TerrainTool::eCopy } ) {
            ImGui::TableNextColumn();

            if ( DrawCaptionedButton( GetTerrainToolOption( entry ), tool.mSculptTool == entry ) ) {
                state.mTerrainGesture.End( state );
                tool.mSculptTool = entry;

                // Choosing the same tool also resumes brushing after Escape.
                tool.mEnabled = true;
            }
        }

        ImGui::EndTable();
    }

    auto DrawTerrainErosion( renderer::SlideErosionSettings &settings, const bool isRare ) -> void {
        if ( isRare ) {
            DrawTerrainNumber( "terrain_erosion_unevenness", settings.mNoise, { 0.0f, 1.0f } );
            DrawTerrainNumber( "terrain_noise_size", settings.mNoiseSize, { 0.5f, 500.0f }, "%.1f m" );
            return;
        }

        DrawTerrainNumber( "terrain_erosion_angle", settings.mAngle, { 0.0f, 80.0f }, "%.0f deg", "terrain_erosion_angle_help" );
        DrawTerrainNumber( "terrain_erosion_depth", settings.mDepth, { 0.01f, 100.0f }, "%.2f m", "terrain_erosion_depth_help" );
    }

    auto DrawTerrainErosion( renderer::WaterErosionSettings &settings, const bool isRare ) -> void {
        if ( isRare ) {
            DrawTerrainNumber( "terrain_hydro_capacity", settings.mCapacity, { 0.1f, 10.0f } );
            DrawTerrainNumber( "terrain_hydro_dissolving", settings.mDissolving, { 0.0f, 10.0f } );
            DrawTerrainNumber( "terrain_hydro_deposition", settings.mDepositing, { 0.0f, 10.0f } );
            DrawTerrainNumber( "terrain_hydro_evaporation", settings.mEvaporation, { 0.0f, 1.0f } );
            DrawTerrainNumber( "terrain_erosion_unevenness", settings.mNoise, { 0.0f, 1.0f } );
            DrawTerrainNumber( "terrain_noise_size", settings.mNoiseSize, { 0.5f, 500.0f }, "%.1f m" );
            return;
        }

        DrawTerrainNumber( "terrain_hydro_rain", settings.mRain, { 0.001f, 0.2f }, "%.3f m/s", "terrain_hydro_rain_help" );
        DrawTerrainNumber( "terrain_hydro_softness", settings.mSoftness, { 0.0f, 1.0f }, "%.2f", "terrain_hydro_softness_help" );
        DrawTerrainNumber( "terrain_erosion_depth", settings.mDepth, { 0.01f, 100.0f }, "%.2f m", "terrain_erosion_depth_help" );
    }

    auto TerrainBrushInspector::DrawToolSettings( EditorState &state ) -> void {
        auto &tool{ state.mTerrainTool };
        auto &settings{ tool.mSettings };
        const auto current{ tool.GetTool() };

        if ( !ImGui::CollapsingHeader( MKT_LOC( "terrain_tool_settings" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        if ( BeginTerrainTable( "##TerrainToolSettings" ) ) {
            if ( current != TerrainTool::eVisibility && !tool.PlacesMask() && current != TerrainTool::eCopy ) {
                DrawTerrainNumber( "terrain_brush_strength", tool.mBrush.mStrength, { 0.0f, 1.0f } );
            }

            switch ( current ) {
                case TerrainTool::eSculpt:
                    if ( tool.mBrush.mShape == TerrainBrushShape::eAlpha ) {
                        DrawTerrainRow( MKT_LOC( "terrain_stamp" ).c_str() );
                        imgui::widget::ToggleSwitch( "##TerrainStamp", tool.mIsStamping );
                        imgui::widget::TooltipText( MKT_LOC( "terrain_stamp_help" ) );
                    }

                    if ( tool.PlacesMask() ) {
                        DrawTerrainNumber( "terrain_stamp_height", settings.mStampHeight, { 0.01f, 2000.0f }, "%.1f m" );
                    }

                    break;

                case TerrainTool::eSmooth:
                    DrawTerrainNumber( "terrain_smooth_size", settings.mSmoothSize, { 0.1f, 50.0f }, "%.1f m", "terrain_smooth_size_help" );
                    break;

                case TerrainTool::eFlatten: {
                    static constexpr eastl::array<core::cstr, static_cast<usize>( renderer::TerrainFlattenMode::eCount )> kModes{
                        "terrain_flatten_both", "terrain_flatten_raise", "terrain_flatten_lower" };
                    auto mode{ static_cast<u32>( settings.mFlattenMode ) };

                    if ( DrawTerrainChoice( "terrain_flatten_mode", mode, kModes ) ) {
                        settings.mFlattenMode = static_cast<renderer::TerrainFlattenMode>( mode );
                    }

                    break;
                }

                case TerrainTool::eRamp:
                    DrawTerrainNumber( "terrain_ramp_width", settings.mRampWidth, { 0.1f, 500.0f }, "%.1f m" );
                    DrawTerrainNumber( "terrain_ramp_falloff", settings.mRampFalloff, { 0.0f, 500.0f }, "%.1f m" );
                    break;

                case TerrainTool::eNoise:
                    DrawTerrainNumber( "terrain_noise_height", settings.mNoiseHeight, { 0.01f, 100.0f }, "%.2f m" );
                    DrawTerrainNumber( "terrain_noise_size", settings.mNoiseSize, { 0.5f, 500.0f }, "%.1f m" );
                    break;

                case TerrainTool::eErosion: DrawTerrainErosion( settings.mErosion, false ); break;
                case TerrainTool::eHydro: DrawTerrainErosion( settings.mHydro, false ); break;
                default: break;
            }

            ImGui::EndTable();
        }

        if ( ( current == TerrainTool::eErosion || current == TerrainTool::eHydro ) && ImGui::TreeNode( MKT_LOC( "terrain_advanced" ).c_str() ) ) {
            if ( BeginTerrainTable( "##TerrainToolDetails" ) ) {
                if ( current == TerrainTool::eErosion ) {
                    DrawTerrainErosion( settings.mErosion, true );
                }
                else {
                    DrawTerrainErosion( settings.mHydro, true );
                }

                ImGui::EndTable();
            }

            ImGui::TreePop();
        }

        if ( current == TerrainTool::eCopy ) {
            ImGui::BeginDisabled( !tool.mClip.mMask );

            if ( ImGui::Button( MKT_LOC( "terrain_copy_forget" ).c_str(), { -1.0f, 0.0f } ) ) {
                tool.mClip = {};
            }

            ImGui::EndDisabled();
        }

        static constexpr eastl::array<core::cstr, static_cast<usize>( TerrainTool::eCount )> kHelp{
            "terrain_help_sculpt", "terrain_help_smooth", "terrain_help_flatten", "terrain_help_ramp", "terrain_help_erosion",
            "terrain_help_hydro", "terrain_help_noise", "terrain_help_visibility", "terrain_help_copy", "terrain_help_paint" };
        ImGui::TextWrapped( "%s", MKT_LOC( tool.PlacesMask() && current == TerrainTool::eSculpt ? "terrain_help_stamp" : kHelp[static_cast<usize>( current )] ).c_str() );
    }

    auto TerrainBrushInspector::DrawBrush( EditorState &state ) -> void {
        auto &tool{ state.mTerrainTool };
        auto &brush{ tool.mBrush };
        const auto current{ tool.GetTool() };

        // A ramp has two points and a width, no brush.
        if ( current == TerrainTool::eRamp || !ImGui::CollapsingHeader( MKT_LOC( "terrain_brush_settings" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        const bool hasShape{ current != TerrainTool::eCopy };

        if ( hasShape && ImGui::BeginTable( "##TerrainShapes", static_cast<int>( TerrainBrushShape::eCount ), ImGuiTableFlags_SizingStretchSame ) ) {
            for ( u32 index{}; index < static_cast<u32>( TerrainBrushShape::eCount ); ++index ) {
                const auto shape{ static_cast<TerrainBrushShape>( index ) };
                ImGui::TableNextColumn();

                if ( DrawCaptionedButton( GetTerrainShapeOption( shape ), brush.mShape == shape ) ) {
                    brush.mShape = shape;
                }
            }

            ImGui::EndTable();
        }

        if ( BeginTerrainTable( "##TerrainBrushSettings" ) ) {
            DrawTerrainNumber( "terrain_brush_radius", brush.mRadius, { kSmallestTerrainBrush, kLargestTerrainBrush }, "%.1f m", "terrain_brush_radius_help" );

            if ( hasShape && brush.mShape != TerrainBrushShape::eAlpha ) {
                DrawTerrainNumber( "terrain_brush_falloff", brush.mFalloff, { 0.0f, 1.0f } );
                DrawTerrainRow( MKT_LOC( "terrain_falloff_shape" ).c_str() );
                const auto chosen{ GetTerrainFalloffOption( brush.mFalloffShape ) };

                if ( ImGui::BeginCombo( "##TerrainFalloff", MKT_LOC( chosen.mLabelKey ).c_str() ) ) {
                    for ( u32 index{}; index < static_cast<u32>( TerrainFalloff::eCount ); ++index ) {
                        const auto falloff{ static_cast<TerrainFalloff>( index ) };

                        if ( ImGui::Selectable( MKT_LOC( GetTerrainFalloffOption( falloff ).mLabelKey ).c_str(), falloff == brush.mFalloffShape ) ) {
                            brush.mFalloffShape = falloff;
                        }
                    }

                    ImGui::EndCombo();
                }
            }

            if ( hasShape && brush.mShape != TerrainBrushShape::eCircle ) {
                DrawTerrainNumber( "terrain_brush_rotation", brush.mRotation, { -180.0f, 180.0f }, "%.0f deg" );
            }

            if ( hasShape && brush.mShape == TerrainBrushShape::ePattern ) {
                DrawTerrainNumber( "terrain_brush_pattern_size", brush.mPatternSize, { 0.5f, 1000.0f }, "%.1f m" );
            }

            if ( hasShape && brush.mShape == TerrainBrushShape::eAlpha && !tool.PlacesMask() ) {
                DrawTerrainNumber( "terrain_brush_spacing", brush.mSpacing, { 0.05f, 4.0f }, "%.2f", "terrain_brush_spacing_help" );
                DrawTerrainRow( MKT_LOC( "terrain_brush_follow" ).c_str() );
                imgui::widget::ToggleSwitch( "##TerrainBrushFollow", brush.mFollowStroke );
                DrawTerrainNumber( "terrain_brush_turn_jitter", brush.mRotationJitter, { 0.0f, 1.0f } );
                DrawTerrainNumber( "terrain_brush_size_jitter", brush.mScaleJitter, { 0.0f, 0.9f } );
            }

            ImGui::EndTable();
        }

        if ( hasShape && brush.mShape != TerrainBrushShape::eCircle ) {
            DrawMasks( tool );
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "terrain_brush_help" ).c_str() );
    }

    auto TerrainBrushInspector::FindMasks( const std::filesystem::path &folder ) -> eastl::vector<Mask> {
        eastl::vector<Mask> masks{};
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ folder, error } ) {
            if ( entry.is_regular_file( error ) ) {
                masks.push_back( { .mFile = filesystem::Path{ entry.path() } } );
            }
        }

        eastl::sort( masks.begin(), masks.end(), []( const Mask &a, const Mask &b ) {
            return a.mFile.GetStem() < b.mFile.GetStem();
        } );

        return masks;
    }

    auto TerrainBrushInspector::ChooseMask( TerrainToolState &tool, const filesystem::Path &file ) -> void {
        mError.clear();

        try {
            tool.mBrush.mMask = renderer::LoadTerrainMask( file );
            tool.mMaskFile = file;
        } catch ( const std::exception &error ) {
            mError = error.what();
        }
    }

    auto TerrainBrushInspector::DrawMasks( TerrainToolState &tool ) -> void {
        if ( !mHasLooked ) {
            mHasLooked = true;
            mShapes = FindMasks( GetEditorPaths().mTerrain / kShapeFolder );
            mPatterns = FindMasks( GetEditorPaths().mTerrain / kPatternFolder );
        }

        auto &masks{ tool.mBrush.mShape == TerrainBrushShape::eAlpha ? mShapes : mPatterns };

        // The other shape's mask rarely fits this one.
        const auto has{ [&]( const eastl::vector<Mask> &list ) {
            return eastl::any_of( list.begin(), list.end(), [&]( const Mask &mask ) { return mask.mFile == tool.mMaskFile; } );
        } };

        if ( !masks.empty() && !has( masks ) && !has( mOwn ) ) {
            ChooseMask( tool, masks.front().mFile );
        }

        const f32 size{ ImGui::GetFontSize() * kMaskSize };
        const f32 spacing{ ImGui::GetStyle().ItemSpacing.x };
        const auto columns{ glm::max( 1u, static_cast<u32>( ( ImGui::GetContentRegionAvail().x + spacing ) / ( size + spacing ) ) ) };
        u32 count{};

        for ( auto *list: { &masks, &mOwn } ) {
            for ( auto &mask: *list ) {
                if ( !mask.mThumbnail.GetRef().GetID() ) {
                    mask.mThumbnail = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ mask.mFile } );
                }

                const auto loaded{ mask.mThumbnail.GetIfReady() };
                const auto texture{ loaded ? loaded->GetResource() : asset::AssetRegistryService::Get()->GetDummyTexture() };

                if ( count++ % columns != 0 ) {
                    ImGui::SameLine();
                }

                ImGui::PushID( static_cast<int>( count ) );

                if ( ImGui::InvisibleButton( "##Mask", { size, size } ) ) {
                    ChooseMask( tool, mask.mFile );
                }

                const auto minimum{ ImGui::GetItemRectMin() };
                const auto maximum{ ImGui::GetItemRectMax() };
                const bool isSelected{ mask.mFile == tool.mMaskFile };
                const f32 rounding{ ImGui::GetStyle().FrameRounding };
                auto *draw{ ImGui::GetWindowDrawList() };
                draw->AddImageRounded( imgui::ImGuiService::Get()->GetTextureID( texture ), minimum, maximum, { 0.0f, 0.0f }, { 1.0f, 1.0f }, IM_COL32_WHITE, rounding );

                if ( isSelected || ImGui::IsItemHovered() ) {
                    draw->AddRect( minimum, maximum, imgui::GetColorU32( imgui::ThemeColor::eGizmoActive, isSelected ? 1.0f : 0.5f ), rounding, 0, 2.0f );
                }

                const eastl::string name{ mask.mFile.GetStem() };
                imgui::widget::ItemTooltip( "%s", name.c_str() );
                imgui::SetCursorHandOnLastItemHovered();
                ImGui::PopID();
            }
        }

        filesystem::Path chosen{};

        if ( ImGui::Button( MKT_LOC( "terrain_mask_choose" ).c_str(), { -1.0f, 0.0f } ) ) {
            chosen = filesystem::OpenFileDialog( { { "Image", "png,jpg,jpeg,bmp,tga,hdr" } } );
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                chosen = filesystem::Path{ static_cast<const char *>( payload->Data ) };
            }

            ImGui::EndDragDropTarget();
        }

        if ( !chosen.IsEmpty() ) {
            ChooseMask( tool, chosen );

            if ( mError.empty() ) {
                mOwn.push_back( { .mFile = chosen } );
            }
        }

        if ( !mError.empty() ) {
            ImGui::TextWrapped( "%s", mError.c_str() );
        }
    }
}// namespace mikoto::editor
