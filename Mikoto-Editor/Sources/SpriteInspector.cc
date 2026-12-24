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


#include <sstream>
#include <string>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <fmt/format.h>

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/SpriteInspector.hh>

namespace mikoto::editor {

    static constexpr core::f32 kPixelsPerUnitSpeed{ 1.0f };
    static constexpr core::f32 kPivotSpeed{ 0.01f };
    static constexpr core::f32 kCellSizeSpeed{ 0.01f };
    static constexpr core::i32 kTextLines{ 6 };

    // A path field: the sheet ( .xml ) or image, absolute as the scene keeps it while loaded.
    static auto DrawSource( const char *label, filesystem::Path &source ) -> bool {
        std::string text{ source.GetC_Str() };

        if ( ImGui::InputText( PropertyLabel( label ).c_str(), &text, ImGuiInputTextFlags_EnterReturnsTrue ) ) {
            source = filesystem::Path{ text.c_str() };
            return true;
        }

        imgui::widget::ItemTooltip( MKT_LOC( "sprite_source_help" ).c_str() );
        return false;
    }

    static auto DrawFrameCombo( const char *label, eastl::string &frame, const scene::SpriteSheet *sheet ) -> bool {
        bool changed{};

        if ( ImGui::BeginCombo( PropertyLabel( label ).c_str(), frame.empty() ? MKT_LOC( "sprite_first_frame" ).c_str() : frame.c_str() ) ) {
            if ( sheet != nullptr ) {
                for ( const auto &entry: sheet->GetFrames() ) {
                    if ( ImGui::Selectable( entry.mName.c_str(), entry.mName == frame ) ) {
                        frame = entry.mName;
                        changed = true;
                    }
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    // Animations as lines: "name fps loop|once frame frame ...".
    static auto WriteAnimations( const eastl::vector<scene::SpriteAnimation> &animations ) -> std::string {
        std::string text{};

        for ( const auto &animation: animations ) {
            text += fmt::format( "{} {} {}", animation.mName.c_str(), animation.mFramesPerSecond, animation.mLooping ? "loop" : "once" );

            for ( const auto &frame: animation.mFrames ) {
                text += fmt::format( " {}", frame.c_str() );
            }

            text += '\n';
        }

        return text;
    }

    static auto ReadAnimations( const std::string &text ) -> eastl::vector<scene::SpriteAnimation> {
        eastl::vector<scene::SpriteAnimation> animations{};
        std::istringstream lines{ text };

        for ( std::string line; std::getline( lines, line ); ) {
            std::istringstream words{ line };
            std::string name{};
            std::string mode{};
            core::f32 fps{};

            if ( !( words >> name >> fps >> mode ) ) {
                continue;
            }

            scene::SpriteAnimation animation{ .mName = name.c_str(), .mFramesPerSecond = fps, .mLooping = mode != "once" };

            for ( std::string frame; words >> frame; ) {
                animation.mFrames.push_back( frame.c_str() );
            }

            animations.push_back( eastl::move( animation ) );
        }

        return animations;
    }

    // The legend as lines: "symbol frame solid|decor".
    static auto WriteLegend( const eastl::vector<scene::TileLegendEntry> &legend ) -> std::string {
        std::string text{};

        for ( const auto &entry: legend ) {
            text += fmt::format( "{} {} {}\n", entry.mSymbol, entry.mFrame.c_str(), entry.mSolid ? "solid" : "decor" );
        }

        return text;
    }

    static auto ReadLegend( const std::string &text ) -> eastl::vector<scene::TileLegendEntry> {
        eastl::vector<scene::TileLegendEntry> legend{};
        std::istringstream lines{ text };

        for ( std::string line; std::getline( lines, line ); ) {
            std::istringstream words{ line };
            std::string symbol{};
            std::string frame{};
            std::string solid{ "solid" };

            if ( words >> symbol >> frame ) {
                words >> solid;
                legend.push_back( { .mSymbol = symbol.front(), .mFrame = frame.c_str(), .mSolid = solid != "decor" } );
            }
        }

        return legend;
    }

    static auto MultilineHeight() -> ImVec2 {
        return { -1.0f, ImGui::GetTextLineHeight() * kTextLines + ImGui::GetStyle().FramePadding.y * 2.0f };
    }

    auto SpriteInspector::DrawSprite( scene::SpriteRendererComponent &sprite ) -> bool {
        bool changed{ DrawSource( MKT_LOC( "sprite_source" ).c_str(), sprite.mSource ) };
        const auto sheet{ sprite.mSource.IsEmpty() ? nullptr : scene::SpriteSheet::Load( sprite.mSource ) };

        if ( !sheet && !sprite.mSource.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "sprite_sheet_unreadable" ).c_str() );
        }

        changed |= DrawFrameCombo( MKT_LOC( "sprite_frame" ).c_str(), sprite.mFrame, sheet.get() );
        changed |= ImGui::ColorEdit4( PropertyLabel( MKT_LOC( "sprite_color" ) ).c_str(), &sprite.mColor.x );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "sprite_pixels_per_unit" ) ).c_str(), &sprite.mPixelsPerUnit, kPixelsPerUnitSpeed, 1.0f, 4096.0f );
        changed |= ImGui::DragFloat2( PropertyLabel( MKT_LOC( "sprite_pivot" ) ).c_str(), &sprite.mPivot.x, kPivotSpeed, 0.0f, 1.0f );
        changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "sprite_sorting_order" ) ).c_str(), &sprite.mSortingOrder );
        changed |= DrawSwitchProperty( MKT_LOC( "sprite_flip_x" ), sprite.mFlipX );
        changed |= DrawSwitchProperty( MKT_LOC( "sprite_flip_y" ), sprite.mFlipY );

        std::string defaultAnimation{ sprite.mDefaultAnimation.c_str() };

        if ( ImGui::InputText( PropertyLabel( MKT_LOC( "sprite_default_animation" ) ).c_str(), &defaultAnimation ) ) {
            sprite.mDefaultAnimation = defaultAnimation.c_str();
            changed = true;
        }

        ImGui::TextUnformatted( MKT_LOC( "sprite_animations" ).c_str() );
        imgui::widget::ItemTooltip( MKT_LOC( "sprite_animations_help" ).c_str() );
        auto animations{ WriteAnimations( sprite.mAnimations ) };

        if ( ImGui::InputTextMultiline( "##sprite_animations", &animations, MultilineHeight() ) ) {
            sprite.mAnimations = ReadAnimations( animations );
            changed = true;
        }

        return changed;
    }

    auto SpriteInspector::DrawTilemap( scene::TilemapComponent &tilemap ) -> bool {
        bool changed{ DrawSource( MKT_LOC( "sprite_source" ).c_str(), tilemap.mSource ) };

        if ( !tilemap.mSource.IsEmpty() && !scene::SpriteSheet::Load( tilemap.mSource ) ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "sprite_sheet_unreadable" ).c_str() );
        }

        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "tilemap_cell_size" ) ).c_str(), &tilemap.mCellSize, kCellSizeSpeed, 0.01f, 100.0f );
        changed |= ImGui::ColorEdit4( PropertyLabel( MKT_LOC( "sprite_color" ) ).c_str(), &tilemap.mColor.x );
        changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "sprite_sorting_order" ) ).c_str(), &tilemap.mSortingOrder );

        ImGui::TextUnformatted( MKT_LOC( "tilemap_legend" ).c_str() );
        imgui::widget::ItemTooltip( MKT_LOC( "tilemap_legend_help" ).c_str() );
        auto legend{ WriteLegend( tilemap.mLegend ) };

        if ( ImGui::InputTextMultiline( "##tilemap_legend", &legend, MultilineHeight() ) ) {
            tilemap.mLegend = ReadLegend( legend );
            changed = true;
        }

        ImGui::TextUnformatted( MKT_LOC( "tilemap_rows" ).c_str() );
        imgui::widget::ItemTooltip( MKT_LOC( "tilemap_rows_help" ).c_str() );
        std::string rows{};

        for ( const auto &row: tilemap.mRows ) {
            rows += row.c_str();
            rows += '\n';
        }

        if ( ImGui::InputTextMultiline( "##tilemap_rows", &rows, MultilineHeight(), ImGuiInputTextFlags_AllowTabInput ) ) {
            tilemap.mRows.clear();
            std::istringstream lines{ rows };

            for ( std::string line; std::getline( lines, line ); ) {
                tilemap.mRows.push_back( line.c_str() );
            }

            changed = true;
        }

        // Cell size and solid flags shape the tile map's collider too.
        if ( changed ) {
            tilemap.MarkChanged();
        }

        return changed;
    }

}// namespace mikoto::editor
