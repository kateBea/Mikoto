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


#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <ranges>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/array.h>
#include <EASTL/fixed_string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Text/LocalizationService.hh>

#include <Memory/Allocator.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/IconsMaterialDesign.h>

namespace mikoto::imgui::widget {

    // How far a checkbox's fill moves toward the text colour under the pointer and when pressed.
    static constexpr core::f32 kCheckboxHoverLift{ 0.065f };
    static constexpr core::f32 kCheckboxPressLift{ 0.04f };

    using namespace mikoto::core;

    static auto DrawRoundedCheckMark( ImDrawList& draw, ImVec2 origin, ImU32 color, float size ) -> void {
        // Use ImGui's check proportions with a lighter stroke inset from the box edges.
        // https://github.com/ocornut/imgui/blob/v1.92.9b-docking/imgui_draw.cpp#L5588
        const float radius{ ImMax( size / 6.0f, 1.0f ) * 0.5f };
        const float span{ size - radius * 2.0f };
        const float third{ span / 3.0f };
        const ImVec2 base{ origin.x + radius, origin.y + radius };
        const ImVec2 points[]{
            { base.x, base.y + span - third * 1.5f },
            { base.x + third, base.y + span - third * 0.5f },
            { base.x + span, base.y + span - third * 2.5f }
        };

        // Fill one outline so rounded ends and the bend have no overlapping AA fringes.
        const float diagonal{ radius * ImSqrt( 0.5f ) };
        const float quarterTurn{ IM_PI * 0.25f };

        draw.PathLineTo( { points[1].x, points[1].y - diagonal * 2.0f } );
        draw.PathArcTo( points[2], radius, -quarterTurn * 3.0f, quarterTurn );
        draw.PathArcTo( points[1], radius, quarterTurn, quarterTurn * 3.0f );
        draw.PathArcTo( points[0], radius, quarterTurn * 3.0f, quarterTurn * 7.0f );
        draw.PathFillConcave( color );
    }

    auto Image( const renderer::rhi::TextureHandle &texture, ImVec2 size, const ImageOptions &options ) -> void {
        if ( texture ) {
            ImGui::Image( ImGuiService::Get()->GetTextureID( texture, options ), size );
        }
        else {
            ImGui::Dummy( size );
        }
    }

    auto PushImageButton( eastl::string_view ID, ImTextureID textureHandle, ImVec2 size ) -> bool {
        MKT_BEGIN_PROFILER();

        // Texture previews need an even inset rather than text-button padding.
        // ImageButton derives the inner corner radius from this inset and the
        // frame radius. Draw one frame, without a second border/shadow fringe.
        const ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 2.0f, 2.0f } };
        const ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 0.0f };
        return ImGui::ImageButton( ID.data(), textureHandle, size );
    }

    auto PushImageButton( core::u64 textureId, ImTextureID textureHandle, ImVec2 size ) -> bool {
        MKT_BEGIN_PROFILER();
        return PushImageButton( string::Format( "{}", textureId ), textureHandle, size );
    }

    auto CheckBox( eastl::string_view label, bool& value ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( ImGui::GetCurrentWindow()->SkipItems ) {
            return false;
        }

        // Inherit the shared frame height used by inputs, dropdowns and buttons.
        // A single rounded fill avoids overlapping border fringes at the corners.
        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 0.0f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 5.0f };

        // Checked and unchecked boxes share the dark fill; hover only lifts it slightly.
        // https://github.com/ocornut/imgui/blob/master/imgui_widgets.cpp
        const auto &fill{ GetColor( ThemeColor::eCheckbox ) };
        const auto &text{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        ImGuiScopedColor background{ ImGuiCol_FrameBg, fill };
        ImGuiScopedColor selected{ ImGuiCol_CheckboxSelectedBg, fill };
        ImGuiScopedColor hovered{ ImGuiCol_FrameBgHovered, ImLerp( fill, text, kCheckboxHoverLift ) };
        ImGuiScopedColor pressed{ ImGuiCol_FrameBgActive, ImLerp( fill, text, kCheckboxPressLift ) };
        const ImU32 checkColor{ GetColorU32( ThemeColor::eAccent ) };
        const float squareSize{ ImGui::GetFrameHeight() };

        // Keep native behavior and replace only the mark's rendering, including mixed values.
        ImGuiScopedColor hideNativeMark{ ImGuiCol_CheckMark, ImVec4{ 0, 0, 0, 0 } };
        const bool active{ ImGui::Checkbox( label.data(), MKT_ADDRESSOF( value ) ) };

        if ( ImGui::IsItemVisible() ) {
            auto* draw{ ImGui::GetWindowDrawList() };
            const auto origin{ ImGui::GetItemRectMin() };

            if ( ImGui::GetItemFlags() & ImGuiItemFlags_MixedValue ) {
                const float padding{ ImMax( 1.0f, ImFloor( squareSize / 3.6f ) ) };
                draw->AddRectFilled( { origin.x + padding, origin.y + padding },
                    { origin.x + squareSize - padding, origin.y + squareSize - padding }, checkColor, 2.0f );
            }
            else if ( value ) {
                const float padding{ ImMax( 1.0f, ImFloor( squareSize / 6.0f ) ) };
                DrawRoundedCheckMark( *draw, { origin.x + padding, origin.y + padding }, checkColor, squareSize - padding * 2.0f );
            }
        }

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    /**
     * The switch, h = kToggleHeight × the frame height, centred in it:
     *
     *   track    a pill h tall and kToggleAspect × h wide, its colour blended from grey ( off ) to
     *            the accent ( on ) by the slide s
     *   knob     a circle of radius h/2 − kToggleKnobInset at x = left + h/2 + s · ( width − h )
     *   slide    t moves linearly towards the value over kToggleSlideSeconds, kept per switch in the
     *            window's state storage; s = t² ( 3 − 2t ) eases both ends
     *
     * Hovering lifts the off track and moves the on track kToggleHoverLift of the way to white.
     */
    static constexpr float kToggleHeight{ .8f };
    static constexpr float kToggleAspect{ 1.8f };

    auto GetToggleSwitchWidth() -> float {
        return ImFloor( ImFloor( ImGui::GetFrameHeight() * kToggleHeight ) * kToggleAspect );
    }

    auto ToggleSwitch( eastl::string_view label, bool& value ) -> bool {
        MKT_BEGIN_PROFILER();

        static constexpr float kToggleKnobInset{ 2.0f };
        static constexpr float kToggleSlideSeconds{ .12f };
        static constexpr float kToggleHoverLift{ .12f };
        static constexpr ImVec4 kToggleOffTrack{ .30f, .30f, .30f, 1.0f };
        static constexpr ImVec4 kToggleOffTrackHovered{ .37f, .37f, .37f, 1.0f };
        static constexpr ImVec4 kToggleOffKnob{ .78f, .78f, .78f, 1.0f };
        static constexpr ImVec4 kToggleOnKnob{ .98f, .98f, .98f, 1.0f };
        static constexpr ImVec4 kWhite{ 1.0f, 1.0f, 1.0f, 1.0f };

        auto* window{ ImGui::GetCurrentWindow() };

        if ( window->SkipItems ) {
            return false;
        }

        const auto& style{ ImGui::GetStyle() };
        const char* begin{ label.data() };
        const char* end{ label.data() + label.size() };
        const ImGuiID id{ window->GetID( begin, end ) };

        const float frameHeight{ ImGui::GetFrameHeight() };
        const float height{ ImFloor( frameHeight * kToggleHeight ) };
        const float width{ GetToggleSwitchWidth() };
        const ImVec2 labelSize{ ImGui::CalcTextSize( begin, end, true ) };
        const ImVec2 position{ window->DC.CursorPos };
        const float labelWidth{ labelSize.x > 0.0f ? style.ItemInnerSpacing.x + labelSize.x : 0.0f };
        const ImRect bounds{ position, { position.x + width + labelWidth, position.y + frameHeight } };

        ImGui::ItemSize( bounds, style.FramePadding.y );

        if ( !ImGui::ItemAdd( bounds, id ) ) {
            return false;
        }

        bool hovered{};
        bool held{};
        const bool pressed{ ImGui::ButtonBehavior( bounds, id, &hovered, &held ) };

        if ( pressed ) {
            value = !value;
            ImGui::MarkItemEdited( id );
        }

        auto* storage{ ImGui::GetStateStorage() };
        const float target{ value ? 1.0f : 0.0f };
        const float step{ ImGui::GetIO().DeltaTime / kToggleSlideSeconds };
        float slide{ storage->GetFloat( id, target ) };
        slide = slide < target ? ImMin( slide + step, target ) : ImMax( slide - step, target );
        storage->SetFloat( id, slide );
        const float eased{ slide * slide * ( 3.0f - 2.0f * slide ) };

        const ImVec4 offTrack{ hovered ? kToggleOffTrackHovered : kToggleOffTrack };
        const auto &accent{ GetColor( ThemeColor::eAccent ) };
        const ImVec4 onTrack{ hovered ? ImLerp( accent, kWhite, kToggleHoverLift ) : accent };
        const ImVec2 trackMin{ position.x, position.y + ImFloor( ( frameHeight - height ) * .5f ) };
        const ImVec2 trackMax{ trackMin.x + width, trackMin.y + height };
        const float radius{ height * .5f };

        auto* draw{ window->DrawList };
        draw->AddRectFilled( trackMin, trackMax, ImGui::GetColorU32( ImLerp( offTrack, onTrack, eased ) ), radius );
        draw->AddCircleFilled( { trackMin.x + radius + eased * ( width - height ), trackMin.y + radius }, radius - kToggleKnobInset,
            ImGui::GetColorU32( ImLerp( kToggleOffKnob, kToggleOnKnob, eased ) ) );
        ImGui::RenderNavCursor( { trackMin, trackMax }, id );

        if ( labelSize.x > 0.0f ) {
            ImGui::RenderText( { trackMax.x + style.ItemInnerSpacing.x, position.y + style.FramePadding.y }, begin, end );
        }

        if ( hovered ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return pressed;
    }

    auto DragFloat4( eastl::string_view label, eastl::string_view format, glm::vec4& vect, float speed, float minVal, float maxVal ) -> bool {
        MKT_BEGIN_PROFILER();
        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.5f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 3.5f };
        ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemInnerSpacing, ImVec2{ 5.0f, 5.0f } };

        bool active{ ImGui::DragFloat4( label.data(), value_ptr( vect ), speed, minVal, maxVal, format.data() ) };

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    auto DragFloat3( eastl::string_view label, eastl::string_view format, glm::vec3& vect, float speed, float minVal, float maxVal ) -> bool {
        MKT_BEGIN_PROFILER();
        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.5f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 3.5f };
        ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemInnerSpacing, ImVec2{ 5.0f, 5.0f } };

        bool active{ ImGui::DragFloat3( label.data(), value_ptr( vect ), speed, minVal, maxVal, format.data() ) };

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    auto ColorEdit4( eastl::string_view label, glm::vec4& vect ) -> bool {
        MKT_BEGIN_PROFILER();
        constexpr ImGuiColorEditFlags colorEditFlags{
            ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_PickerHueBar
        };

        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.5f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 2.5f };
        ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemInnerSpacing, ImVec2{ 5.0f, 5.0f } };

        const bool active{ ImGui::ColorEdit4( label.data(), value_ptr( vect ), colorEditFlags ) };

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    auto ColorEdit3( eastl::string_view label, glm::vec3& vect ) -> bool {
        MKT_BEGIN_PROFILER();
        constexpr ImGuiColorEditFlags colorEditFlags{
            ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_PickerHueBar
        };

        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.5f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 2.5f };
        ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemInnerSpacing, ImVec2{ 5.0f, 5.0f } };

        const bool active{ ImGui::ColorEdit3( label.data(), value_ptr( vect ), colorEditFlags ) };

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    auto Slider( eastl::string_view label, float& value, const glm::vec2& bounds, eastl::string_view format ) -> bool {
        MKT_BEGIN_PROFILER();
        constexpr ImGuiSliderFlags flags{ ImGuiSliderFlags_None };

        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.2f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 2.5f };

        const bool active{ ImGui::SliderFloat( label.data(), std::addressof( value ), bounds.x, bounds.y, format.data(), flags ) };

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    auto ButtonTextIcon( eastl::string_view icon, ImVec2 size ) -> bool {
        MKT_BEGIN_PROFILER();
        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.2f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 2.5f };
        ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemInnerSpacing, ImVec2{ 0.0f, 0.0f } };

        const bool active{ ImGui::Button( string::Format( "{}", icon ).c_str(), size ) };

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return active;
    }

    auto TextArea( eastl::string& buffer ) -> bool {
        MKT_BEGIN_PROFILER();
        ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.2f };
        ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 2.5f };

        auto resizeCallback = []( ImGuiInputTextCallbackData* data ) -> int {
            if ( data->EventFlag == ImGuiInputTextFlags_CallbackResize ) {
                auto* str{ static_cast<eastl::string*>( data->UserData ) };
                str->resize( data->BufTextLen );
                data->Buf = str->data();
            }

            return 0;
        };

        constexpr ImGuiInputTextFlags flags{ ImGuiInputTextFlags_AllowTabInput |
                                             ImGuiInputTextFlags_CallbackResize };

        const ImVec2 size{ -FLT_MIN, ImGui::GetWindowSize().y * 0.3f };

        const bool active{ ImGui::InputTextMultiline(
            "##TextArea:Input",
            buffer.data(),
            buffer.capacity() + 1,
            size, flags, resizeCallback,
            MKT_ADDRESSOF( buffer ) ) };

        // ImGui also edits in place when the allocation is large enough; the
        // resize callback alone does not update EASTL's logical string length.
        if ( active ) {
            buffer.force_size( eastl::CharStrlen( buffer.c_str() ) );
        }

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_TextInput );
        }

        return active;
    }

    auto Combo( eastl::string* choices, core::usize count, const eastl::string& currentSelection ) -> core::i32 {
        MKT_BEGIN_PROFILER();
        core::i32 selectionIndex{ -1 };

        const eastl::string labelName{
            string::Format( "##{}{}", std::source_location::current().function_name(), currentSelection )
        };

        if ( ImGui::BeginCombo( labelName.data(), currentSelection.c_str() ) ) {
            for ( core::usize index{}; index < count; ++index ) {
                const eastl::string& selectionStr{ choices[index] };

                const bool isSelected{ selectionStr == currentSelection };

                if ( ImGui::Selectable(
                         fmt::format( " {}", selectionStr ).c_str(),
                         isSelected ) ) {
                    selectionIndex = core::as<core::i32>( index );
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }

                if ( isSelected ) {
                    ImGui::SetItemDefaultFocus();
                }
            }

            ImGui::EndCombo();
        }

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        return selectionIndex;
    }

    auto ReadOnlyField( const core::cstr id, const eastl::string_view text, const core::cstr hint, const float width ) -> void {
        // ImGui asks for a text it may write to, though it never does here.
        eastl::string shown{ text };
        ImGui::SetNextItemWidth( width );
        ImGui::InputTextWithHint( id, hint, shown.data(), shown.size() + 1, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );
    }

    auto InputText( eastl::string_view viewData, bool readOnly ) -> bool {
        MKT_BEGIN_PROFILER();
        ImGuiTextFlags flags{ ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll };

        if ( readOnly ) {
            flags |= ImGuiInputTextFlags_ReadOnly;
        }

        constexpr core::u32 kLength{ 1024 };
        eastl::array<char, kLength> name{};
        std::ranges::copy( viewData, name.data() );

        return ImGui::InputText( "##DrawNameTextInputTag", name.data(), name.max_size(), flags );
    }

    auto InputText( eastl::string& viewData, ImGuiTextFlags flags ) -> bool {
        MKT_BEGIN_PROFILER();

        constexpr core::u32 kLength{ 1024 };
        eastl::array<char, kLength> name{};
        std::ranges::copy( viewData, name.data() );

        bool v{ ImGui::InputText( "##DrawNameTextInputTag", name.data(), name.max_size(), flags ) };

        if ( v ) {
            viewData = name.data();
        }

        return v;
    }

    auto LocalizedLabel( core::cstr key, core::cstr stableId ) -> eastl::string {
        eastl::string label{ MKT_LOC( key ) };
        label += "###";
        label += stableId ? stableId : key;
        return label;
    }

    // The style's own colour, under whatever is pushed over it now.
    static auto GetBaseColor( const ImGuiCol color ) -> ImVec4 {
        for ( const auto &pushed: ImGui::GetCurrentContext()->ColorStack ) {
            if ( pushed.Col == color ) {
                return pushed.BackupValue;
            }
        }

        return ImGui::GetStyleColorVec4( color );
    }

    auto BeginItemTooltip( float delay ) -> bool {
        auto &style{ ImGui::GetStyle() };
        const float savedDelay{ style.HoverDelayNormal };
        const float wait{ delay < 0.0f ? savedDelay : delay };
        // Keep ImGui's per-item hover timer active even with a zero-delay preference.
        style.HoverDelayNormal = ImMax( wait, 0.0001f );
        const bool hovered{ ImGui::IsItemHovered( ImGuiHoveredFlags_DelayNormal |
                                                  ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_AllowWhenDisabled ) };
        style.HoverDelayNormal = savedDelay;

        if ( !hovered ) {
            return false;
        }

        // Continue tracking hover after expiry, so it only reappears on a fresh hover.
        // ImGui's timer also supports text and other items without an explicit ID.
        constexpr float displayDuration{ 5.0f };
        constexpr float fadeDuration{ 0.15f };
        const float elapsed{ ImGui::GetCurrentContext()->HoverItemDelayTimer - wait };

        if ( elapsed >= displayDuration ) {
            return false;
        }

        const float alpha{ ImClamp( ImMin( elapsed, displayDuration - elapsed ) / fadeDuration, 0.0f, 1.0f ) };
        ImGui::PushStyleVar( ImGuiStyleVar_Alpha, style.Alpha * alpha );
        // Toolbars may remove window padding; their tooltips still need a text inset.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding,
            ImVec2{ ImMax( style.WindowPadding.x, 12.0f ), ImMax( style.WindowPadding.y, 8.0f ) } );

        if ( !ImGui::BeginTooltip() ) {
            ImGui::PopStyleVar( 2 );
            return false;
        }

        // A selected row's text colour suits its accent, not the tooltip's background.
        ImGui::PushStyleColor( ImGuiCol_Text, GetBaseColor( ImGuiCol_Text ) );
        ImGui::PushTextWrapPos( ImGui::GetFontSize() * 35.0f );
        return true;
    }

    auto EndItemTooltip() -> void {
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::EndTooltip();
        ImGui::PopStyleVar( 2 );
    }

    auto ItemTooltip( core::cstr format, ... ) -> void {
        if ( BeginItemTooltip() ) {
            va_list arguments;
            va_start( arguments, format );
            ImGui::TextV( format, arguments );
            va_end( arguments );
            EndItemTooltip();
        }
    }

    auto TooltipText( eastl::string_view text, float delay ) -> void {
        if ( BeginItemTooltip( delay ) ) {
            ImGui::TextUnformatted( text.data(), text.data() + text.size() );
            EndItemTooltip();
        }
    }

    auto MakeIconTitle( eastl::string_view panelIcon, eastl::string_view panelName ) -> eastl::string {
        MKT_BEGIN_PROFILER();
        return string::Format( "{} {}", panelIcon.data(), panelName.data() );
    }

    auto MakeHelpPopUp( eastl::string_view description, eastl::string_view placeHolder ) -> void {
        if ( !placeHolder.empty() ) {
            ImGui::TextDisabled( "%.*s", core::as<int>( placeHolder.size() ), placeHolder.data() );
        }

        TooltipText( description );
    }

    auto MakeHelpPopUpDelay( eastl::string_view description, eastl::string_view placeHolder, float duration ) -> void {
        if ( !placeHolder.empty() ) {
            ImGui::TextDisabled( "%.*s", core::as<int>( placeHolder.size() ), placeHolder.data() );
        }

        TooltipText( description, duration );
    }

    auto SearchFilter( core::cstr id, ImGuiTextFilter& filter, eastl::string_view hint, float width ) -> bool {
        const auto placeholder{ string::Format( "{} {}", ICON_MD_SEARCH, hint ) };
        ImGui::SetNextItemWidth( width );

        if ( !ImGui::InputTextWithHint( id, placeholder.c_str(), filter.InputBuf, IM_ARRAYSIZE( filter.InputBuf ) ) ) {
            return false;
        }

        filter.Build();
        return true;
    }

    // Glyph bounds include the merged icon font's baseline offset, so centering them looks right
    // where the text line box would not.
    auto DrawCenteredIcon( core::cstr icon, const ImVec2 min, const ImVec2 max ) -> void {
        unsigned int codepoint{};
        ImTextCharFromUtf8( &codepoint, icon, nullptr );
        auto* baked{ ImGui::GetFontBaked() };
        const auto* glyph{ baked->FindGlyph( static_cast<ImWchar>( codepoint ) ) };

        if ( !glyph || !glyph->Visible ) {
            return;
        }

        const float scale{ ImGui::GetFontSize() / baked->Size };
        const ImVec2 origin{
            ( min.x + max.x - ( glyph->X0 + glyph->X1 ) * scale ) * 0.5f,
            ( min.y + max.y - ( glyph->Y0 + glyph->Y1 ) * scale ) * 0.5f
        };

        ImGui::GetWindowDrawList()->AddText( origin, ImGui::GetColorU32( ImGuiCol_Text ), icon );
    }

    // Gives the button the theme's active color while a toggle is on.
    static auto PushSelectedButtonColors( const bool selected ) -> void {
        if ( !selected ) {
            return;
        }

        const auto color{ ImGui::GetStyleColorVec4( ImGuiCol_ButtonActive ) };
        ImGui::PushStyleColor( ImGuiCol_Button, color );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
    }

    static auto PopSelectedButtonColors( const bool selected ) -> void {
        static constexpr int kSelectedButtonColorCount{ 3 };

        if ( selected ) {
            ImGui::PopStyleColor( kSelectedButtonColorCount );
        }
    }

    /** How one of several choices looks while it is picked. */
    struct ChoiceLook {
        ImGuiCol mFill{};
        float mInset{}; /**< from the edges of its button */
        float mRounding{};
        ImDrawFlags mCorners{ ImDrawFlags_RoundCornersAll };
    };

    // One line at a place on the screen, cut with an ellipsis where it doesn't fit.
    static auto DrawFittedText( ImDrawList &draw, const core::cstr text, const ImVec2 &textSize, const ImVec2 &position, const float width ) -> void {
        if ( textSize.x <= width ) {
            draw.AddText( position, ImGui::GetColorU32( ImGuiCol_Text ), text );
            return;
        }

        ImGui::RenderTextEllipsis( &draw, position, { position.x + width, position.y + textSize.y }, position.x + width, text, nullptr, &textSize );
    }

    auto GetQuietTextColor() -> ImVec4 {
        static constexpr float kStrength{ 0.6f }; /**< from disabled text to normal text */
        return ImLerp( ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ), ImGui::GetStyleColorVec4( ImGuiCol_Text ), kStrength );
    }

    // A button without a frame: only the picked choice has a fill, and only it and the hovered one have bright text.
    static auto ChoiceButton( const core::cstr name, const ImVec2 &nameSize, const ImVec2 &size, const bool isSelected, const ChoiceLook &look ) -> bool {
        const bool isPressed{ ImGui::InvisibleButton( "##Choice", size, ImGuiButtonFlags_EnableNav ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };

        if ( isSelected ) {
            ImGui::GetWindowDrawList()->AddRectFilled( { minimum.x + look.mInset, minimum.y + look.mInset }, { maximum.x - look.mInset, maximum.y - look.mInset },
                ImGui::GetColorU32( look.mFill ), look.mRounding, look.mCorners );
        }
        else if ( isHovered ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        const auto width{ ImMin( nameSize.x, size.x ) };
        ImGui::PushStyleColor( ImGuiCol_Text, isSelected || isHovered ? ImGui::GetStyleColorVec4( ImGuiCol_Text ) : GetQuietTextColor() );
        DrawFittedText( *ImGui::GetWindowDrawList(), name, nameSize, { ImFloor( ( minimum.x + maximum.x - width ) * 0.5f ), ImFloor( ( minimum.y + maximum.y - nameSize.y ) * 0.5f ) }, width );
        ImGui::PopStyleColor();
        return isPressed && !isSelected;
    }

    auto GetToolbarPadding() -> ImVec2 {
        static constexpr float kHeight{ 0.4f }; /**< above and below a text, in font sizes */
        return { ImGui::GetStyle().FramePadding.x, ImFloor( ImGui::GetFontSize() * kHeight ) };
    }

    auto GetFieldPadding() -> ImVec2 {
        static constexpr float kPadding{ 0.5f }; /**< around a text, in font sizes */
        const auto padding{ ImFloor( ImGui::GetFontSize() * kPadding ) };
        return { padding, padding };
    }

    auto GetTickPadding() -> ImVec2 {
        static constexpr float kPadding{ 0.13f }; /**< around the mark, in font sizes */
        return { ImGui::GetStyle().FramePadding.x, ImFloor( ImGui::GetFontSize() * kPadding ) };
    }

    auto BeginDialog( const core::cstr name, bool *isOpen, const ImGuiWindowFlags flags ) -> bool {
        if ( !ImGui::BeginPopupModal( name, isOpen, flags ) ) {
            return false;
        }

        // Only now, so that the title bar stays as it is.
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, GetFieldPadding() );
        return true;
    }

    auto EndDialog() -> void {
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    auto SegmentedControl( const core::cstr id, const eastl::span<const Segment> segments, core::usize &selected ) -> bool {
        static constexpr float kInset{ 2.0f };
        static constexpr float kTrackShade{ 0.8f };
        static constexpr float kPadding{ 0.9f }; /**< beside each name, in font sizes */
        static constexpr float kLeastPadding{ 0.25f };

        const float height{ ImGui::GetFontSize() + GetToolbarPadding().y * 2.0f };
        const float rounding{ ImGui::GetStyle().FrameRounding };
        const auto sides{ static_cast<float>( segments.size() ) * 2.0f };
        float names{};

        for ( const auto &segment: segments ) {
            names += ImGui::CalcTextSize( segment.mName ).x;
        }

        // Where it is narrow, the room beside the names goes first, then the names get shorter. A window that takes the
        // size of its content has no width to go by.
        const bool hasWidth{ ( ImGui::GetCurrentWindow()->Flags & ImGuiWindowFlags_AlwaysAutoResize ) == 0 };
        const float available{ hasWidth ? ImMax( ImGui::GetContentRegionAvail().x, 1.0f ) : FLT_MAX };
        const float padding{ ImClamp( ( available - names ) / sides, ImGui::GetFontSize() * kLeastPadding, ImGui::GetFontSize() * kPadding ) };
        const float nameScale{ ImClamp( ( available - padding * sides ) / names, 0.0f, 1.0f ) };
        const float width{ names * nameScale + padding * sides };

        // The track, darker than a field so that it shows on every background, with the picked one as a pill in it.
        const auto origin{ ImGui::GetCursorScreenPos() };
        auto track{ ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) };
        track = { track.x * kTrackShade, track.y * kTrackShade, track.z * kTrackShade, track.w };
        ImGui::GetWindowDrawList()->AddRectFilled( origin, { origin.x + width, origin.y + height }, ImGui::GetColorU32( track ), rounding + kInset );

        const ChoiceLook look{ .mFill = ImGuiCol_ButtonActive, .mInset = kInset, .mRounding = rounding };
        bool hasChanged{};
        ImGui::PushID( id );
        ImGui::BeginGroup();

        for ( core::usize index{}; index < segments.size(); ++index ) {
            const auto &segment{ segments[index] };
            const auto nameSize{ ImGui::CalcTextSize( segment.mName ) };

            if ( index > 0 ) {
                ImGui::SameLine( 0.0f, 0.0f );
            }

            ImGui::PushID( static_cast<int>( index ) );
            ImGui::BeginDisabled( !segment.mIsAvailable );

            if ( ChoiceButton( segment.mName, nameSize, { nameSize.x * nameScale + padding * 2.0f, height }, index == selected, look ) ) {
                selected = index;
                hasChanged = true;
            }

            ImGui::EndDisabled();
            ImGui::PopID();

            if ( ( segment.mHelp || segment.mDrawHelp ) && BeginItemTooltip() ) {
                if ( segment.mHelp ) {
                    ImGui::TextUnformatted( segment.mHelp );
                }

                if ( segment.mDrawHelp ) {
                    segment.mDrawHelp();
                }

                EndItemTooltip();
            }
        }

        ImGui::EndGroup();
        ImGui::PopID();
        return hasChanged;
    }

    // Where a strip of tabs goes: the whole width of a panel. Above it some of the panel stays, which its own tab goes over into.
    struct TabStripPlace {
        ImRect mStrip{};
        ImRect mTabs{};
        ImVec2 mCursor{}; /**< where the panel's content goes on, from the left */
        float mWidth{};   /**< of the panel's content */
    };

    static auto PlaceTabStrip( const float trailingWidth ) -> TabStripPlace {
        static constexpr float kMargin{ 0.35f }; /**< above and below the tabs, in font sizes */

        const auto *window{ ImGui::GetCurrentWindow() };
        const auto cursor{ ImGui::GetCursorScreenPos() };
        const float width{ ImGui::GetContentRegionAvail().x };
        const float margin{ ImFloor( ImGui::GetFontSize() * kMargin ) };
        const float inset{ ImGui::GetStyle().WindowPadding.x };

        ImRect strip{ cursor, { cursor.x + width, cursor.y } };

        if ( !ImGui::GetCurrentTable() ) {
            strip.Min.x = ImMin( strip.Min.x, window->InnerRect.Min.x );
            strip.Max.x = ImMax( strip.Max.x, window->InnerRect.Max.x );
        }

        const float top{ strip.Min.y + margin };
        strip.Max.y = top + ImGui::GetFrameHeight() + margin;

        return {
            .mStrip = strip,
            .mTabs = { { strip.Min.x + inset, top }, { ImMax( strip.Max.x - inset - trailingWidth, strip.Min.x + inset + 1.0f ), strip.Max.y } },
            .mCursor = cursor,
            .mWidth = width,
        };
    }

    static auto DrawTabStrip( const TabStripPlace &place ) -> void {
        const auto *window{ ImGui::GetCurrentWindow() };
        const auto &strip{ place.mStrip };
        auto clip{ window->InnerRect };
        clip.ClipWith( window->OuterRectClipped );

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( clip.Min, clip.Max );
        draw->AddRectFilled( strip.Min, strip.Max, ImGui::GetColorU32( ImGuiCol_TitleBg ) );
        draw->PopClipRect();
    }

    // The content goes on below the strip. The strip's own width would widen a panel that fits its content.
    static auto EndTabStrip( const TabStripPlace &place ) -> void {
        ImGui::SetCursorScreenPos( place.mCursor );
        ImGui::Dummy( { place.mWidth, place.mStrip.Max.y - place.mCursor.y } );
    }

    auto TabStrip( const core::cstr id, const eastl::span<const core::cstr> names, core::usize &selected, const float trailingWidth ) -> bool {
        // Beside each name, in font sizes.
        static constexpr float kPadding{ 1.2f };
        static constexpr float kLeastPadding{ 0.4f };

        const auto place{ PlaceTabStrip( trailingWidth ) };
        const float room{ place.mTabs.GetWidth() };
        const float sides{ static_cast<float>( names.size() ) * 2.0f };
        float width{};

        for ( const auto *name: names ) {
            width += ImGui::CalcTextSize( name ).x;
        }

        // Where there isn't room the names move together first, and then all tabs get narrower.
        const float padding{ ImClamp( ( room - width ) / sides, ImGui::GetFontSize() * kLeastPadding, ImGui::GetFontSize() * kPadding ) };
        const float scale{ ImMin( room / ( width + padding * sides ), 1.0f ) };
        const ChoiceLook look{ .mFill = ImGuiCol_WindowBg, .mRounding = ImGui::GetStyle().TabRounding, .mCorners = ImDrawFlags_RoundCornersTop };
        bool hasChanged{};
        DrawTabStrip( place );
        ImGui::PushID( id );
        ImGui::SetCursorScreenPos( place.mTabs.Min );

        for ( core::usize index{}; index < names.size(); ++index ) {
            const auto nameSize{ ImGui::CalcTextSize( names[index] ) };

            if ( index > 0 ) {
                ImGui::SameLine( 0.0f, 0.0f );
            }

            ImGui::PushID( static_cast<int>( index ) );

            if ( ChoiceButton( names[index], nameSize, { ( nameSize.x + padding * 2.0f ) * scale, place.mTabs.GetHeight() }, index == selected, look ) ) {
                selected = index;
                hasChanged = true;
            }

            ImGui::PopID();
        }

        ImGui::PopID();
        EndTabStrip( place );
        return hasChanged;
    }

    auto TabStrip( const core::cstr id, const eastl::span<const core::cstr> names ) -> core::usize {
        auto *storage{ ImGui::GetStateStorage() };
        const auto key{ ImGui::GetID( id ) };
        auto selected{ ImMin( static_cast<core::usize>( storage->GetInt( key ) ), names.size() - 1 ) };

        if ( TabStrip( id, names, selected ) ) {
            storage->SetInt( key, static_cast<int>( selected ) );
        }

        return selected;
    }

    // What makes ImGui's own tabs look like a TabStrip's.
    static constexpr int kFileTabColors{ 4 };
    static constexpr int kFileTabVariables{ 4 };

    static auto PopFileTabLook() -> void {
        ImGui::PopStyleVar( kFileTabVariables );
        ImGui::PopStyleColor( kFileTabColors );
    }

    auto BeginFileTabs( const core::cstr id ) -> bool {
        static constexpr ImGuiTabBarFlags kFlags{ ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_NoTooltip };
        static constexpr float kHoverStrength{ 0.5f };

        const auto place{ PlaceTabStrip( 0.0f ) };
        const auto page{ ImGui::GetStyleColorVec4( ImGuiCol_WindowBg ) };
        DrawTabStrip( place );
        ImGui::SetCursorScreenPos( place.mTabs.Min );

        ImGui::PushStyleColor( ImGuiCol_Tab, ImVec4{} );
        ImGui::PushStyleColor( ImGuiCol_TabHovered, ImVec4{ page.x, page.y, page.z, page.w * kHoverStrength } );
        ImGui::PushStyleColor( ImGuiCol_TabSelected, page );
        ImGui::PushStyleColor( ImGuiCol_TabDimmedSelected, page );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{ ImGui::GetStyle().FramePadding.x, ( place.mTabs.GetHeight() - ImGui::GetFontSize() ) * 0.5f } );
        ImGui::PushStyleVar( ImGuiStyleVar_TabBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_TabBarBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_TabBarOverlineSize, 0.0f );

        if ( !ImGui::BeginTabBar( id, kFlags ) ) {
            PopFileTabLook();
            return false;
        }

        return true;
    }

    auto EndFileTabs() -> void {
        ImGui::EndTabBar();
        PopFileTabLook();
    }

    // Where the next text goes, on the same line as the frames beside it, and how much of its width there is room for.
    static auto PlaceFittedText( const ImVec2 &size ) -> ImRect {
        const auto &layout{ ImGui::GetCurrentWindow()->DC };
        const ImVec2 position{ layout.CursorPos.x, layout.CursorPos.y + layout.CurrLineTextBaseOffset };
        const ImRect bounds{ position, { position.x + ImMin( size.x, ImMax( ImGui::GetContentRegionAvail().x, 1.0f ) ), position.y + size.y } };
        ImGui::ItemSize( bounds.GetSize(), 0.0f );
        ImGui::ItemAdd( bounds, 0 );
        return bounds;
    }

    auto FittedText( const core::cstr text ) -> void {
        const auto size{ ImGui::CalcTextSize( text ) };
        const bool isCut{ size.x > ImGui::GetContentRegionAvail().x };
        const auto bounds{ PlaceFittedText( size ) };
        DrawFittedText( *ImGui::GetWindowDrawList(), text, size, bounds.Min, isCut ? bounds.GetWidth() : size.x );

        if ( isCut ) {
            TooltipText( text );
        }
    }

    auto StrongText( const core::cstr text ) -> void {
        if ( auto *font{ ImGuiService::Get()->GetStrongFont() } ) {
            const ImGuiScopedTextFont strong{ font, ImGui::GetStyle().FontSizeBase };
            FittedText( text );
            return;
        }

        // The family has no such weight, so a second copy beside the first makes the strokes wider.
        static constexpr float kStroke{ 0.03f }; /**< in font sizes */

        const float stroke{ ImGui::GetFontSize() * kStroke };
        const auto start{ ImGui::GetCurrentWindow()->DC.CursorPos };
        FittedText( text );
        const auto size{ ImGui::CalcTextSize( text ) };
        const auto bounds{ ImRect{ ImGui::GetItemRectMin(), ImGui::GetItemRectMax() } };
        DrawFittedText( *ImGui::GetWindowDrawList(), text, size, { start.x + stroke, bounds.Min.y }, bounds.GetWidth() + 1.0f );
    }

    auto BeginStrip( const core::cstr id, const ImVec2 &size, const ImVec2 &padding, const ImGuiChildFlags flags ) -> bool {
        // Right below the tab of its panel a strip has the panel's color, so that the tab goes over into it.
        const auto *window{ ImGui::GetCurrentWindow() };
        const bool isPanel{ window->DockIsActive || !( window->Flags & ImGuiWindowFlags_ChildWindow ) };
        const bool isHead{ isPanel && size.x == 0.0f && window->DC.CursorPos.y <= window->DC.CursorStartPos.y };

        const ImGuiScopedStyleVar inset{ ImGuiStyleVar_WindowPadding, padding };
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( isHead ? ImGuiCol_WindowBg : ImGuiCol_Tab ) );
        const bool isVisible{ ImGui::BeginChild( id, size, flags | ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleColor();
        return isVisible;
    }

    auto Header( const core::cstr id, const core::cstr name, const ImGuiTreeNodeFlags flags ) -> bool {
        return ImGui::TreeNodeEx( id, ImGuiTreeNodeFlags_CollapsingHeader | flags, "%s", name );
    }

    auto Section( const core::cstr nameKey, const bool isOpenAtFirst ) -> bool {
        ImGui::Spacing();
        return Header( nameKey, MKT_LOC( nameKey ).c_str(), isOpenAtFirst ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None );
    }

    // Keeps a column free for the tick. ImGui draws its own tick at the other end, in the color of the text.
    static constexpr core::cstr kTickSpace{ "     " };

    auto BeginMenu( const core::cstr label, const bool isEnabled ) -> bool {
        static constexpr float kLeastWidth{ 13.0f }; /**< in font sizes */

        ImGui::SetNextWindowSizeConstraints( { ImGui::GetFontSize() * kLeastWidth, 0.0f }, { FLT_MAX, FLT_MAX } );
        const bool isInBar{ ImGui::GetCurrentWindow()->DC.LayoutType == ImGuiLayoutType_Horizontal };
        return ImGui::BeginMenuEx( label, isInBar ? nullptr : kTickSpace, isEnabled );
    }

    auto MenuItem( const core::cstr label, const core::cstr shortcut, const bool isTicked, const bool isEnabled ) -> bool {
        // In font sizes, so that the tick stands in the middle of a line.
        static constexpr float kTickSize{ 0.72f };

        const auto start{ ImGui::GetCursorScreenPos() };
        const bool isPressed{ ImGui::MenuItemEx( label, kTickSpace, shortcut, false, isEnabled ) };

        if ( isTicked && ImGui::IsItemVisible() ) {
            const float size{ ImGui::GetFontSize() * kTickSize };
            const ImVec2 position{ start.x, start.y + ( ImGui::GetTextLineHeight() - size ) * 0.5f };
            ImGui::RenderCheckMark( ImGui::GetWindowDrawList(), position, ImGui::GetColorU32( GetColor( ThemeColor::eAccent ) ), size );
        }

        return isPressed;
    }

    auto MenuItem( const core::cstr label, const core::cstr shortcut, bool *isTicked, const bool isEnabled ) -> bool {
        if ( !MenuItem( label, shortcut, isTicked && *isTicked, isEnabled ) ) {
            return false;
        }

        if ( isTicked ) {
            *isTicked = !*isTicked;
        }

        return true;
    }

    auto BeginDropdown( const core::cstr id, const core::cstr shown, const ImGuiComboFlags flags ) -> bool {
        // In font sizes.
        static constexpr float kChevronSize{ 0.22f };
        static constexpr float kChevronWeight{ 0.09f };

        // The list opens in a window of its own, so what belongs to the field is kept before.
        const auto &style{ ImGui::GetStyle() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + ImGui::CalcItemWidth(), minimum.y + ImGui::GetFrameHeight() };
        const auto color{ ImGui::GetColorU32( ImGuiCol_Text ) };
        const bool isOpen{ ImGui::BeginCombo( id, "", flags | ImGuiComboFlags_NoArrowButton ) };

        const float size{ ImGui::GetFontSize() * kChevronSize };
        const ImVec2 tip{ maximum.x - style.FramePadding.x - size * 1.5f, ( minimum.y + maximum.y + size ) * 0.5f };
        const eastl::array<ImVec2, 3> chevron{ ImVec2{ tip.x - size, tip.y - size }, tip, ImVec2{ tip.x + size, tip.y - size } };
        draw->AddPolyline( chevron.data(), static_cast<int>( chevron.size() ), color, ImGui::GetFontSize() * kChevronWeight );

        const auto textSize{ ImGui::CalcTextSize( shown ) };
        const float left{ minimum.x + style.FramePadding.x };
        const float room{ ImMax( tip.x - size - style.ItemInnerSpacing.x - left, 1.0f ) };
        DrawFittedText( *draw, shown, textSize, { left, minimum.y + style.FramePadding.y }, room );
        return isOpen;
    }

    auto IconButton( core::cstr id, core::cstr icon, ImVec2 size ) -> bool {
        ImGui::PushID( id );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{ 0.0f, 0.0f } );
        const bool clicked{ ImGui::Button( "##Icon", size ) };
        ImGui::PopStyleVar();

        if ( ImGui::IsItemVisible() ) {
            DrawCenteredIcon( icon, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        }

        ImGui::PopID();
        return clicked;
    }

    auto ToggleIconButton( core::cstr id, core::cstr icon, bool selected, ImVec2 size ) -> bool {
        // As a ticked box: dark, with the mark in the accent.
        if ( selected ) {
            const auto fill{ ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) };
            ImGui::PushStyleColor( ImGuiCol_Button, fill );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, fill );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, fill );
            ImGui::PushStyleColor( ImGuiCol_Text, GetColor( ThemeColor::eAccent ) );
        }

        const bool clicked{ IconButton( id, icon, size ) };

        if ( selected ) {
            ImGui::PopStyleColor( 4 );
        }

        SetCursorHandOnLastItemHovered();
        return clicked;
    }

    // Layout: frame padding | icon | inner spacing | label | frame padding, in the middle of a wider button.
    auto IconLabelButtonWidth( core::cstr icon, eastl::string_view label ) -> float {
        const auto &style{ ImGui::GetStyle() };
        const float iconWidth{ ImGui::CalcTextSize( icon ).x };
        const float labelWidth{ ImGui::CalcTextSize( label.data(), label.data() + label.size() ).x };

        return style.FramePadding.x + iconWidth + style.ItemInnerSpacing.x + labelWidth + style.FramePadding.x;
    }

    auto IconLabelButton( core::cstr id, core::cstr icon, eastl::string_view label, bool selected, ImVec2 size,
        const eastl::optional<ImVec4> &iconColor ) -> bool {
        const auto &style{ ImGui::GetStyle() };
        const ImVec2 frame{ size.x > 0.0f ? size.x : IconLabelButtonWidth( icon, label ), size.y };

        PushSelectedButtonColors( selected );
        ImGui::PushID( id );
        const bool clicked{ ImGui::Button( "##IconLabel", frame ) };
        ImGui::PopID();
        PopSelectedButtonColors( selected );

        if ( ImGui::IsItemVisible() ) {
            const auto min{ ImGui::GetItemRectMin() };
            const auto max{ ImGui::GetItemRectMax() };
            const float room{ glm::max( frame.x - IconLabelButtonWidth( icon, label ), 0.0f ) };
            const float iconLeft{ min.x + room * 0.5f + style.FramePadding.x };
            const float iconRight{ iconLeft + ImGui::CalcTextSize( icon ).x };
            ImGui::PushStyleColor( ImGuiCol_Text, iconColor.value_or( ImGui::GetStyleColorVec4( ImGuiCol_Text ) ) );
            DrawCenteredIcon( icon, ImVec2{ iconLeft, min.y }, ImVec2{ iconRight, max.y } );
            ImGui::PopStyleColor();

            const ImVec2 labelOrigin{ iconRight + style.ItemInnerSpacing.x, ( min.y + max.y - ImGui::GetFontSize() ) * 0.5f };
            ImGui::GetWindowDrawList()->AddText( labelOrigin, ImGui::GetColorU32( ImGuiCol_Text ), label.data(), label.data() + label.size() );
        }

        SetCursorHandOnLastItemHovered();
        return clicked;
    }

    auto FadingImageButton( core::cstr id, ImTextureRef texture, ImVec2 imageSize,
        ImVec2 uv0, ImVec2 uv1, ImVec4 background, ImVec4 tint, float fadeDuration ) -> bool {
        auto* window{ ImGui::GetCurrentWindow() };

        if ( window->SkipItems ) {
            return false;
        }

        const auto& style{ ImGui::GetStyle() };
        const auto padding{ style.FramePadding };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImRect bounds{ minimum, { minimum.x + imageSize.x + padding.x * 2.0f, minimum.y + imageSize.y + padding.y * 2.0f } };
        const ImGuiID buttonID{ window->GetID( id ) };
        ImGui::ItemSize( bounds );

        if ( !ImGui::ItemAdd( bounds, buttonID ) ) {
            return false;
        }

        bool hovered{}, held{};
        const bool pressed{ ImGui::ButtonBehavior( bounds, buttonID, &hovered, &held ) };
        const auto& context{ *ImGui::GetCurrentContext() };
        const bool disabled{ ( context.LastItemData.ItemFlags & ImGuiItemFlags_Disabled ) != 0 };
        const bool keyboardFocus{ context.NavCursorVisible && ImGui::IsItemFocused() };
        const float target{ !disabled && ( hovered || held || keyboardFocus ) ? 1.0f : 0.0f };

        // Window-owned state follows the scoped button ID, not a transient texture descriptor.
        auto* storage{ ImGui::GetStateStorage() };
        const ImGuiID fadeID{ ImHashStr( "ImageButtonFade", 0, buttonID ) };
        const ImGuiID frameID{ ImHashStr( "ImageButtonFadeFrame", 0, buttonID ) };
        const int frame{ ImGui::GetFrameCount() };
        const int previousFrame{ storage->GetInt( frameID, -2 ) };
        float fade{ previousFrame == frame - 1 || previousFrame == frame ? storage->GetFloat( fadeID ) : 0.0f };

        if ( previousFrame != frame ) {
            const float step{ fadeDuration > 0.0f ? ImGui::GetIO().DeltaTime / fadeDuration : 1.0f };
            fade = target > fade ? ImMin( target, fade + step ) : ImMax( target, fade - step );
            storage->SetFloat( fadeID, fade );
            storage->SetInt( frameID, frame );
        }

        auto frameColor{ style.Colors[held ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered] };
        frameColor.w *= fade;
        ImGui::RenderFrame( bounds.Min, bounds.Max, ImGui::GetColorU32( frameColor ), false, style.FrameRounding );
        const ImVec2 imageMin{ bounds.Min.x + padding.x, bounds.Min.y + padding.y };
        const ImVec2 imageMax{ bounds.Max.x - padding.x, bounds.Max.y - padding.y };

        if ( background.w > 0.0f ) {
            window->DrawList->AddRectFilled( imageMin, imageMax, ImGui::GetColorU32( background ) );
        }

        const float rounding{ ImMax( style.FrameRounding - ImMax( padding.x, padding.y ), style.ImageRounding ) };
        window->DrawList->AddImageRounded( texture, imageMin, imageMax, uv0, uv1, ImGui::GetColorU32( tint ), rounding );
        ImGui::RenderNavCursor( bounds, buttonID );
        return pressed;
    }

    auto ToolbarIconButton( core::cstr id, core::cstr icon, core::cstr tooltip ) -> bool {
        const float extent{ ImGui::GetFrameHeight() + 4.0f };
        return ToolbarButton( id, icon, tooltip, { extent, extent } );
    }

    auto ToolbarButton( core::cstr id, core::cstr label, core::cstr tooltip, ImVec2 size ) -> bool {
        ImGui::PushID( id );
        // Flat toolbar treatment: no border, shadow or resting background.
        // Low-opacity theme text provides a subtle, readable hover/press tint.
        const ImVec4 tint{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 3.0f );
        ImGui::PushStyleColor( ImGuiCol_Button, { 0, 0, 0, 0 } );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, { tint.x, tint.y, tint.z, 0.10f } );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, { tint.x, tint.y, tint.z, 0.18f } );
        const bool clicked{ ImGui::Button( label, size ) };
        ImGui::PopStyleColor( 3 );
        ImGui::PopStyleVar( 2 );
        SetCursorHandOnLastItemHovered();

        TooltipText( tooltip );

        ImGui::PopID();
        return clicked;
    }

    auto AccentButton( core::cstr label, ImVec2 size ) -> bool {
        ImGui::PushStyleColor( ImGuiCol_Button, ImGui::GetStyleColorVec4( ImGuiCol_Header ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4( ImGuiCol_HeaderHovered ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4( ImGuiCol_HeaderActive ) );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        const bool pressed{ ImGui::Button( label, size ) };
        ImGui::PopStyleVar();
        ImGui::PopStyleColor( 3 );
        return pressed;
    }

    auto DangerButton( core::cstr label, ImVec2 size ) -> bool {
        // A soft red mixed into the theme's own button colour, more of it per state. Mixed rather
        // than drawn see-through, so the button looks the same on a panel, a selected row or a popup.
        static constexpr ImVec4 kRed{ 0.85f, 0.45f, 0.45f, 1.0f };
        static constexpr core::f32 kIdleTint{ 0.18f };
        static constexpr core::f32 kHoveredTint{ 0.30f };
        static constexpr core::f32 kActiveTint{ 0.40f };
        static constexpr ImVec4 kText{ 0.95f, 0.76f, 0.76f, 1.0f };

        const ImVec4 base{ ImGui::GetStyleColorVec4( ImGuiCol_Button ) };
        const auto tint = [&base]( core::f32 amount ) {
            return ImVec4{ base.x + ( kRed.x - base.x ) * amount, base.y + ( kRed.y - base.y ) * amount,
                base.z + ( kRed.z - base.z ) * amount, 1.0f };
        };

        ImGui::PushStyleColor( ImGuiCol_Button, tint( kIdleTint ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, tint( kHoveredTint ) );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, tint( kActiveTint ) );
        ImGui::PushStyleColor( ImGuiCol_Text, kText );
        const bool pressed{ ImGui::Button( label, size ) };
        ImGui::PopStyleColor( 4 );
        return pressed;
    }

    auto CircleInt( eastl::string_view id, core::i32* value, core::i32 min, core::i32 max ) -> bool {
        if ( value == nullptr || min >= max ) {
            return false;
        }

        constexpr float radius{ 8.0f };
        constexpr float trackHeight{ 4.0f };
        constexpr float inputWidth{ 80.0f };
        constexpr float labelWidth{ 110.0f };
        constexpr float rightPadding{ 8.0f };

        const bool showLabel{ id.find( '#' ) == eastl::string_view::npos };
        const bool showInput{ id.find( '#' ) != eastl::string_view::npos };

        const int columns{
            1 + static_cast<int>( showLabel ) + static_cast<int>( showInput )
        };

        // Nested in property tables, the slider adds no vertical padding of its own: the row's
        // height is the frame plus the outer table's padding.
        const ImGuiScopedStyleVar cellPadding{ ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetStyle().CellPadding.x, 0.0f } };

        ImGui::PushID( id.data(), id.data() + id.size() );

        bool changed{ false };

        if ( ImGui::BeginTable(
                 "##CircleIntTable",
                 columns,
                 ImGuiTableFlags_SizingStretchProp |
                     ImGuiTableFlags_NoSavedSettings ) ) {
            if ( showLabel ) {
                ImGui::TableSetupColumn(
                    "Label",
                    ImGuiTableColumnFlags_WidthFixed,
                    labelWidth );
            }

            ImGui::TableSetupColumn(
                "Slider",
                ImGuiTableColumnFlags_WidthStretch,
                1.0f );

            if ( showInput ) {
                ImGui::TableSetupColumn(
                    "Input",
                    ImGuiTableColumnFlags_WidthFixed,
                    inputWidth );
            }

            ImGui::TableNextRow();

            // Optional label
            if ( showLabel ) {
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( id.data(), id.data() + id.size() );
            }

            // Slider
            ImGui::TableNextColumn();

            const float width{
                std::max(
                    radius * 2.0f + 1.0f,
                    ImGui::GetContentRegionAvail().x -
                        ( showInput ? 0.0f : rightPadding ) )
            };

            const float height{ ImGui::GetFrameHeight() };
            const ImVec2 pos{ ImGui::GetCursorScreenPos() };

            ImGui::InvisibleButton( "##slider", ImVec2{ width, height } );

            const float x0{ pos.x + radius };
            const float x1{ pos.x + width - radius };
            const float cy{ pos.y + height * 0.5f };

            const bool active{ ImGui::IsItemActive() };

            if ( active && ImGui::IsMouseDown( 0 ) ) {
                const float t{ std::clamp(
                    ( ImGui::GetIO().MousePos.x - x0 ) / ( x1 - x0 ),
                    0.0f, 1.0f ) };

                const core::i32 next{
                    static_cast<core::i32>( std::round(
                        std::lerp(
                            static_cast<double>( min ),
                            static_cast<double>( max ),
                            static_cast<double>( t ) ) ) )
                };

                changed = next != *value;
                *value = next;
            }

            const float t{ std::clamp(
                static_cast<float>(
                    ( static_cast<double>( *value ) - min ) /
                    ( static_cast<double>( max ) - min ) ),
                0.0f, 1.0f ) };

            const float knobX{ std::lerp( x0, x1, t ) };

            ImDrawList* draw{ ImGui::GetWindowDrawList() };

            // Background track
            draw->AddRectFilled(
                ImVec2{ x0, cy - trackHeight * 0.5f },
                ImVec2{ x1, cy + trackHeight * 0.5f },
                ImGui::GetColorU32( ImGuiCol_FrameBg ),
                trackHeight * 0.5f );

            // Filled track
            if ( knobX > x0 ) {
                draw->AddRectFilled(
                    ImVec2{ x0, cy - trackHeight * 0.5f },
                    ImVec2{ knobX, cy + trackHeight * 0.5f },
                    ImGui::GetColorU32( ImGuiCol_SliderGrab ),
                    trackHeight * 0.5f );
            }

            // Circular handle
            draw->AddCircleFilled(
                ImVec2{ knobX, cy },
                radius,
                ImGui::GetColorU32(
                    active
                        ? ImGuiCol_SliderGrabActive
                        : ImGuiCol_SliderGrab ) );

            // Optional integer input
            if ( showInput ) {
                ImGui::TableNextColumn();

                ImGui::SetNextItemWidth(
                    std::max(
                        1.0f,
                        ImGui::GetContentRegionAvail().x - rightPadding ) );

                if ( ImGui::InputInt( "##input", value, 0, 0 ) ) {
                    *value = std::clamp( *value, min, max );
                    changed = true;
                }
            }

            ImGui::EndTable();
        }

        ImGui::PopID();
        return changed;
    }

    auto CircleSlider( eastl::string_view id, core::f32* value, core::f32 min, core::f32 max, eastl::string_view format, bool clampInput,
        bool logarithmic ) -> bool {
        if ( value == nullptr || min >= max ) {
            return false;
        }

        // Track position t in [0, 1]: linear, or u = log( 1 + v - min ) / log( 1 + max - min ).
        const float logSpan{ std::log1p( max - min ) };
        const auto toValue{ [&]( const float t ) {
            return logarithmic ? min + std::expm1( t * logSpan ) : std::lerp( min, max, t );
        } };
        const auto toTrack{ [&]( const float v ) {
            return logarithmic ? std::log1p( std::max( v - min, 0.0f ) ) / logSpan : ( v - min ) / ( max - min );
        } };

        constexpr float radius{ 8.0f };
        constexpr float trackHeight{ 4.0f };
        constexpr float inputWidth{ 80.0f };
        constexpr float labelWidth{ 110.0f };

        // Match ImGui labels: display the text before ##, retaining the full ID.
        const auto label{ id.substr( 0, id.find( "##" ) ) };
        const bool showLabel{ !label.empty() };
        const bool showInput{ !format.empty() };

        const int columns{
            1 + static_cast<int>( showLabel ) + static_cast<int>( showInput )
        };

        // Nested in property tables, the slider adds no vertical padding of its own: the row's
        // height is the frame plus the outer table's padding.
        const ImGuiScopedStyleVar cellPadding{ ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetStyle().CellPadding.x, 0.0f } };

        ImGui::PushID( id.data(), id.data() + id.size() );

        bool changed{ false };

        if ( ImGui::BeginTable(
                 "##CircleSliderTable",
                 columns,
                 ImGuiTableFlags_SizingStretchProp |
                     ImGuiTableFlags_NoSavedSettings ) ) {
            if ( showLabel ) {
                ImGui::TableSetupColumn(
                    "Label",
                    ImGuiTableColumnFlags_WidthFixed,
                    labelWidth );
            }

            ImGui::TableSetupColumn(
                "Slider",
                ImGuiTableColumnFlags_WidthStretch,
                1.0f );

            if ( showInput ) {
                ImGui::TableSetupColumn(
                    "Input",
                    ImGuiTableColumnFlags_WidthFixed,
                    inputWidth );
            }

            ImGui::TableNextRow();

            // Optional label column
            if ( showLabel ) {
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( label.data(), label.data() + label.size() );
            }

            // Slider column
            ImGui::TableNextColumn();

            const float width{
                std::max(
                    radius * 2.0f + 1.0f,
                    ImGui::GetContentRegionAvail().x )
            };

            const float height{ ImGui::GetFrameHeight() };
            const ImVec2 pos{ ImGui::GetCursorScreenPos() };

            ImGui::InvisibleButton( "##slider", ImVec2{ width, height } );

            const float x0{ pos.x + radius };
            const float x1{ pos.x + width - radius };
            const float cy{ pos.y + height * 0.5f };

            const bool active{ ImGui::IsItemActive() };

            if ( active && ImGui::IsMouseDown( 0 ) ) {
                const float t{ std::clamp(
                    ( ImGui::GetIO().MousePos.x - x0 ) / ( x1 - x0 ),
                    0.0f, 1.0f ) };

                const float next{ toValue( t ) };
                changed = next != *value;
                *value = next;
            }

            const float t{ std::clamp( toTrack( *value ), 0.0f, 1.0f ) };

            const float knobX{ std::lerp( x0, x1, t ) };

            ImDrawList* draw{ ImGui::GetWindowDrawList() };

            // Background track
            draw->AddRectFilled(
                ImVec2{ x0, cy - trackHeight * 0.5f },
                ImVec2{ x1, cy + trackHeight * 0.5f },
                ImGui::GetColorU32( ImGuiCol_FrameBg ),
                trackHeight * 0.5f );

            // Filled track
            if ( knobX > x0 ) {
                draw->AddRectFilled(
                    ImVec2{ x0, cy - trackHeight * 0.5f },
                    ImVec2{ knobX, cy + trackHeight * 0.5f },
                    ImGui::GetColorU32( ImGuiCol_SliderGrab ),
                    trackHeight * 0.5f );
            }

            // Circular handle
            draw->AddCircleFilled(
                ImVec2{ knobX, cy },
                radius,
                ImGui::GetColorU32(
                    active
                        ? ImGuiCol_SliderGrabActive
                        : ImGuiCol_SliderGrab ) );

            // Optional numeric input column
            if ( showInput ) {
                ImGui::TableNextColumn();
                constexpr float rightPadding{ 8.0f };
                ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - rightPadding );

                const eastl::string fmt{ format.data(), format.size() };

                if ( ImGui::InputFloat(
                         "##input",
                         value,
                         0.0f,
                         0.0f,
                         fmt.c_str() ) ) {
                    if ( clampInput ) {
                        *value = std::clamp( *value, min, max );
                    }

                    changed = true;
                }
            }

            ImGui::EndTable();
        }

        ImGui::PopID();
        return changed;
    }

    auto FormatMediaTime( core::f64 seconds, core::f64 duration ) -> eastl::string {
        static constexpr core::i64 kSecondsPerMinute{ 60 };
        static constexpr core::i64 kSecondsPerHour{ 3600 };

        const auto whole{ static_cast<core::i64>( std::max( seconds, 0.0 ) ) };
        const auto hours{ whole / kSecondsPerHour };
        const auto minutes{ ( whole % kSecondsPerHour ) / kSecondsPerMinute };
        const auto rest{ whole % kSecondsPerMinute };

        return duration >= static_cast<core::f64>( kSecondsPerHour ) ? string::Format( "{}:{:02}:{:02}", hours, minutes, rest )
                                                                      : string::Format( "{:02}:{:02}", hours * kSecondsPerMinute + minutes, rest );
    }

    auto MediaTimeline( core::cstr id, core::f64 &seconds, core::f64 duration ) -> bool {
        // The track thickens and the handle grows while the pointer is over it, as media players do.
        static constexpr float kTrackHeight{ 4.0f };
        static constexpr float kHoveredTrackHeight{ 6.0f };
        static constexpr float kHandleRadius{ 6.0f };
        static constexpr float kHoveredHandleRadius{ 8.0f };

        // One row: position, track, length. Both labels take the length's width, so the track
        // keeps its size as the position's digits change.
        const bool playable{ duration > 0.0 };
        const auto position{ FormatMediaTime( playable ? seconds : 0.0, duration ) };
        const auto length{ FormatMediaTime( duration, duration ) };
        const float labelWidth{ ImGui::CalcTextSize( length.c_str() ).x };
        const float spacing{ ImGui::GetStyle().ItemInnerSpacing.x };
        const float width{ std::max( ImGui::GetContentRegionAvail().x, labelWidth * 2.0f + spacing * 2.0f + kHoveredHandleRadius * 4.0f ) };
        const float height{ ImGui::GetFrameHeight() };
        const ImVec2 origin{ ImGui::GetCursorScreenPos() };
        const float trackLeft{ origin.x + labelWidth + spacing };
        const float trackRight{ origin.x + width - labelWidth - spacing };

        ImGui::PushID( id );
        ImGui::Dummy( ImVec2{ trackLeft - origin.x, height } );
        ImGui::SameLine( 0.0f, 0.0f );
        // Only the track takes input; the labels beside it are decoration.
        ImGui::InvisibleButton( "##track", ImVec2{ trackRight - trackLeft, height } );
        const bool hovered{ playable && ImGui::IsItemHovered() };
        const bool active{ playable && ImGui::IsItemActive() };
        ImGui::SameLine( 0.0f, 0.0f );
        ImGui::Dummy( ImVec2{ origin.x + width - trackRight, height } );
        ImGui::PopID();

        // The handle's centre travels between the ends, so it never pokes out of the track's space.
        const float x0{ trackLeft + kHoveredHandleRadius };
        const float x1{ trackRight - kHoveredHandleRadius };
        const float centerY{ origin.y + height * 0.5f };
        const auto toTime{ [&]( float x ) {
            return static_cast<core::f64>( std::clamp( ( x - x0 ) / ( x1 - x0 ), 0.0f, 1.0f ) ) * duration;
        } };

        bool changed{};

        if ( active ) {
            const auto next{ toTime( ImGui::GetIO().MousePos.x ) };
            changed = next != seconds;
            seconds = next;
        }

        const float progress{ playable ? static_cast<float>( std::clamp( seconds / duration, 0.0, 1.0 ) ) : 0.0f };
        const float handleX{ std::lerp( x0, x1, progress ) };
        const bool emphasized{ hovered || active };
        const float halfTrack{ ( emphasized ? kHoveredTrackHeight : kTrackHeight ) * 0.5f };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( { x0, centerY - halfTrack }, { x1, centerY + halfTrack }, ImGui::GetColorU32( ImGuiCol_FrameBg ), halfTrack );

        if ( handleX > x0 ) {
            draw->AddRectFilled( { x0, centerY - halfTrack }, { handleX, centerY + halfTrack }, ImGui::GetColorU32( ImGuiCol_SliderGrab ), halfTrack );
        }

        if ( playable ) {
            draw->AddCircleFilled( { handleX, centerY }, emphasized ? kHoveredHandleRadius : kHandleRadius,
                ImGui::GetColorU32( active ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab ) );
        }

        // Position right-aligned against the track's start, length left-aligned after its end.
        const float labelY{ centerY - ImGui::GetTextLineHeight() * 0.5f };
        const auto labelColor{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        draw->AddText( { trackLeft - spacing - ImGui::CalcTextSize( position.c_str() ).x, labelY }, labelColor, position.c_str() );
        draw->AddText( { trackRight + spacing, labelY }, labelColor, length.c_str() );

        if ( hovered && !active ) {
            ImGui::SetTooltip( "%s", FormatMediaTime( toTime( ImGui::GetIO().MousePos.x ), duration ).c_str() );
        }

        return changed;
    }

    auto PlacedButton( const core::cstr id, const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        auto *window{ ImGui::GetCurrentWindow() };

        if ( window->SkipItems ) {
            return;
        }

        const ImRect box{ minimum, maximum };
        const auto item{ window->GetID( id ) };

        // As InvisibleButton does, without ItemSize, which is what would move the cursor.
        if ( !ImGui::ItemAdd( box, item, nullptr, ImGuiItemFlags_NoNav ) ) {
            return;
        }

        bool isHovered{};
        bool isHeld{};
        ImGui::ButtonBehavior( box, item, &isHovered, &isHeld );
    }

    auto ToggleButton(
        core::cstr label,
        bool state,
        bool handOnHover,
        ImVec2 size,
        core::f32 alpha,
        core::f32 pressedAlpha,
        ImGuiButtonFlags buttonFlags,
        ImGuiCol activeColor ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( state ) {
            ImVec4 color{ ImGui::GetStyle().Colors[activeColor] };

            color.w = pressedAlpha;
            ImGui::PushStyleColor( ImGuiCol_Button, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
        }
        else {
            ImVec4 color{ ImGui::GetStyle().Colors[ImGuiCol_Button] };
            ImVec4 hoveredColor{ ImGui::GetStyle().Colors[ImGuiCol_ButtonHovered] };
            color.w = alpha;
            hoveredColor.w = pressedAlpha;
            ImGui::PushStyleColor( ImGuiCol_Button, color );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, hoveredColor );
            color.w = pressedAlpha;
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, color );
        }

        const bool clicked{ ImGui::ButtonEx( label, size, buttonFlags ) };

        if ( handOnHover ) {
            SetCursorHandOnLastItemHovered();
        }

        ImGui::PopStyleColor( 3 );

        return clicked;
    }

}// namespace mikoto::imgui::widget
