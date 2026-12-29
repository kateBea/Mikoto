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


#include <cmath>
#include <cstring>

#include <EASTL/fixed_vector.h>

#include <imgui.h>

#include <Core/Profiler.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/SettingsForm.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr f32 kNameShare{ 2.0f };
    static constexpr f32 kValueShare{ 3.0f };
    static constexpr f32 kRowPadding{ 0.2f }; /**< above and below a row, in font sizes */

    SettingsForm::Enabled::Enabled( SettingsForm &form, const bool isEnabled ) : mForm{ form }, mWasEnabled{ form.mIsEnabled } {
        mForm.mIsEnabled = mWasEnabled && isEnabled;
    }

    SettingsForm::Enabled::~Enabled() {
        mForm.mIsEnabled = mWasEnabled;
    }

    SettingsForm::SettingsForm( const ImGuiTextFilter *search ) : mSearch{ search } {
    }

    SettingsForm::SettingsForm( const SettingsFormMode mode ) : mMode{ mode } {
    }

    SettingsForm::~SettingsForm() {
        CloseTable();

        if ( mPage && IsDrawing() ) {
            ImGui::PopID();
        }
    }

    auto SettingsForm::IsSearching() const -> bool {
        return mSearch && mSearch->IsActive();
    }

    auto SettingsForm::IsDrawing() const -> bool {
        return mMode == SettingsFormMode::eDraw;
    }

    auto SettingsForm::HasCustomValues() const -> bool {
        return mHasCustomValues;
    }

    auto SettingsForm::LeaveOutAdvanced() -> void {
        mLeavesOutAdvanced = true;
    }

    auto SettingsForm::HasChanged() const -> bool {
        return mHasChanged;
    }

    auto SettingsForm::MarkChanged() -> void {
        mHasChanged = true;
    }

    auto SettingsForm::HasRows() const -> bool {
        return mHasRows;
    }

    auto SettingsForm::Matches( const eastl::string &name ) const -> bool {
        return mPageMatches || mHeadingMatches || mSearch->PassFilter( name.c_str() );
    }

    auto SettingsForm::BeginPage( const cstr nameKey, const bool showsName ) -> void {
        CloseTable();

        if ( IsDrawing() ) {
            if ( mPage ) {
                ImGui::PopID();
            }

            ImGui::PushID( nameKey );
        }

        mPage = nameKey;
        mPendingPage = showsName ? nameKey : nullptr;
        mPendingHeading = nullptr;
        mHeadingMatches = false;
        mIsHidden = false;

        if ( IsSearching() ) {
            mPendingPage = nameKey;
            mPageMatches = mSearch->PassFilter( MKT_LOC( nameKey ).c_str() );
        }
    }

    auto SettingsForm::Heading( const cstr nameKey ) -> void {
        mPendingHeading = nameKey;
        mHeadingMatches = IsSearching() && mSearch->PassFilter( MKT_LOC( nameKey ).c_str() );
    }

    auto SettingsForm::BeginAdvanced() -> void {
        mPendingHeading = nullptr;
        mHeadingMatches = false;

        if ( mLeavesOutAdvanced ) {
            mIsHidden = true;
            return;
        }

        if ( IsSearching() || !IsDrawing() ) {
            return;
        }

        CloseTable();
        mIsHidden = !imgui::widget::Section( "settings_advanced" );
    }

    // =================================================
    // Table

    auto SettingsForm::OpenTable() -> void {
        if ( mIsTableOpen ) {
            return;
        }

        // The same columns everywhere, so every piece of a page lines up.
        if ( !ImGui::BeginTable( "##Settings", 3, ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        ImGui::TableSetupColumn( "##Name", ImGuiTableColumnFlags_WidthStretch, kNameShare );
        ImGui::TableSetupColumn( "##Value", ImGuiTableColumnFlags_WidthStretch, kValueShare );
        ImGui::TableSetupColumn( "##Reset", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() );
        mIsTableOpen = true;
    }

    auto SettingsForm::CloseTable() -> void {
        if ( mIsTableOpen ) {
            ImGui::EndTable();
            mIsTableOpen = false;
        }
    }

    auto SettingsForm::DrawTitles() -> void {
        if ( mPendingPage ) {
            CloseTable();
            ImGui::SeparatorText( MKT_LOC( mPendingPage ).c_str() );
            mPendingPage = nullptr;
        }

        if ( mPendingHeading ) {
            CloseTable();
            ImGui::Spacing();
            imgui::widget::StrongText( MKT_LOC( mPendingHeading ).c_str() );
            ImGui::Separator();
            mPendingHeading = nullptr;
        }
    }

    // =================================================
    // Rows

    auto SettingsForm::BeginRow( const cstr key, const cstr helpKey ) -> bool {
        const auto &name{ MKT_LOC( key ) };

        if ( mIsHidden || ( IsSearching() && !Matches( name ) ) ) {
            return false;
        }

        DrawTitles();
        OpenTable();

        if ( !mIsTableOpen ) {
            return false;
        }

        mHasRows = true;
        mHelp = helpKey;

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetStyle().CellPadding.x, ImGui::GetFontSize() * kRowPadding } };
            ImGui::TableNextRow();
        }

        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::BeginDisabled( !mIsEnabled );
        ImGui::TextWrapped( "%s", name.c_str() );
        ImGui::EndDisabled();

        if ( mHelp ) {
            imgui::widget::TooltipText( MKT_LOC( mHelp ) );
        }

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -1.0f );
        ImGui::PushID( key );
        ImGui::BeginDisabled( !mIsEnabled );
        return true;
    }

    auto SettingsForm::EndRow( const bool isStandard ) -> bool {
        ImGui::EndDisabled();

        if ( mHelp ) {
            imgui::widget::TooltipText( MKT_LOC( mHelp ) );
        }

        ImGui::TableNextColumn();
        bool isReset{};

        if ( !isStandard && mIsEnabled ) {
            const auto size{ ImGui::GetFrameHeight() };
            ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
            isReset = imgui::widget::IconButton( "Reset", ICON_MD_REPLAY, { size, size } );
            ImGui::PopStyleColor();
            imgui::widget::TooltipText( MKT_LOC( "settings_reset" ) );
        }

        ImGui::PopID();
        return isReset;
    }

    auto SettingsForm::Switch( const cstr key, bool &value, const bool standard, const cstr helpKey ) -> bool {
        return Row( key, value == standard, helpKey, [&] { return imgui::widget::ToggleSwitch( "##Value", value ); }, [&] { value = standard; } );
    }

    auto SettingsForm::Switch( const cstr key, bool &value, const bool standard, const cstr helpKey, const bool isAvailable ) -> bool {
        const Enabled available{ *this, isAvailable };

        if ( isAvailable ) {
            return Switch( key, value, standard, helpKey );
        }

        bool shown{};
        ( void )Row( key, true, helpKey, [&] {
            ( void )imgui::widget::ToggleSwitch( "##Value", shown );
            return false;
        }, [] {} );
        return false;
    }

    auto SettingsForm::Slider( const cstr key, f32 &value, const f32 standard, const SettingRange &range, const cstr helpKey ) -> bool {
        return Row( key, value == standard, helpKey, [&] {
            return ImGui::SliderFloat( "##Value", &value, range.mMinimum, range.mMaximum, range.mFormat, range.mFlags );
        }, [&] { value = standard; } );
    }

    static auto DrawCount( int &value, const SettingCountRange &range ) -> bool {
        // As a float: ImGui makes the handle of whole numbers as wide as one step.
        auto edited{ as<f32>( value ) };
        const bool isEdited{ ImGui::SliderFloat( "##Value", &edited, as<f32>( range.mMinimum ), as<f32>( range.mMaximum ), range.mFormat, ImGuiSliderFlags_AlwaysClamp ) };
        value = as<int>( std::lround( edited ) );
        return isEdited;
    }

    auto SettingsForm::Count( const cstr key, u32 &value, const u32 standard, const SettingCountRange &range, const cstr helpKey ) -> bool {
        return Row( key, value == standard, helpKey, [&] {
            int edited{ as<int>( value ) };
            const bool isEdited{ DrawCount( edited, range ) };

            if ( isEdited ) {
                value = as<u32>( edited );
            }

            return isEdited;
        }, [&] { value = standard; } );
    }

    auto SettingsForm::CountOnRelease( const cstr key, u32 &value, const u32 standard, const SettingCountRange &range, const cstr helpKey ) -> bool {
        return Row( key, value == standard, helpKey, [&] {
            // ImGui keeps the number while the slider is held.
            auto *storage{ ImGui::GetStateStorage() };
            const auto heldKey{ ImGui::GetID( "Held" ) };
            const auto numberKey{ ImGui::GetID( "Number" ) };
            const bool wasHeld{ storage->GetBool( heldKey ) };
            int edited{ wasHeld ? storage->GetInt( numberKey ) : as<int>( value ) };
            const bool isEdited{ DrawCount( edited, range ) };

            if ( ImGui::IsItemActive() ) {
                storage->SetInt( numberKey, edited );
                storage->SetBool( heldKey, wasHeld || isEdited );
                return false;
            }

            storage->SetBool( heldKey, false );

            if ( ( !wasHeld && !isEdited ) || as<u32>( edited ) == value ) {
                return false;
            }

            value = as<u32>( edited );
            return true;
        }, [&] { value = standard; } );
    }

    auto SettingsForm::DrawList( usize &index, const cstr optionsKey ) -> bool {
        // The names follow each other, each with a zero at its end, and an empty one ends them.
        eastl::fixed_vector<cstr, 16> names{};

        for ( const auto *name{ MKT_LOC( optionsKey ).c_str() }; *name; name += std::strlen( name ) + 1 ) {
            names.push_back( name );
        }

        if ( !imgui::widget::BeginDropdown( "##Value", index < names.size() ? names[index] : "" ) ) {
            return false;
        }

        const auto before{ index };

        for ( usize option{}; option < names.size(); ++option ) {
            if ( ImGui::Selectable( names[option], option == before ) ) {
                index = option;
            }
        }

        ImGui::EndCombo();
        return index != before;
    }

    auto SettingsForm::DrawChoice( usize &index, const eastl::span<const SettingOption> options ) -> bool {
        if ( !imgui::widget::BeginDropdown( "##Value", MKT_LOC( options[index].mKey ).c_str() ) ) {
            return false;
        }

        const auto before{ index };

        for ( usize option{}; option < options.size(); ++option ) {
            ImGui::BeginDisabled( !options[option].mIsAvailable );

            if ( ImGui::Selectable( MKT_LOC( options[option].mKey ).c_str(), option == before ) ) {
                index = option;
            }

            ImGui::EndDisabled();

            if ( options[option].mHelpKey ) {
                imgui::widget::TooltipText( MKT_LOC( options[option].mHelpKey ) );
            }
        }

        ImGui::EndCombo();
        return index != before;
    }

    auto SettingsForm::Segments( const cstr key, const eastl::span<const imgui::widget::Segment> segments, usize &selected, const eastl::optional<usize> standard, const cstr helpKey ) -> bool {
        // Around the whole row, so that the name stands beside the names of the choices.
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
        const auto reset{ standard.value_or( selected ) };
        return Row( key, selected == reset, helpKey, [&] { return imgui::widget::SegmentedControl( "##Value", segments, selected ); }, [&] { selected = reset; } );
    }

    auto SettingsForm::Action( const cstr key, const cstr buttonKey, const cstr helpKey ) -> bool {
        bool isPressed{};
        ( void )Row( key, true, helpKey, [&] {
            isPressed = ImGui::Button( ( MKT_LOC( buttonKey ) + "##Value" ).c_str(), { -1.0f, 0.0f } );
            return false;
        }, [] {} );
        return isPressed;
    }

    auto SettingsForm::Metric( const cstr key, const eastl::string &value, const cstr helpKey ) -> void {
        ( void )Row( key, true, helpKey, [&] {
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped( "%s", value.c_str() );
            return false;
        }, [] {} );
    }

    // =================================================
    // Between rows

    auto SettingsForm::BeginBetweenRows() -> bool {
        if ( mIsHidden || IsSearching() || !IsDrawing() ) {
            return false;
        }

        DrawTitles();
        CloseTable();
        return true;
    }

    auto SettingsForm::Note( const eastl::string &text ) -> void {
        if ( BeginBetweenRows() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", text.c_str() );
            ImGui::PopStyleColor();
        }
    }

    auto SettingsForm::Warning( const eastl::string &text ) -> void {
        if ( BeginBetweenRows() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
            ImGui::TextWrapped( "%s", text.c_str() );
            ImGui::PopStyleColor();
        }
    }

}// namespace mikoto::editor
