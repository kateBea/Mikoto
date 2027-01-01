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

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <imgui_stdlib.h>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr core::usize kLongestText{ 256 };

    // Property rows: how the name and the value share the width. Narrower windows put the name above.
    static constexpr core::f32 kNameShare{ 2.0f };
    static constexpr core::f32 kValueShare{ 3.0f };
    static constexpr core::f32 kMinRowWidth{ 280.0f };

    // The line before a row that stands out.
    static constexpr core::f32 kMarkWidth{ 2.0f };
    static constexpr core::f32 kMarkGap{ 5.0f };

    static eastl::span<MarkedProperty> sMarkedProperties{};
    static eastl::string sPropertyScope{};

    // Letters and digits in lower case: a file's "InnerConeAngle" and the label "Inner cone angle" are the same.
    static auto GetPlainName( const eastl::string_view name ) -> eastl::string {
        eastl::string plain{};

        for ( const char letter: name ) {
            if ( ( letter >= 'a' && letter <= 'z' ) || ( letter >= '0' && letter <= '9' ) ) {
                plain.push_back( letter );
            }
            else if ( letter >= 'A' && letter <= 'Z' ) {
                plain.push_back( static_cast<char>( letter - 'A' + 'a' ) );
            }
        }

        return plain;
    }

    static auto FindMarkedProperty( const eastl::string_view label ) -> MarkedProperty * {
        if ( sMarkedProperties.empty() ) {
            return nullptr;
        }

        auto name{ GetPlainName( text::LocalizationService::Get()->TranslateBack( label ) ) };

        // What the Transform calls it.
        if ( name == "translation" ) {
            name = "position";
        }

        const auto found{ eastl::find_if( sMarkedProperties.begin(), sMarkedProperties.end(), [&name]( const MarkedProperty &property ) {
            return ( property.mScope.empty() || property.mScope == sPropertyScope ) && GetPlainName( property.mName ) == name;
        } ) };

        return name.empty() || found == sMarkedProperties.end() ? nullptr : &*found;
    }

    MarkedProperties::MarkedProperties( const eastl::span<MarkedProperty> properties )
        : mPrevious{ eastl::exchange( sMarkedProperties, properties ) } {
    }

    MarkedProperties::~MarkedProperties() {
        sMarkedProperties = mPrevious;
    }

    PropertyScope::PropertyScope( eastl::string name )
        : mPrevious{ eastl::exchange( sPropertyScope, eastl::move( name ) ) } {
    }

    PropertyScope::~PropertyScope() {
        sPropertyScope = eastl::move( mPrevious );
    }

    auto DrawPropertyMark( const ImVec2 &left, const core::f32 height ) -> void {
        ImGui::GetWindowDrawList()->AddRectFilled( { left.x - kMarkGap - kMarkWidth, left.y }, { left.x - kMarkGap, left.y + height }, imgui::GetColorU32( imgui::ThemeColor::eAccent ) );
    }

    auto DrawTakeBackButton( const core::cstr id, const eastl::string_view original ) -> bool {
        const bool isPressed{ imgui::widget::IconButton( id, ICON_MD_UNDO, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) };

        if ( original.empty() ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "prefab_take_back" ).c_str() );
        }
        else {
            imgui::widget::ItemTooltip( "%s", string::Format( fmt::runtime( MKT_LOC( "prefab_take_back_to" ).c_str() ), original ).c_str() );
        }

        return isPressed;
    }

    auto DrawPropertyName( const eastl::string_view name, const core::f32 width, const bool isWrapped ) -> void {
        auto *mark{ FindMarkedProperty( name ) };
        const core::f32 start{ ImGui::GetCursorPosX() };
        const core::f32 end{ start + ( width > 0.0f ? width : ImGui::GetContentRegionAvail().x ) };
        const core::f32 button{ mark ? ImGui::GetFrameHeight() : 0.0f };

        if ( mark ) {
            DrawPropertyMark( ImGui::GetCursorScreenPos(), ImGui::GetFrameHeight() );
            ImGui::PushFont( imgui::ImGuiService::Get()->GetStrongFont() );
        }

        if ( isWrapped ) {
            ImGui::PushTextWrapPos( end - button );
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( name.data(), name.data() + name.size() );

        if ( isWrapped ) {
            ImGui::PopTextWrapPos();
        }

        if ( mark ) {
            ImGui::PopFont();
            ImGui::SameLine();
            ImGui::SetCursorPosX( end - button );
            ImGui::PushID( name.data(), name.data() + name.size() );
            mark->mIsDrawn = true;
            mark->mIsTakenBack |= DrawTakeBackButton( "##TakeBack", mark->mOriginal );
            ImGui::PopID();
        }
    }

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
                    mTable = ImGui::GetContentRegionAvail().x >= kMinRowWidth &&
                             ImGui::BeginTable( "##Property", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings );

                    if ( mTable ) {
                        ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, kNameShare );
                        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, kValueShare );
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                    }

                    DrawPropertyName( visible, 0.0f );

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
        DrawPropertyName( name, 0.0f, false );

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

    // The part of a label that ImGui shows, and the hidden rest as a label of its own.
    static auto GetVisibleName( const eastl::string_view label ) -> eastl::string_view {
        return label.substr( 0, label.find( "##" ) );
    }

    static auto GetHiddenLabel( const eastl::string_view label ) -> eastl::string {
        const auto id{ label.substr( GetVisibleName( label ).size() ) };
        return id.empty() ? eastl::string{ "##" }.append( label.data(), label.size() ) : eastl::string{ id };
    }

    auto PropertyLabel( const eastl::string_view label, const core::f32 reserved ) -> eastl::string {
        const auto name{ GetVisibleName( label ) };

        if ( name.empty() ) {
            return eastl::string{ label };
        }

        // The column PropertyRow's table gives the value.
        const core::f32 start{ ImGui::GetCursorPosX() };
        const core::f32 available{ ImGui::GetContentRegionAvail().x };
        const core::f32 gap{ ImGui::GetStyle().CellPadding.x * 2.0f };
        const core::f32 nameWidth{ ( available - gap ) * kNameShare / ( kNameShare + kValueShare ) };
        const bool isBeside{ available >= kMinRowWidth };

        DrawPropertyName( name, isBeside ? nameWidth : 0.0f );

        if ( isBeside ) {
            ImGui::SameLine();
            ImGui::SetCursorPosX( start + nameWidth + gap );
        }

        ImGui::SetNextItemWidth( reserved > 0.0f ? -reserved : -FLT_MIN );
        return GetHiddenLabel( label );
    }

    auto InlineLabel( const eastl::string_view label, const core::f32 width ) -> eastl::string {
        const auto name{ GetVisibleName( label ) };

        if ( name.empty() ) {
            return eastl::string{ label };
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( name.data(), name.data() + name.size() );
        ImGui::SameLine( 0.0f, ImGui::GetStyle().ItemInnerSpacing.x );

        if ( width != 0.0f ) {
            ImGui::SetNextItemWidth( width );
        }

        return GetHiddenLabel( label );
    }

    auto DrawSwitchProperty( const eastl::string_view label, bool &value ) -> bool {
        ImGui::BeginGroup();
        const bool changed{ imgui::widget::ToggleSwitch( PropertyLabel( label ), value ) };
        ImGui::EndGroup();
        return changed;
    }

    auto DrawInlineSwitch( const eastl::string_view label, bool &value ) -> bool {
        ImGui::BeginGroup();
        const bool changed{ imgui::widget::ToggleSwitch( InlineLabel( label ), value ) };
        ImGui::EndGroup();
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

    // The path carried by a Content Browser payload, or empty.
    static auto AcceptPath( const char *payloadType ) -> filesystem::Path {
        if ( const auto *payload{ ImGui::AcceptDragDropPayload( payloadType ) };
             payload && payload->Data && payload->DataSize > 1 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == '\0' ) {
            return filesystem::Path{ static_cast<const char *>( payload->Data ) };
        }

        return {};
    }

    // A path field: typed and confirmed with Enter, or dropped from the Content Browser.
    auto DrawPathProperty( const core::cstr label, filesystem::Path &path, const core::cstr payloadType, const core::cstr helpKey ) -> bool {
        std::string text{ path.GetC_Str() };
        bool changed{};

        if ( ImGui::InputText( PropertyLabel( label ).c_str(), &text, ImGuiInputTextFlags_EnterReturnsTrue ) ) {
            path = filesystem::Path{ text.c_str() };
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( helpKey ).c_str() );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( auto dropped{ AcceptPath( payloadType ) }; !dropped.IsEmpty() ) {
                path = dropped;
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    auto DrawActorCombo( const core::cstr id, scene::World &world, core::u64 &actor, const eastl::string_view noneText ) -> bool {
        const eastl::string none{ noneText };
        auto changed{ false };
        const auto *selected{ world.FindByID( actor ) };

        if ( ImGui::BeginCombo( id, selected ? selected->GetComponent<scene::TagComponent>().GetTag().c_str() : none.c_str() ) ) {
            if ( ImGui::Selectable( none.c_str(), actor == 0 ) ) {
                actor = 0;
                changed = true;
            }

            for ( auto &&[entity, tag]: world.GetRegistry().view<scene::TagComponent>( entt::exclude<scene::RenderPartComponent> ).each() ) {
                ImGui::PushID( static_cast<core::i32>( entity ) );

                if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == actor ) ) {
                    actor = tag.GetGuid();
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                actor = *static_cast<const core::u64 *>( payload->Data );
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        return changed;
    }
}// namespace mikoto::editor
