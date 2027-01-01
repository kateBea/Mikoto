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

#include <string>

#include <EASTL/algorithm.h>

#include <fmt/format.h>

#include <Core/YamlParser.hh>

#include <Platform/ActionManager.hh>
#include <Platform/GamepadCodes.hh>
#include <Platform/InputActions.hh>
#include <Platform/KeyCodes.hh>
#include <Platform/MouseCodes.hh>

namespace mikoto::platform {

    static constexpr const char *kKindNames[]{ "Key", "MouseButton", "GamepadButton", "GamepadAxis" };

    // SDL's sticks report +Y downwards; Vertical is +1 up, as in Unity.
    static constexpr core::f32 kStickUpScale{ -1.0f };

    static auto Key( KeyCode key, core::f32 scale = 1.0f ) -> InputBinding {
        return { .mKind = InputControlKind::eKey, .mControl = key, .mScale = scale };
    }

    static auto Mouse( MouseButton button ) -> InputBinding {
        return { .mKind = InputControlKind::eMouseButton, .mControl = button };
    }

    static auto Pad( GamepadButton button ) -> InputBinding {
        return { .mKind = InputControlKind::eGamepadButton, .mControl = static_cast<core::i32>( button ) };
    }

    static auto Stick( GamepadAxis axis, core::f32 scale = 1.0f ) -> InputBinding {
        return { .mKind = InputControlKind::eGamepadAxis, .mControl = static_cast<core::i32>( axis ), .mScale = scale };
    }

    static constexpr core::cstr kGamepadButtonNames[]{ "South", "East", "West", "North", "Back", "Guide", "Start", "Left Stick", "Right Stick",
        "Left Shoulder", "Right Shoulder", "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right" };
    static constexpr core::cstr kGamepadAxisNames[]{ "Left X", "Left Y", "Right X", "Right Y", "Left Trigger", "Right Trigger" };

    template<core::usize Count>
    static auto NameOf( const char *const ( &names )[Count], core::i32 index ) -> eastl::string {
        return index >= 0 && static_cast<core::usize>( index ) < Count ? eastl::string{ names[index] } : eastl::string{ "?" };
    }

    auto GetGamepadButtonNames() -> eastl::span<const core::cstr> {
        return kGamepadButtonNames;
    }

    auto DescribeControl( const InputBinding &binding ) -> eastl::string {
        switch ( binding.mKind ) {
            case InputControlKind::eKey:
                return ShortcutKey{ .key = static_cast<KeyCode>( binding.mControl ) }.GetName();
            case InputControlKind::eMouseButton:
                return fmt::format( "Mouse {}", binding.mControl + 1 ).c_str();
            case InputControlKind::eGamepadButton:
                return ( "Gamepad " + NameOf( kGamepadButtonNames, binding.mControl ) );
            case InputControlKind::eGamepadAxis:
                return ( "Gamepad " + NameOf( kGamepadAxisNames, binding.mControl ) );
        }

        return {};
    }

    auto GetInputControlKindName( InputControlKind kind ) -> const char * {
        return kKindNames[static_cast<core::usize>( kind )];
    }

    auto InputActionMap::CreateDefault() -> InputActionMap {
        InputActionMap map{};
        map.Add( { .mName = "Horizontal", .mBindings = { Key( Key_A, -1.0f ), Key( Key_D ), Key( Key_Left, -1.0f ), Key( Key_Right ), Stick( GamepadAxis::eLeftX ) } } );
        map.Add( { .mName = "Vertical", .mBindings = { Key( Key_S, -1.0f ), Key( Key_W ), Key( Key_Down, -1.0f ), Key( Key_Up ), Stick( GamepadAxis::eLeftY, kStickUpScale ) } } );
        map.Add( { .mName = "LookX", .mBindings = { Stick( GamepadAxis::eRightX ) } } );
        map.Add( { .mName = "LookY", .mBindings = { Stick( GamepadAxis::eRightY, kStickUpScale ) } } );
        map.Add( { .mName = "Jump", .mBindings = { Key( Key_Space ), Pad( GamepadButton::eSouth ) } } );
        map.Add( { .mName = "Fire", .mBindings = { Mouse( Mouse_Button_1 ), Stick( GamepadAxis::eRightTrigger ) } } );
        map.Add( { .mName = "Submit", .mBindings = { Key( Key_Enter ), Key( Key_KP_Enter ), Pad( GamepadButton::eSouth ) } } );
        map.Add( { .mName = "Cancel", .mBindings = { Key( Key_Escape ), Pad( GamepadButton::eEast ) } } );
        map.Add( { .mName = "Pause", .mBindings = { Key( Key_Escape ), Pad( GamepadButton::eStart ) } } );
        return map;
    }

    auto InputActionMap::GetActions() const -> eastl::span<const InputAction> {
        return { mActions.data(), mActions.size() };
    }

    auto InputActionMap::GetActions() -> eastl::span<InputAction> {
        return { mActions.data(), mActions.size() };
    }

    auto InputActionMap::Find( eastl::string_view name ) const -> core::i32 {
        const auto found{ eastl::find_if( mActions.begin(), mActions.end(), [name]( const InputAction &action ) { return action.mName == name; } ) };
        return found != mActions.end() ? static_cast<core::i32>( found - mActions.begin() ) : -1;
    }

    auto InputActionMap::Add( InputAction action ) -> void {
        mActions.push_back( eastl::move( action ) );
    }

    auto InputActionMap::Remove( core::usize index ) -> void {
        if ( index < mActions.size() ) {
            mActions.erase( mActions.begin() + index );
        }
    }

    auto InputActionMap::Serialize( yaml::Emitter &out ) const -> void {
        out << yaml::kBeginSequence;

        for ( const auto &action: mActions ) {
            out << yaml::kBeginMap << yaml::kKey << "Name" << yaml::kValue << action.mName.c_str() << yaml::kKey << "Bindings" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &binding: action.mBindings ) {
                out << yaml::kFlow << yaml::kBeginMap << yaml::kKey << "Kind" << yaml::kValue << GetInputControlKindName( binding.mKind ) << yaml::kKey << "Control"
                    << yaml::kValue << binding.mControl << yaml::kKey << "Scale" << yaml::kValue << binding.mScale << yaml::kEndMap;
            }

            out << yaml::kEndSequence << yaml::kEndMap;
        }

        out << yaml::kEndSequence;
    }

    // A binding of an unknown kind is skipped, so a newer project still opens.
    auto InputActionMap::Deserialize( const yaml::Node &node ) -> InputActionMap {
        InputActionMap map{};

        for ( const auto &entry: node ) {
            InputAction action{ .mName = entry["Name"].as<std::string>( "" ).c_str() };

            for ( const auto &binding: entry["Bindings"] ) {
                const auto kind{ binding["Kind"].as<std::string>( "" ) };
                const auto found{ eastl::find_if( eastl::begin( kKindNames ), eastl::end( kKindNames ), [&]( const char *name ) { return kind == name; } ) };

                if ( found == eastl::end( kKindNames ) ) {
                    continue;
                }

                action.mBindings.push_back( {
                    .mKind = static_cast<InputControlKind>( found - eastl::begin( kKindNames ) ),
                    .mControl = binding["Control"].as<core::i32>( 0 ),
                    .mScale = binding["Scale"].as<core::f32>( 1.0f ),
                } );
            }

            map.Add( eastl::move( action ) );
        }

        return map;
    }

}// namespace mikoto::platform
