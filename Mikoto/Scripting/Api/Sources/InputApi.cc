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
#include <EASTL/utility.h>

#include <Platform/GamepadCodes.hh>
#include <Platform/InputSystem.hh>
#include <Platform/KeyCodes.hh>
#include <Platform/MouseCodes.hh>

#include <Scripting/Game/GameControls.hh>

#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/ScriptingService.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // Script keys by name to the platform's codes; a script key missing here reads as released.
    static constexpr eastl::pair<Key, platform::KeyCode> kKeyCodes[]{
        { Key::eA, platform::Key_A },
        { Key::eB, platform::Key_B },
        { Key::eC, platform::Key_C },
        { Key::eD, platform::Key_D },
        { Key::eE, platform::Key_E },
        { Key::eF, platform::Key_F },
        { Key::eG, platform::Key_G },
        { Key::eH, platform::Key_H },
        { Key::eI, platform::Key_I },
        { Key::eJ, platform::Key_J },
        { Key::eK, platform::Key_K },
        { Key::eL, platform::Key_L },
        { Key::eM, platform::Key_M },
        { Key::eN, platform::Key_N },
        { Key::eO, platform::Key_O },
        { Key::eP, platform::Key_P },
        { Key::eQ, platform::Key_Q },
        { Key::eR, platform::Key_R },
        { Key::eS, platform::Key_S },
        { Key::eT, platform::Key_T },
        { Key::eU, platform::Key_U },
        { Key::eV, platform::Key_V },
        { Key::eW, platform::Key_W },
        { Key::eX, platform::Key_X },
        { Key::eY, platform::Key_Y },
        { Key::eZ, platform::Key_Z },
        { Key::eAlpha0, platform::Key_0 },
        { Key::eAlpha1, platform::Key_1 },
        { Key::eAlpha2, platform::Key_2 },
        { Key::eAlpha3, platform::Key_3 },
        { Key::eAlpha4, platform::Key_4 },
        { Key::eAlpha5, platform::Key_5 },
        { Key::eAlpha6, platform::Key_6 },
        { Key::eAlpha7, platform::Key_7 },
        { Key::eAlpha8, platform::Key_8 },
        { Key::eAlpha9, platform::Key_9 },
        { Key::eF1, platform::Key_F1 },
        { Key::eF2, platform::Key_F2 },
        { Key::eF3, platform::Key_F3 },
        { Key::eF4, platform::Key_F4 },
        { Key::eF5, platform::Key_F5 },
        { Key::eF6, platform::Key_F6 },
        { Key::eF7, platform::Key_F7 },
        { Key::eF8, platform::Key_F8 },
        { Key::eF9, platform::Key_F9 },
        { Key::eF10, platform::Key_F10 },
        { Key::eF11, platform::Key_F11 },
        { Key::eF12, platform::Key_F12 },
        { Key::eSpace, platform::Key_Space },
        { Key::eReturn, platform::Key_Enter },
        { Key::eEscape, platform::Key_Escape },
        { Key::eTab, platform::Key_Tab },
        { Key::eBackspace, platform::Key_Backspace },
        { Key::eInsert, platform::Key_Insert },
        { Key::eDelete, platform::Key_Delete },
        { Key::eLeftArrow, platform::Key_Left },
        { Key::eRightArrow, platform::Key_Right },
        { Key::eUpArrow, platform::Key_Up },
        { Key::eDownArrow, platform::Key_Down },
        { Key::ePageUp, platform::Key_Page_Up },
        { Key::ePageDown, platform::Key_Page_Down },
        { Key::eHome, platform::Key_Home },
        { Key::eEnd, platform::Key_End },
        { Key::eLeftShift, platform::Key_Left_Shift },
        { Key::eRightShift, platform::Key_Right_Shift },
        { Key::eLeftControl, platform::Key_Left_Control },
        { Key::eRightControl, platform::Key_Right_Control },
        { Key::eLeftAlt, platform::Key_Left_Alt },
        { Key::eRightAlt, platform::Key_Right_Alt },
        { Key::eCapsLock, platform::Key_Caps_Lock },
        { Key::eMinus, platform::Key_Minus },
        { Key::eEquals, platform::Key_Equal },
        { Key::eLeftBracket, platform::Key_Left_Bracket },
        { Key::eRightBracket, platform::Key_Right_Bracket },
        { Key::eBackslash, platform::Key_Backslash },
        { Key::eSemicolon, platform::Key_Semicolon },
        { Key::eQuote, platform::Key_Apostrophe },
        { Key::eComma, platform::Key_Comma },
        { Key::ePeriod, platform::Key_Period },
        { Key::eSlash, platform::Key_Slash },
        { Key::eBackQuote, platform::Key_Grave_Accent },
        { Key::eKeypad0, platform::Key_KP_0 },
        { Key::eKeypad1, platform::Key_KP_1 },
        { Key::eKeypad2, platform::Key_KP_2 },
        { Key::eKeypad3, platform::Key_KP_3 },
        { Key::eKeypad4, platform::Key_KP_4 },
        { Key::eKeypad5, platform::Key_KP_5 },
        { Key::eKeypad6, platform::Key_KP_6 },
        { Key::eKeypad7, platform::Key_KP_7 },
        { Key::eKeypad8, platform::Key_KP_8 },
        { Key::eKeypad9, platform::Key_KP_9 },
        { Key::eKeypadEnter, platform::Key_KP_Enter },
        { Key::eKeypadPlus, platform::Key_KP_Add },
        { Key::eKeypadMinus, platform::Key_KP_Subtract },
        { Key::eKeypadMultiply, platform::Key_KP_Multiply },
        { Key::eKeypadDivide, platform::Key_KP_Divide },
        { Key::eKeypadPeriod, platform::Key_KP_Decimal },
        { Key::ePause, platform::Key_Pause },
        { Key::ePrintScreen, platform::Key_Print_Screen },
    };

    static constexpr platform::MouseButton kMouseButtons[]{ platform::Mouse_Button_Left, platform::Mouse_Button_Right, platform::Mouse_Button_Middle,
        platform::Mouse_Button_4, platform::Mouse_Button_5 };

    static constexpr platform::GamepadButton kGamepadButtons[]{ platform::GamepadButton::eSouth, platform::GamepadButton::eEast,
        platform::GamepadButton::eWest, platform::GamepadButton::eNorth, platform::GamepadButton::eBack, platform::GamepadButton::eGuide,
        platform::GamepadButton::eStart, platform::GamepadButton::eLeftStick, platform::GamepadButton::eRightStick,
        platform::GamepadButton::eLeftShoulder, platform::GamepadButton::eRightShoulder, platform::GamepadButton::eDPadUp,
        platform::GamepadButton::eDPadDown, platform::GamepadButton::eDPadLeft, platform::GamepadButton::eDPadRight };

    static constexpr platform::GamepadAxis kGamepadAxes[]{ platform::GamepadAxis::eLeftX, platform::GamepadAxis::eLeftY, platform::GamepadAxis::eRightX,
        platform::GamepadAxis::eRightY, platform::GamepadAxis::eLeftTrigger, platform::GamepadAxis::eRightTrigger };

    static auto ToKeyCode( Key key ) -> platform::KeyCode {
        for ( const auto &[scriptKey, code]: kKeyCodes ) {
            if ( scriptKey == key ) {
                return code;
            }
        }

        return platform::Key_Unknown;
    }

    template<typename Code, core::usize Count, typename Enum>
    static auto ToCode( const Code ( &codes )[Count], Enum value ) -> Code {
        return codes[eastl::min( static_cast<core::usize>( value ), Count - 1 )];
    }

    // Gameplay reads nothing while the editor's game view lacks focus ( the editor's own
    // shortcuts keep working ); the runtime always has it.
    static auto GetInput() -> const platform::InputSystem * {
        const auto *service{ ScriptingService::GetPtr() };
        const auto *world{ ScriptContext::GetCurrent() };
        const auto focused{ ( service == nullptr || service->HasInputFocus() ) && ( world == nullptr || world->IsInputEnabled() ) };
        return focused && !GameControls::IsRebinding() ? platform::InputSystem::GetPtr() : nullptr;
    }

    static auto GetGamepad( const platform::InputSystem &input, core::i32 gamepad ) -> eastl::optional<core::u32> {
        return gamepad >= 0 ? input.GetGamepadID( static_cast<core::u32>( gamepad ) ) : eastl::nullopt;
    }

    auto Input::GetKey( Key key ) -> bool {
        const auto *input{ GetInput() };
        return input && input->IsKeyPressed( ToKeyCode( key ) );
    }

    auto Input::GetKeyDown( Key key ) -> bool {
        const auto *input{ GetInput() };
        return input && input->WasKeyPressedThisFrame( ToKeyCode( key ) );
    }

    auto Input::GetKeyUp( Key key ) -> bool {
        const auto *input{ GetInput() };
        return input && input->WasKeyReleasedThisFrame( ToKeyCode( key ) );
    }

    auto Input::GetMouseButton( MouseButton button ) -> bool {
        const auto *input{ GetInput() };
        return input && input->IsMouseKeyPressed( ToCode( kMouseButtons, button ) );
    }

    auto Input::GetMouseButtonDown( MouseButton button ) -> bool {
        const auto *input{ GetInput() };
        return input && input->WasMouseButtonPressedThisFrame( ToCode( kMouseButtons, button ) );
    }

    auto Input::GetMouseButtonUp( MouseButton button ) -> bool {
        const auto *input{ GetInput() };
        return input && input->WasMouseButtonReleasedThisFrame( ToCode( kMouseButtons, button ) );
    }

    auto Input::GetMousePosition() -> core::float2 {
        const auto *input{ platform::InputSystem::GetPtr() };
        const auto position{ input ? input->GetMousePos() : eastl::pair<core::f64, core::f64>{} };
        return { static_cast<core::f32>( position.first ), static_cast<core::f32>( position.second ) };
    }

    auto Input::GetMouseViewportPosition() -> core::float2 {
        const auto *service{ ScriptingService::GetPtr() };
        return service ? service->GetPointer() : core::float2{};
    }

    auto Input::GetMouseDelta() -> core::float2 {
        const auto *input{ GetInput() };
        const auto delta{ input ? input->GetMouseDelta() : eastl::pair<core::f64, core::f64>{} };
        return { static_cast<core::f32>( delta.first ), static_cast<core::f32>( delta.second ) };
    }

    auto Input::GetMouseScrollDelta() -> core::float2 {
        const auto *input{ GetInput() };
        const auto delta{ input ? input->GetMouseScrollDelta() : eastl::pair<core::f32, core::f32>{} };
        return { delta.first, delta.second };
    }

    // The engine's fingers, or none while the game doesn't have the input.
    static auto GetTouches() -> eastl::span<const GameTouch> {
        const auto *service{ ScriptingService::GetPtr() };
        return GetInput() && service ? service->GetTouches() : eastl::span<const GameTouch>{};
    }

    auto Input::GetTouchCount() -> core::i32 {
        return static_cast<core::i32>( GetTouches().size() );
    }

    auto Input::GetTouch( const core::i32 index ) -> abi::Touch {
        const auto touches{ GetTouches() };

        if ( index < 0 || index >= static_cast<core::i32>( touches.size() ) ) {
            ThrowScriptError( "there is no finger with this number; Input.TouchCount says how many there are" );
        }

        const auto toVector{ []( const core::float2 &value ) -> abi::Vector2 {
            return { value.x, value.y };
        } };

        const auto &[touch, place]{ touches[index] };

        // The script enum lists the phases in the engine's order.
        return {
            .mFingerId = touch.mId,
            .mPosition = toVector( touch.mPosition ),
            .mViewportPosition = toVector( place ),
            .mDeltaPosition = toVector( touch.mDelta ),
            .mPhase = static_cast<abi::TouchPhase>( touch.mPhase ),
        };
    }

    auto Input::GetTouchSupported() -> bool {
        const auto *input{ platform::InputSystem::GetPtr() };
        return input && input->HasTouchScreen();
    }

    auto Input::GetGamepadButton( GamepadButton button, core::i32 gamepad ) -> bool {
        const auto *input{ GetInput() };
        const auto id{ input ? GetGamepad( *input, gamepad ) : eastl::nullopt };
        return id && input->IsGamepadButtonPressed( *id, ToCode( kGamepadButtons, button ) );
    }

    auto Input::GetGamepadButtonDown( GamepadButton button, core::i32 gamepad ) -> bool {
        const auto *input{ GetInput() };
        const auto id{ input ? GetGamepad( *input, gamepad ) : eastl::nullopt };
        return id && input->WasGamepadButtonPressedThisFrame( *id, ToCode( kGamepadButtons, button ) );
    }

    auto Input::GetGamepadButtonUp( GamepadButton button, core::i32 gamepad ) -> bool {
        const auto *input{ GetInput() };
        const auto id{ input ? GetGamepad( *input, gamepad ) : eastl::nullopt };
        return id && input->WasGamepadButtonReleasedThisFrame( *id, ToCode( kGamepadButtons, button ) );
    }

    // SDL reports +Y down; scripts get +Y up, as in Unity.
    auto Input::GetGamepadAxis( GamepadAxis axis, core::i32 gamepad ) -> core::f32 {
        const auto *input{ GetInput() };
        const auto id{ input ? GetGamepad( *input, gamepad ) : eastl::nullopt };

        if ( !id ) {
            return 0.0f;
        }

        const auto value{ input->GetGamepadAxis( *id, ToCode( kGamepadAxes, axis ) ) };
        const auto vertical{ axis == GamepadAxis::eLeftY || axis == GamepadAxis::eRightY };
        return vertical ? -value : value;
    }

    auto Input::IsGamepadConnected( core::i32 gamepad ) -> bool {
        const auto *input{ platform::InputSystem::GetPtr() };
        return input && GetGamepad( *input, gamepad ).has_value();
    }

    auto Input::GetHasFocus() -> bool {
        const auto *service{ ScriptingService::GetPtr() };
        const auto *input{ platform::InputSystem::GetPtr() };
        return input && input->HasFocus() && ( service == nullptr || service->HasInputFocus() );
    }

    auto Input::GetIsPointerOver() -> bool {
        const auto *service{ ScriptingService::GetPtr() };
        return service == nullptr || service->IsPointerOverInput();
    }

    auto Input::GetAction( eastl::string_view action ) -> bool {
        const auto *input{ GetInput() };
        return input && input->IsActionPressed( action );
    }

    auto Input::GetActionDown( eastl::string_view action ) -> bool {
        const auto *input{ GetInput() };
        return input && input->WasActionPressedThisFrame( action );
    }

    auto Input::GetActionUp( eastl::string_view action ) -> bool {
        const auto *input{ GetInput() };
        return input && input->WasActionReleasedThisFrame( action );
    }

    auto Input::GetAxis( eastl::string_view action ) -> core::f32 {
        const auto *input{ GetInput() };
        return input ? input->GetActionValue( action ) : 0.0f;
    }

    auto Input::Rumble( const core::i32 gamepad, const core::f32 low, const core::f32 high, const core::f32 seconds ) -> bool {
        const auto *input{ GetInput() };
        const auto id{ input ? GetGamepad( *input, gamepad ) : eastl::nullopt };
        return id && input->Rumble( *id, low, high, seconds );
    }

    // ---------------------------------------------------------------- Cursor

    static constexpr GameCursorLock kCursorLocks[]{ GameCursorLock::eNone, GameCursorLock::eLocked, GameCursorLock::eConfined };
    static constexpr CursorLockMode kCursorLockModes[]{ CursorLockMode::eNone, CursorLockMode::eLocked, CursorLockMode::eConfined };

    auto Cursor::GetVisible() -> bool {
        return ScriptingService::Get()->GetCursor().IsVisible();
    }

    auto Cursor::SetVisible( const bool value ) -> void {
        ScriptingService::Get()->GetCursor().SetVisible( value );
    }

    auto Cursor::GetLockState() -> CursorLockMode {
        return ToCode( kCursorLockModes, ScriptingService::Get()->GetCursor().GetLock() );
    }

    auto Cursor::SetLockState( const CursorLockMode value ) -> void {
        ScriptingService::Get()->GetCursor().SetLock( ToCode( kCursorLocks, value ) );
    }

}// namespace mikoto::scripting::api
