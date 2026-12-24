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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <algorithm>
#include <cfloat>

#include <EASTL/string.h>

#include <Application/PropertyWidgets.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr core::usize kLongestText{ 256 };

    namespace {

        // Keep hidden IDs usable inside existing property tables. Visible labels
        // own a left column; narrow inspectors put the label above the control.
        struct PropertyRow {
            bool mTable{};

            explicit PropertyRow( eastl::string_view label ) {
                ImGui::PushID( label.data(), label.data() + label.size() );
                ImGui::BeginGroup();
                const auto visible{ label.substr( 0, label.find( "##" ) ) };

                if ( !visible.empty() ) {
                    mTable = ImGui::GetContentRegionAvail().x >= 280.0f &&
                             ImGui::BeginTable( "##Property", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings );

                    if ( mTable ) {
                        ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, 2.0f );
                        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, 3.0f );
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                    }

                    ImGui::AlignTextToFramePadding();
                    ImGui::TextWrapped( "%.*s", static_cast<int>( visible.size() ), visible.data() );

                    if ( mTable ) {
                        ImGui::TableNextColumn();
                    }
                }
            }

            ~PropertyRow() {
                if ( mTable ) {
                    ImGui::EndTable();
                }

                ImGui::EndGroup();
                ImGui::PopID();
            }
        };

        auto FloatControl( core::f32 *value, core::f32 minimum, core::f32 maximum, eastl::string_view format, bool clamp ) -> bool {
            const bool bounded{ minimum < maximum };
            // FLT_MAX is a validation limit, not a usable slider scale. Keep
            // those fields open to exact input beyond the practical track.
            const float low{ bounded ? minimum : -100.0f };
            const float high{ bounded ? ( maximum < FLT_MAX ? maximum : std::max( low + 1000.0f, 1000.0f ) ) : 100.0f };
            const bool changed{ imgui::widget::CircleSlider( "##Value", value, low, high,
                format.empty() ? "%.3f" : format, false ) };

            if ( changed && clamp && bounded ) {
                *value = std::clamp( *value, minimum, maximum );
            }

            return changed;
        }

    }// namespace

    auto DrawFloatProperty( eastl::string_view label, core::f32 *value, const core::float2 &bounds,
        eastl::string_view format, bool clampInput ) -> bool {
        const PropertyRow row{ label };
        return FloatControl( value, bounds.x, bounds.y, format, clampInput );
    }

    auto DrawComboProperty( eastl::string_view label, int *index, core::cstr items ) -> bool {
        const PropertyRow row{ label };
        ImGui::SetNextItemWidth( -FLT_MIN );
        return ImGui::Combo( "##Value", index, items );
    }

    auto DrawColorProperty( eastl::string_view label, core::f32 *rgb ) -> bool {
        const PropertyRow row{ label };
        constexpr ImGuiColorEditFlags kFlags{ ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_Float };
        const ImVec2 size{ std::max( ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() ), ImGui::GetFrameHeight() };
        bool changed{};

        if ( ImGui::ColorButton( "##Swatch", ImVec4{ rgb[0], rgb[1], rgb[2], 1.0f }, kFlags, size ) ) {
            ImGui::OpenPopup( "##Picker" );
        }

        if ( ImGui::BeginPopup( "##Picker" ) ) {
            changed = ImGui::ColorPicker3( "##Color", rgb, kFlags | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB );
            ImGui::EndPopup();
        }

        return changed;
    }

    auto DrawFloatVectorProperty( eastl::string_view label, core::f32 *values, core::u32 count,
        const core::float2 &bounds, eastl::string_view format, bool clampInput ) -> bool {
        const PropertyRow row{ label };
        bool changed{};

        if ( ImGui::BeginTable( "##Axes", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( "Axis", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );
            constexpr core::cstr axes[]{ "X", "Y", "Z", "W" };

            for ( core::u32 axis{}; axis < count; ++axis ) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( axes[axis] );
                ImGui::TableNextColumn();
                ImGui::PushID( static_cast<int>( axis ) );
                changed |= FloatControl( &values[axis], bounds.x, bounds.y, format, clampInput );
                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        return changed;
    }


    auto BeginPropertyTable( const core::cstr id ) -> bool {
        static constexpr core::f32 kNameShare{ 2.0f };
        static constexpr core::f32 kValueShare{ 3.0f };
        constexpr ImGuiTableFlags kFlags{ ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_NoSavedSettings };

        if ( !ImGui::BeginTable( id, 2, kFlags ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthStretch, kNameShare );
        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, kValueShare );
        return true;
    }

    auto NextProperty( const eastl::string_view name, const eastl::string_view help ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( name.data(), name.data() + name.size() );

        if ( !help.empty() ) {
            imgui::widget::TooltipText( help );
        }

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth( -FLT_MIN );
    }

    static auto NextLocalizedProperty( const core::cstr nameKey, const core::cstr helpKey ) -> void {
        NextProperty( MKT_LOC( nameKey ), helpKey ? eastl::string_view{ MKT_LOC( helpKey ) } : eastl::string_view{} );
    }

    auto DrawFloatRow( const core::cstr nameKey, core::f32 &value, const core::float2 &bounds, const eastl::string_view format,
        const bool clampInput, const core::cstr helpKey ) -> bool {
        NextLocalizedProperty( nameKey, helpKey );
        ImGui::PushID( nameKey );
        const auto changed{ DrawFloatProperty( "##Row", &value, bounds, format, clampInput ) };
        ImGui::PopID();
        return changed;
    }

    auto DrawSwitchRow( const core::cstr nameKey, bool &value, const core::cstr helpKey ) -> bool {
        NextLocalizedProperty( nameKey, helpKey );
        ImGui::PushID( nameKey );
        const auto changed{ imgui::widget::ToggleSwitch( "##Row", value ) };
        ImGui::PopID();
        return changed;
    }

    auto DrawTextRow( const core::cstr nameKey, eastl::string &text, const core::cstr helpKey ) -> bool {
        NextLocalizedProperty( nameKey, helpKey );
        ImGui::PushID( nameKey );
        const auto changed{ EditText( "##Row", text ) };
        ImGui::PopID();
        return changed;
    }

    auto EditText( const core::cstr label, eastl::string &text ) -> bool {
        eastl::array<char, kLongestText> buffer{};
        eastl::copy_n( text.data(), eastl::min( text.size(), buffer.size() - 1 ), buffer.data() );

        if ( !ImGui::InputText( label, buffer.data(), buffer.size() ) ) {
            return false;
        }

        text = buffer.data();
        return true;
    }
}// namespace mikoto::editor
