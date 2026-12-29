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

#include <cctype>
#include <string_view>

#include <EASTL/array.h>
#include <EASTL/vector.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/ChoiceCards.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ThemeEditor.hh>

namespace mikoto::editor {

    static constexpr ImGuiColorEditFlags kColorFlags{ ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_NoInputs };

    // Sizes change by this much per pixel dragged.
    static constexpr float kSizeDragSpeed{ 0.05f };

    static constexpr ImVec2 kWindowSize{ 460.0f, 620.0f };

    // =================================================
    // Rows
    // =================================================

    // "FrameBgHovered" as "Frame Bg Hovered".
    static auto SpellOut( const std::string_view name ) -> eastl::string {
        eastl::string text{};

        for ( core::usize index{}; index < name.size(); ++index ) {
            const auto isUpper = [&]( const core::usize at ) { return std::isupper( static_cast<unsigned char>( name[at] ) ) != 0; };

            if ( index > 0 && isUpper( index ) && !isUpper( index - 1 ) ) {
                text += ' ';
            }

            text += name[index];
        }

        return text;
    }

    static auto IsSameColor( const ImVec4 &left, const ImVec4 &right ) -> bool {
        return left.x == right.x && left.y == right.y && left.z == right.z && left.w == right.w;
    }

    // One colour, with a button that takes it back to the saved one while they differ.
    static auto DrawColor( const core::cstr name, const eastl::string &label, ImVec4 &color, const ImVec4 &saved ) -> bool {
        ImGui::PushID( name );
        const auto size{ ImGui::GetFrameHeight() };
        bool changed{ ImGui::ColorEdit4( PropertyLabel( label, size + ImGui::GetStyle().ItemSpacing.x ).c_str(), &color.x, kColorFlags ) };

        if ( !IsSameColor( color, saved ) ) {
            ImGui::SameLine( ImGui::GetContentRegionMax().x - size );

            if ( imgui::widget::IconButton( "Reset", ICON_MD_UNDO, { size, size } ) ) {
                color = saved;
                changed = true;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "theme_reset_color" ).c_str() );
        }

        ImGui::PopID();
        return changed;
    }

    // =================================================
    // The editor
    // =================================================

    ThemeEditor::ThemeEditor( const filesystem::Path &userDirectory )
        : mLibrary{ userDirectory } {
    }

    auto ThemeEditor::Save( const core::usize index ) -> void {
        try {
            mStatus.clear();
            mLibrary.Save( index );
        } catch ( const std::exception &error ) {
            mStatus = error.what();
        }
    }

    auto ThemeEditor::Resolve( const eastl::string_view name ) const -> const imgui::Theme & {
        return mLibrary.Resolve( name );
    }

    // A small editor in the theme's colors: a list with a picked row, and a panel with two fields and a mark in the accent.
    static auto DrawThemePicture( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum, const imgui::Theme &theme ) -> void {
        static constexpr float kListShare{ 0.36f };

        const auto getColor{ [&]( const ImGuiCol color ) { return ImGui::GetColorU32( theme.mStyle.Colors[color] ); } };
        const auto unit{ ( maximum.y - minimum.y ) * 0.1f };
        const auto split{ std::lerp( minimum.x, maximum.x, kListShare ) };
        const auto rounding{ unit * 0.6f };
        const auto window{ getColor( ImGuiCol_WindowBg ) };
        draw.AddRectFilled( minimum, maximum, getColor( ImGuiCol_TitleBg ), rounding );
        draw.AddRectFilled( { minimum.x + unit, minimum.y + unit }, { split, maximum.y }, window, rounding, ImDrawFlags_RoundCornersTop );
        draw.AddRectFilled( { split + unit * 0.7f, minimum.y + unit }, { maximum.x - unit, maximum.y }, window, rounding, ImDrawFlags_RoundCornersTop );

        const auto drawBar{ [&]( const float left, const float right, const float row, const float height, const ImU32 color ) {
            const auto top{ minimum.y + unit * row };
            draw.AddRectFilled( { left, top }, { right, top + unit * height }, color, rounding * 0.5f );
        } };

        // The list.
        const auto text{ getColor( ImGuiCol_Text ) };
        const auto listStart{ minimum.x + unit * 2.0f };
        const auto listWidth{ split - unit - listStart };
        drawBar( listStart, listStart + listWidth * 0.8f, 2.2f, 0.8f, text );
        drawBar( minimum.x + unit * 1.5f, split - unit * 0.5f, 3.8f, 1.6f, getColor( ImGuiCol_Header ) );
        drawBar( listStart, listStart + listWidth * 0.6f, 4.2f, 0.8f, text );
        drawBar( listStart, listStart + listWidth * 0.9f, 6.2f, 0.8f, text );

        // The panel.
        const auto panelStart{ split + unit * 1.7f };
        const auto panelEnd{ maximum.x - unit * 2.0f };
        drawBar( panelStart, panelEnd, 2.2f, 1.6f, getColor( ImGuiCol_FrameBg ) );
        drawBar( panelStart, panelEnd, 4.6f, 1.6f, getColor( ImGuiCol_FrameBg ) );
        drawBar( panelStart, std::lerp( panelStart, panelEnd, 0.45f ), 7.0f, 1.6f, ImGui::GetColorU32( theme.mColors[static_cast<core::usize>( imgui::ThemeColor::eAccent )] ) );
    }

    auto ThemeEditor::DrawSelector( eastl::string &active ) -> bool {
        MKT_BEGIN_PROFILER();

        // In font sizes.
        static constexpr float kCardWidth{ 13.0f };

        const auto &entries{ mLibrary.GetEntries() };
        auto index{ mLibrary.Find( active ).value_or( 0 ) };
        eastl::vector<ChoiceCard> cards{};
        cards.reserve( entries.size() );

        for ( const auto &entry: entries ) {
            cards.push_back( {
                .mName = entry.mTheme.mName.c_str(),
                .mPicture = [&entry]( ImDrawList &draw, const ImVec2 &minimum, const ImVec2 &maximum ) { DrawThemePicture( draw, minimum, maximum, entry.mTheme ); },
            } );
        }

        const auto columns{ glm::max( static_cast<core::u32>( ImGui::GetContentRegionAvail().x / ( ImGui::GetFontSize() * kCardWidth ) ), 1u ) };
        const ChoiceCardLayout layout{
            .mPictureSize = 5.6f,
            .mColumns = columns,
        };
        bool changed{};

        if ( DrawChoiceCards( "Themes", cards, layout, index ) ) {
            active = entries[index].mTheme.mName;
            mStatus.clear();
            changed = true;
        }

        return DrawActions( index, active ) || changed;
    }

    auto ThemeEditor::DrawWindow( eastl::string &active ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mIsOpen ) {
            return false;
        }

        bool hasChanged{};
        ImGui::SetNextWindowSize( kWindowSize, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( imgui::widget::LocalizedLabel( "theme_editor_title" ).c_str(), &mIsOpen, ImGuiWindowFlags_NoDocking ) ) {
            auto index{ mLibrary.Find( active ).value_or( 0 ) };

            if ( mLibrary.GetEntries()[index].mBuiltIn ) {
                ImGui::TextWrapped( MKT_LOC( "theme_built_in" ).c_str(), mLibrary.GetEntries()[index].mTheme.mName.c_str() );
            }
            else {
                hasChanged |= DrawName( index, active );
            }

            ( void )imgui::widget::SearchFilter( "##ThemeSearch", mFilter, MKT_LOC( "theme_search" ), -1.0f );

            auto theme{ mLibrary.GetEntries()[index].mTheme };
            const auto saved{ mLibrary.GetEntries()[index].mSaved };
            bool edited{};

            enum class Part : core::usize {
                eEditorColors,
                eInterfaceColors,
                eSizes,
            };

            const eastl::array parts{ MKT_LOC( "theme_editor_colors" ).c_str(), MKT_LOC( "theme_interface_colors" ).c_str(), MKT_LOC( "theme_sizes" ).c_str() };
            const auto part{ imgui::widget::TabStrip( "ThemeParts", parts ) };

            // The rows scroll; the buttons under them stay.
            const auto footer{ -ImGui::GetFrameHeightWithSpacing() - ImGui::GetTextLineHeightWithSpacing() };

            if ( ImGui::BeginChild( parts[part], { 0.0f, footer } ) ) {
                switch ( static_cast<Part>( part ) ) {
                    case Part::eEditorColors:
                        edited = DrawEditorColors( theme, saved );
                        break;

                    case Part::eInterfaceColors:
                        edited = DrawInterfaceColors( theme, saved );
                        break;

                    case Part::eSizes:
                        edited = DrawSizes( theme );
                        break;
                }
            }

            ImGui::EndChild();

            if ( edited ) {
                // The themes that ship with the editor stay as they are: the change goes to a copy, whose file has the
                // colors that Revert goes back to.
                if ( mLibrary.GetEntries()[index].mBuiltIn ) {
                    index = mLibrary.Duplicate( index );
                    Save( index );
                    active = mLibrary.GetEntries()[index].mTheme.mName;
                }

                mLibrary.Edit( index, theme );
                hasChanged = true;
            }

            ImGui::BeginDisabled( !mLibrary.GetEntries()[index].mUnsaved );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "theme_save" ).c_str() ) ) {
                Save( index );
            }

            ImGui::SameLine();

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "theme_revert" ).c_str() ) ) {
                mLibrary.Revert( index );
                hasChanged = true;
            }

            ImGui::EndDisabled();
            const auto unsaved{ mLibrary.GetEntries()[index].mUnsaved ? MKT_LOC( "preferences_unsaved_changes" ) : eastl::string{} };
            ImGui::TextDisabled( "%s", mStatus.empty() ? unsaved.c_str() : mStatus.c_str() );
        }

        ImGui::End();
        return hasChanged;
    }

    auto ThemeEditor::DrawActions( const core::usize index, eastl::string &active ) -> bool {
        bool changed{};

        const auto choose = [&]( const core::usize entry ) {
            active = mLibrary.GetEntries()[entry].mTheme.mName;
            changed = true;
        };

        // Dialogs and files can fail; the status line says why.
        const auto action = [&]( const core::cstr key, auto &&run ) {
            if ( !ImGui::Button( imgui::widget::LocalizedLabel( key ).c_str() ) ) {
                return;
            }

            try {
                mStatus.clear();
                run();
            } catch ( const std::exception &error ) {
                mStatus = error.what();
            }
        };

        action( "theme_edit", [&] { mIsOpen = true; } );
        ImGui::SameLine();
        action( "theme_duplicate", [&] {
            const auto copy{ mLibrary.Duplicate( index ) };
            choose( copy );
            mLibrary.Save( copy );
        } );
        ImGui::SameLine();
        action( "theme_import", [&] {
            if ( const auto file{ filesystem::OpenFileDialog( { { "Mikoto theme", "mkttheme" } } ) }; !file.IsEmpty() ) {
                choose( mLibrary.Import( file ) );
            }
        } );
        ImGui::SameLine();
        action( "theme_export", [&] {
            const auto name{ string::Format( "{}.mkttheme", mLibrary.GetEntries()[index].mTheme.mName ) };

            if ( const auto file{ filesystem::SaveFileDialog( name, { { "Mikoto theme", "mkttheme" } } ) }; !file.IsEmpty() ) {
                mLibrary.Export( index, file );
            }
        } );

        if ( !mLibrary.GetEntries()[index].mBuiltIn && !changed ) {
            ImGui::SameLine();
            action( "theme_delete", [&] {
                mLibrary.Remove( index );
                choose( 0 );
            } );
        }

        if ( !mStatus.empty() ) {
            ImGui::TextWrapped( "%s", mStatus.c_str() );
        }

        return changed;
    }

    auto ThemeEditor::DrawName( const core::usize index, eastl::string &active ) -> bool {
        ( void )PropertyLabel( MKT_LOC( "theme_name" ) );
        ( void )imgui::widget::InputText( mName, ImGuiInputTextFlags_None );
        const bool isTyping{ ImGui::IsItemActive() };
        const bool isDone{ ImGui::IsItemDeactivatedAfterEdit() };

        if ( isDone && mLibrary.Rename( index, mName ) ) {
            active = mName;
            return true;
        }

        if ( !isTyping ) {
            mName = mLibrary.GetEntries()[index].mTheme.mName;
        }

        return false;
    }

    auto ThemeEditor::DrawEditorColors( imgui::Theme &theme, const imgui::Theme &saved ) const -> bool {
        bool changed{};
        std::string_view group{};

        for ( core::usize index{}; index < imgui::kThemeColorCount; ++index ) {
            const auto color{ static_cast<imgui::ThemeColor>( index ) };
            const auto *name{ imgui::GetThemeColorName( color ) };
            const auto label{ SpellOut( name ) };

            if ( !mFilter.PassFilter( label.c_str() ) ) {
                continue;
            }

            if ( const std::string_view heading{ imgui::GetThemeColorGroup( color ) }; heading != group ) {
                group = heading;
                ImGui::SeparatorText( heading.data() );
            }

            changed |= DrawColor( name, label, theme.mColors[index], saved.mColors[index] );
        }

        return changed;
    }

    auto ThemeEditor::DrawInterfaceColors( imgui::Theme &theme, const imgui::Theme &saved ) const -> bool {
        bool changed{};

        for ( int color{}; color < ImGuiCol_COUNT; ++color ) {
            const auto *name{ ImGui::GetStyleColorName( color ) };

            if ( const auto label{ SpellOut( name ) }; mFilter.PassFilter( label.c_str() ) ) {
                changed |= DrawColor( name, label, theme.mStyle.Colors[color], saved.mStyle.Colors[color] );
            }
        }

        return changed;
    }

    auto ThemeEditor::DrawSizes( imgui::Theme &theme ) const -> bool {
        bool changed{};

        for ( const auto &size: imgui::GetThemeSizes() ) {
            const auto label{ SpellOut( size.mName ) };

            if ( !mFilter.PassFilter( label.c_str() ) ) {
                continue;
            }

            changed |= size.mPair ? ImGui::DragFloat2( PropertyLabel( label ).c_str(), &( theme.mStyle.*size.mPair ).x, kSizeDragSpeed, 0.0f, size.mMaximum, "%.1f", ImGuiSliderFlags_AlwaysClamp )
                                  : ImGui::DragFloat( PropertyLabel( label ).c_str(), &( theme.mStyle.*size.mValue ), kSizeDragSpeed, 0.0f, size.mMaximum, "%.1f", ImGuiSliderFlags_AlwaysClamp );
        }

        return changed;
    }

}// namespace mikoto::editor
