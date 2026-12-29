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

#include <imgui.h>

#include <fmt/format.h>

#include <glm/common.hpp>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Platform/ActionManager.hh>
#include <Platform/InputSystem.hh>

#include <Text/LocalizationService.hh>

#include <Application/InputActionsEditor.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    // A stick or trigger counts as pressed for capture past this much of its range.
    static constexpr core::f32 kCaptureAxisThreshold{ 0.5f };
    static constexpr core::f32 kScaleStep{ 0.05f };
    static constexpr core::f32 kScaleLimit{ 10.0f };

    // In font sizes.
    static constexpr core::f32 kNameWidth{ 12.0f };
    static constexpr core::f32 kMenuWidth{ 16.0f };

    static constexpr const char *kGamepadButtonNames[]{ "South", "East", "West", "North", "Back", "Guide", "Start", "Left Stick", "Right Stick",
        "Left Shoulder", "Right Shoulder", "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right" };
    static constexpr const char *kGamepadAxisNames[]{ "Left X", "Left Y", "Right X", "Right Y", "Left Trigger", "Right Trigger" };

    template<core::usize Count>
    static auto NameOf( const char *const ( &names )[Count], core::i32 index ) -> eastl::string {
        return index >= 0 && static_cast<core::usize>( index ) < Count ? eastl::string{ names[index] } : eastl::string{ "?" };
    }

    auto InputActionsEditor::DescribeControl( const platform::InputBinding &binding ) -> eastl::string {
        switch ( binding.mKind ) {
            case platform::InputControlKind::eKey:
                return platform::ShortcutKey{ .key = static_cast<platform::KeyCode>( binding.mControl ) }.GetName();
            case platform::InputControlKind::eMouseButton:
                return fmt::format( "Mouse {}", binding.mControl + 1 ).c_str();
            case platform::InputControlKind::eGamepadButton:
                return ( "Gamepad " + NameOf( kGamepadButtonNames, binding.mControl ) );
            case platform::InputControlKind::eGamepadAxis:
                return ( "Gamepad " + NameOf( kGamepadAxisNames, binding.mControl ) );
        }

        return {};
    }

    // Keys first, then mouse buttons, then the first gamepad's buttons and axes.
    auto InputActionsEditor::CaptureControl() -> eastl::optional<platform::InputBinding> {
        auto *input{ platform::InputSystem::GetPtr() };

        if ( input == nullptr ) {
            return eastl::nullopt;
        }

        for ( core::i32 key{}; key <= MKT_KEY_MENU; ++key ) {
            if ( input->WasKeyPressedThisFrame( static_cast<platform::KeyCode>( key ) ) ) {
                return platform::InputBinding{ .mKind = platform::InputControlKind::eKey, .mControl = key };
            }
        }

        for ( core::i32 button{}; button <= MKT_MOUSE_BUTTON_LAST; ++button ) {
            if ( input->WasMouseButtonPressedThisFrame( static_cast<platform::MouseButton>( button ) ) ) {
                return platform::InputBinding{ .mKind = platform::InputControlKind::eMouseButton, .mControl = button };
            }
        }

        const auto gamepad{ input->GetGamepadID( 0 ) };

        for ( core::i32 button{}; gamepad && button < static_cast<core::i32>( platform::GamepadButton::eCount ); ++button ) {
            if ( input->WasGamepadButtonPressedThisFrame( *gamepad, static_cast<platform::GamepadButton>( button ) ) ) {
                return platform::InputBinding{ .mKind = platform::InputControlKind::eGamepadButton, .mControl = button };
            }
        }

        for ( core::i32 axis{}; gamepad && axis < static_cast<core::i32>( platform::GamepadAxis::eCount ); ++axis ) {
            const auto value{ input->GetGamepadAxis( *gamepad, static_cast<platform::GamepadAxis>( axis ) ) };

            if ( glm::abs( value ) >= kCaptureAxisThreshold ) {
                return platform::InputBinding{ .mKind = platform::InputControlKind::eGamepadAxis, .mControl = axis, .mScale = glm::sign( value ) };
            }
        }

        return eastl::nullopt;
    }

    auto InputActionsEditor::DrawBindings( platform::InputAction &action, const core::usize index ) -> bool {
        const auto &style{ ImGui::GetStyle() };
        const auto right{ ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x };
        eastl::optional<core::usize> removed{};
        bool changed{};

        for ( core::usize binding{}; binding < action.mBindings.size(); ++binding ) {
            auto &control{ action.mBindings[binding] };
            const bool isCapturing{ mCapture && mCapture->mAction == index && mCapture->mBinding == binding };
            const auto name{ isCapturing ? MKT_LOC( "preferences_input_press" ) : eastl::string{ fmt::format( "{}   {:g}", DescribeControl( control ).c_str(), control.mScale ).c_str() } };
            const auto width{ ImGui::CalcTextSize( name.c_str() ).x + style.FramePadding.x * 2.0f };

            // As many in a line as fit.
            if ( binding > 0 && ImGui::GetItemRectMax().x + style.ItemInnerSpacing.x + width <= right ) {
                ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            }

            ImGui::PushID( static_cast<int>( binding ) );

            if ( ImGui::Button( ( name + "###Control" ).c_str() ) ) {
                ImGui::OpenPopup( "Settings" );
            }

            ImGui::SetNextWindowSize( { ImGui::GetFontSize() * kMenuWidth, 0.0f } );

            if ( ImGui::BeginPopup( "Settings" ) ) {
                // Press it, then the control: keyboard, mouse or the first gamepad.
                if ( ImGui::Button( MKT_LOC( "preferences_input_other_control" ).c_str(), { -1.0f, 0.0f } ) ) {
                    mCapture = Capture{ .mAction = index, .mBinding = binding };
                    ImGui::CloseCurrentPopup();
                }

                changed |= ImGui::DragFloat( PropertyLabel( imgui::widget::LocalizedLabel( "preferences_input_scale" ) ).c_str(), &control.mScale, kScaleStep, -kScaleLimit, kScaleLimit, "%.2f" );

                if ( ImGui::Button( MKT_LOC( "preferences_input_remove" ).c_str(), { -1.0f, 0.0f } ) ) {
                    removed = binding;
                    ImGui::CloseCurrentPopup();
                }

                ImGui::EndPopup();
            }

            ImGui::PopID();
        }

        const auto size{ ImGui::GetFrameHeight() };

        if ( !action.mBindings.empty() && ImGui::GetItemRectMax().x + style.ItemInnerSpacing.x + size <= right ) {
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
        }

        if ( imgui::widget::IconButton( "Add", ICON_MD_ADD, { size, size } ) ) {
            action.mBindings.push_back( {} );
            mCapture = Capture{ .mAction = index, .mBinding = action.mBindings.size() - 1 };
            changed = true;
        }

        imgui::widget::TooltipText( MKT_LOC( "preferences_input_add_binding" ) );

        if ( removed ) {
            action.mBindings.erase( action.mBindings.begin() + *removed );
            mCapture.reset();
            changed = true;
        }

        return changed;
    }

    auto InputActionsEditor::Draw( const platform::InputActionMap &actions, bool editable ) -> eastl::optional<platform::InputActionMap> {
        auto edited{ actions };
        bool changed{};

        ImGui::BeginDisabled( !editable );

        if ( mCapture && editable ) {
            if ( const auto control{ CaptureControl() } ) {
                auto list{ edited.GetActions() };

                if ( mCapture->mAction < list.size() && mCapture->mBinding < list[mCapture->mAction].mBindings.size() ) {
                    list[mCapture->mAction].mBindings[mCapture->mBinding] = *control;
                    changed = true;
                }

                mCapture.reset();
            }
        }

        eastl::optional<core::usize> removedAction{};
        const auto size{ ImGui::GetFrameHeight() };

        if ( ImGui::BeginTable( "Actions", 3, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX ) ) {
            ImGui::TableSetupColumn( "Name", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * kNameWidth );
            ImGui::TableSetupColumn( "Controls", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Remove", ImGuiTableColumnFlags_WidthFixed, size );

            for ( core::usize index{}; index < edited.GetActions().size(); ++index ) {
                auto &action{ edited.GetActions()[index] };
                ImGui::PushID( static_cast<int>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= EditText( "##Name", action.mName );
                ImGui::TableNextColumn();
                changed |= DrawBindings( action, index );
                ImGui::TableNextColumn();

                if ( imgui::widget::IconButton( "Remove", ICON_MD_CLOSE, { size, size } ) ) {
                    removedAction = index;
                }

                imgui::widget::TooltipText( MKT_LOC( "preferences_input_remove_action" ) );
                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if ( removedAction ) {
            edited.Remove( *removedAction );
            mCapture.reset();
            changed = true;
        }

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "preferences_input_add_action" ).c_str() ) ) {
            edited.Add( { .mName = fmt::format( "Action{}", edited.GetActions().size() + 1 ).c_str() } );
            changed = true;
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "preferences_input_reset" ).c_str() ) ) {
            edited = platform::InputActionMap::CreateDefault();
            mCapture.reset();
            changed = true;
        }

        ImGui::EndDisabled();
        return changed ? eastl::optional<platform::InputActionMap>{ eastl::move( edited ) } : eastl::nullopt;
    }

}// namespace mikoto::editor
