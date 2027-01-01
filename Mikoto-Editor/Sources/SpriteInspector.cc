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
#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <imgui_stdlib.h>

#include <fmt/format.h>

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SpriteInspector.hh>

namespace mikoto::editor {

    static constexpr core::f32 kPixelsPerUnitSpeed{ 1.0f };
    static constexpr core::f32 kPivotSpeed{ 0.01f };
    static constexpr core::f32 kCellSizeSpeed{ 0.01f };
    static constexpr core::f32 kCasterHeightSpeed{ 0.05f };
    static constexpr core::f32 kMostCasterHeight{ 1000.0f };
    static constexpr core::i32 kTextLines{ 6 };

    // Pictures whose pixels can be read one by one.
    static constexpr eastl::array<eastl::string_view, 6> kCuttable{ "png", "bmp", "tga", "jpg", "jpeg", "sprites" };

    auto CanCutIntoSprites( const filesystem::Path &file ) -> bool {
        return eastl::any_of( kCuttable.begin(), kCuttable.end(), [&file]( const eastl::string_view extension ) { return file.IsExtension( extension ); } );
    }

    // A path field: the sheet or image, absolute as the scene keeps it while loaded.
    static auto DrawSource( const char *label, filesystem::Path &source ) -> bool {
        std::string text{ source.GetC_Str() };

        bool hasChanged{ ImGui::InputText( PropertyLabel( label ).c_str(), &text, ImGuiInputTextFlags_EnterReturnsTrue ) };
        imgui::widget::ItemTooltip( MKT_LOC( "sprite_source_help" ).c_str() );

        if ( ImGui::BeginDragDropTarget() ) {
            for ( const auto type: { "CONTENT_BROWSER_TEXT_IMAGE", kSpriteSheetDragPayload } ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( type ) }; payload && payload->DataSize > 1 ) {
                    text = static_cast<core::cstr>( payload->Data );
                    hasChanged = true;
                }
            }

            ImGui::EndDragDropTarget();
        }

        if ( hasChanged ) {
            source = filesystem::Path{ text.c_str() };
        }

        return hasChanged;
    }

    // Opens the picture to cut it, or the sheet to change it.
    static auto DrawCutButton( EditorState &state, const core::u64 actor, const filesystem::Path &source ) -> void {
        if ( source.IsEmpty() || !CanCutIntoSprites( source ) ) {
            return;
        }

        const bool isSheet{ scene::SpriteSheet::IsSheetFile( source ) };

        if ( ImGui::Button( MKT_LOC( isSheet ? "sprites_edit" : "sprites_cut" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            state.mOpen.mSpriteSheet.Request( { .mPath = source, .mActor = actor } );
        }
    }

    // As the sheet says at first, or its own.
    static auto DrawLook( eastl::optional<scene::SpriteLook> &look ) -> bool {
        const eastl::array<core::cstr, 3> names{
            MKT_LOC( "sprite_look_sheet" ).c_str(),
            MKT_LOC( "sprite_look_smooth" ).c_str(),
            MKT_LOC( "sprite_look_pixels" ).c_str(),
        };
        const auto picked{ look ? static_cast<core::usize>( *look ) + 1 : 0 };
        bool hasChanged{};

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "sprite_look" ) ).c_str(), names[picked] ) ) {
            for ( core::usize index{}; index < names.size(); ++index ) {
                if ( ImGui::Selectable( names[index], index == picked ) && index != picked ) {
                    look = index > 0 ? eastl::optional<scene::SpriteLook>{ static_cast<scene::SpriteLook>( index - 1 ) } : eastl::nullopt;
                    hasChanged = true;
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( MKT_LOC( "sprite_look_help" ).c_str() );
        return hasChanged;
    }

    static auto DrawLit( bool &isLit ) -> bool {
        const bool hasChanged{ DrawSwitchProperty( MKT_LOC( "sprite_lit" ), isLit ) };
        imgui::widget::ItemTooltip( MKT_LOC( "sprite_lit_help" ).c_str() );
        return hasChanged;
    }

    // What plays when the game starts: one of its own animations, or of the sheet's.
    static auto DrawDefaultAnimation( scene::SpriteRendererComponent &sprite, const scene::SpriteSheet *sheet ) -> bool {
        const auto &none{ MKT_LOC( "sprite_no_animation" ) };
        bool hasChanged{};

        if ( !ImGui::BeginCombo( PropertyLabel( MKT_LOC( "sprite_default_animation" ) ).c_str(), sprite.mDefaultAnimation.empty() ? none.c_str() : sprite.mDefaultAnimation.c_str() ) ) {
            return false;
        }

        const auto draw{ [&]( const eastl::string &name, const core::cstr shown ) {
            if ( ImGui::Selectable( shown, name == sprite.mDefaultAnimation ) ) {
                sprite.mDefaultAnimation = name;
                hasChanged = true;
            }
        } };
        draw( {}, none.c_str() );

        for ( const auto &animation: sprite.mAnimations ) {
            draw( animation.mName, animation.mName.c_str() );
        }

        for ( const auto &animation: sheet ? sheet->GetAnimations() : eastl::span<const scene::SpriteAnimation>{} ) {
            const bool isHidden{ eastl::any_of( sprite.mAnimations.begin(), sprite.mAnimations.end(), [&]( const scene::SpriteAnimation &own ) { return own.mName == animation.mName; } ) };

            if ( !isHidden ) {
                draw( animation.mName, animation.mName.c_str() );
            }
        }

        ImGui::EndCombo();
        return hasChanged;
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

    // The text has neither times nor events, so an animation whose frames stay keeps its own. @param known As they were.
    static auto ReadAnimations( const std::string &text, const eastl::vector<scene::SpriteAnimation> &known ) -> eastl::vector<scene::SpriteAnimation> {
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

            const auto before{ eastl::find_if( known.begin(), known.end(), [&animation]( const scene::SpriteAnimation &entry ) { return entry.mFrames == animation.mFrames; } ) };

            if ( before != known.end() ) {
                animation.mSeconds = before->mSeconds;
                animation.mEvents = before->mEvents;
            }

            animations.push_back( eastl::move( animation ) );
        }

        return animations;
    }

    // The legend as lines: "symbol frame solid|decor".
    static auto WriteLegend( const eastl::vector<scene::TileLegendEntry> &legend ) -> std::string {
        std::string text{};

        for ( const auto &entry: legend ) {
            text += fmt::format( "{} {} {}\n", scene::WriteTileSymbols( { &entry.mSymbol, 1 } ).c_str(), entry.mFrame.c_str(), entry.mSolid ? "solid" : "decor" );
        }

        return text;
    }

    // The text only has a tile's first frame, so edges, mixes and what moves stay as they were. @param known As they were.
    static auto ReadLegend( const std::string &text, const eastl::vector<scene::TileLegendEntry> &known ) -> eastl::vector<scene::TileLegendEntry> {
        eastl::vector<scene::TileLegendEntry> legend{};
        std::istringstream lines{ text };

        for ( std::string line; std::getline( lines, line ); ) {
            std::istringstream words{ line };
            std::string symbol{};
            std::string frame{};
            std::string solid{ "solid" };

            if ( words >> symbol >> frame ) {
                words >> solid;
                scene::TileLegendEntry tile{ .mSymbol = scene::ReadTileSymbols( symbol.c_str() ).front(), .mFrame = frame.c_str() };
                const auto before{ eastl::find_if( known.begin(), known.end(), [&tile]( const scene::TileLegendEntry &entry ) { return entry.mSymbol == tile.mSymbol && entry.mFrame == tile.mFrame; } ) };
                tile = before != known.end() ? *before : tile;
                tile.mSolid = solid != "decor";
                legend.push_back( eastl::move( tile ) );
            }
        }

        return legend;
    }

    static auto MultilineHeight() -> ImVec2 {
        return { -1.0f, ImGui::GetTextLineHeight() * kTextLines + ImGui::GetStyle().FramePadding.y * 2.0f };
    }

    auto SpriteInspector::DrawSprite( EditorState &state, const core::u64 actor, scene::SpriteRendererComponent &sprite ) -> bool {
        bool changed{ DrawSource( MKT_LOC( "sprite_source" ).c_str(), sprite.mSource ) };
        const auto sheet{ sprite.mSource.IsEmpty() ? nullptr : scene::SpriteSheet::Load( sprite.mSource ) };

        if ( !sheet && !sprite.mSource.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "sprite_sheet_unreadable" ).c_str() );
        }

        DrawCutButton( state, actor, sprite.mSource );
        changed |= DrawFrameCombo( MKT_LOC( "sprite_frame" ).c_str(), sprite.mFrame, sheet.get() );
        changed |= ImGui::ColorEdit4( PropertyLabel( MKT_LOC( "sprite_color" ) ).c_str(), &sprite.mColor.x );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "sprite_pixels_per_unit" ) ).c_str(), &sprite.mPixelsPerUnit, kPixelsPerUnitSpeed, 1.0f, 4096.0f );
        changed |= ImGui::DragFloat2( PropertyLabel( MKT_LOC( "sprite_pivot" ) ).c_str(), &sprite.mPivot.x, kPivotSpeed, 0.0f, 1.0f );
        changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "sprite_sorting_order" ) ).c_str(), &sprite.mSortingOrder );
        changed |= DrawSwitchProperty( MKT_LOC( "sprite_flip_x" ), sprite.mFlipX );
        changed |= DrawSwitchProperty( MKT_LOC( "sprite_flip_y" ), sprite.mFlipY );
        changed |= DrawLook( sprite.mLook );
        changed |= DrawLit( sprite.mIsLit );
        changed |= ImGui::ColorEdit4( PropertyLabel( MKT_LOC( "sprite_flash" ) ).c_str(), &sprite.mFlash.x );
        imgui::widget::ItemTooltip( MKT_LOC( "sprite_flash_help" ).c_str() );
        changed |= DrawDefaultAnimation( sprite, sheet.get() );

        ImGui::TextUnformatted( MKT_LOC( "sprite_animations" ).c_str() );
        imgui::widget::ItemTooltip( MKT_LOC( "sprite_animations_help" ).c_str() );
        auto animations{ WriteAnimations( sprite.mAnimations ) };

        if ( ImGui::InputTextMultiline( "##sprite_animations", &animations, MultilineHeight() ) ) {
            sprite.mAnimations = ReadAnimations( animations, sprite.mAnimations );
            changed = true;
        }

        return changed;
    }

    auto SpriteInspector::DrawTilemap( EditorState &state, scene::TilemapComponent &tilemap ) -> bool {
        bool changed{ DrawSource( MKT_LOC( "sprite_source" ).c_str(), tilemap.mSource ) };

        if ( !tilemap.mSource.IsEmpty() && !scene::SpriteSheet::Load( tilemap.mSource ) ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "sprite_sheet_unreadable" ).c_str() );
        }

        DrawCutButton( state, 0, tilemap.mSource );
        changed |= DrawLook( tilemap.mLook );
        changed |= DrawLit( tilemap.mIsLit );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "tilemap_cell_size" ) ).c_str(), &tilemap.mCellSize, kCellSizeSpeed, 0.01f, 100.0f );
        changed |= ImGui::ColorEdit4( PropertyLabel( MKT_LOC( "sprite_color" ) ).c_str(), &tilemap.mColor.x );
        changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "sprite_sorting_order" ) ).c_str(), &tilemap.mSortingOrder );

        ImGui::TextUnformatted( MKT_LOC( "tilemap_legend" ).c_str() );
        imgui::widget::ItemTooltip( MKT_LOC( "tilemap_legend_help" ).c_str() );
        auto legend{ WriteLegend( tilemap.mLegend ) };

        if ( ImGui::InputTextMultiline( "##tilemap_legend", &legend, MultilineHeight() ) ) {
            tilemap.mLegend = ReadLegend( legend, tilemap.mLegend );
            changed = true;
        }

        ImGui::TextUnformatted( MKT_LOC( "tilemap_rows" ).c_str() );
        imgui::widget::ItemTooltip( MKT_LOC( "tilemap_rows_help" ).c_str() );
        std::string rows{};

        for ( const auto &row: tilemap.mRows ) {
            rows += scene::WriteTileSymbols( row ).c_str();
            rows += '\n';
        }

        if ( ImGui::InputTextMultiline( "##tilemap_rows", &rows, MultilineHeight(), ImGuiInputTextFlags_AllowTabInput ) ) {
            tilemap.mRows.clear();
            std::istringstream lines{ rows };

            for ( std::string line; std::getline( lines, line ); ) {
                tilemap.mRows.push_back( scene::ReadTileSymbols( line.c_str() ) );
            }

            changed = true;
        }

        // Cell size and solid flags shape the tile map's collider too.
        if ( changed ) {
            tilemap.MarkChanged();
        }

        return changed;
    }

    auto SpriteInspector::DrawShadowCaster( scene::ShadowCaster2DComponent &caster ) -> bool {
        const bool changed{ ImGui::DragFloat( PropertyLabel( MKT_LOC( "shadow_caster_height" ) ).c_str(), &caster.mHeight, kCasterHeightSpeed, 0.0f, kMostCasterHeight, "%.2f m", ImGuiSliderFlags_AlwaysClamp ) };
        imgui::widget::ItemTooltip( MKT_LOC( "shadow_caster_height_help" ).c_str() );
        return changed;
    }

}// namespace mikoto::editor
