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


#include <Platform/GamepadCodes.hh>
#include <Platform/InputSystem.hh>
#include <Platform/KeyCodes.hh>

#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Game/GameControls.hh>
#include <Scripting/Game/GameUiInput.hh>

namespace mikoto::scripting {

    using graphics::CanvasNavigation;

    // A held direction repeats after this long, then this often ( seconds ), like key repeat.
    static constexpr core::f32 kRepeatDelay{ 0.4f };
    static constexpr core::f32 kRepeatInterval{ 0.1f };
    // The stick counts as a push past this much of its travel.
    static constexpr core::f32 kStickThreshold{ 0.5f };

    // The order of GameUiInput's held states.
    static constexpr CanvasNavigation kActions[]{ CanvasNavigation::eNext, CanvasNavigation::ePrevious, CanvasNavigation::eActivate,
        CanvasNavigation::eUp, CanvasNavigation::eDown, CanvasNavigation::eDecrease, CanvasNavigation::eIncrease, CanvasNavigation::eHome,
        CanvasNavigation::eEnd, CanvasNavigation::eCancel };

    static auto IsRepeating( CanvasNavigation action ) -> bool {
        return action == CanvasNavigation::eUp || action == CanvasNavigation::eDown || action == CanvasNavigation::eDecrease ||
               action == CanvasNavigation::eIncrease;
    }

    static auto IsHeld( const platform::InputSystem &input, CanvasNavigation action ) -> bool {
        using platform::KeyCode;
        using platform::GamepadAxis;
        using platform::GamepadButton;

        const auto key = [&]( KeyCode code ) { return input.IsKeyPressed( code ); };
        const bool shift{ key( KeyCode::Key_Left_Shift ) || key( KeyCode::Key_Right_Shift ) };
        // A stick on the screen moves the game's hero; menus are touched themselves.
        const auto first{ input.GetGamepadID( 0 ) };
        const auto gamepad{ first && platform::InputSystem::IsTouchGamepad( *first ) ? eastl::optional<core::u32>{} : first };
        const auto button = [&]( GamepadButton code ) { return gamepad && input.IsGamepadButtonPressed( *gamepad, code ); };
        // SDL's +Y is down, as the canvas's.
        const auto axis = [&]( GamepadAxis code ) { return gamepad ? input.GetGamepadAxis( *gamepad, code ) : 0.0f; };

        switch ( action ) {
            case CanvasNavigation::eNext:
                return ( key( KeyCode::Key_Tab ) && !shift ) || button( GamepadButton::eRightShoulder );
            case CanvasNavigation::ePrevious:
                return ( key( KeyCode::Key_Tab ) && shift ) || button( GamepadButton::eLeftShoulder );
            case CanvasNavigation::eActivate:
                return key( KeyCode::Key_Enter ) || key( KeyCode::Key_Space ) || button( GamepadButton::eSouth );
            case CanvasNavigation::eUp:
                return key( KeyCode::Key_Up ) || button( GamepadButton::eDPadUp ) || axis( GamepadAxis::eLeftY ) < -kStickThreshold;
            case CanvasNavigation::eDown:
                return key( KeyCode::Key_Down ) || button( GamepadButton::eDPadDown ) || axis( GamepadAxis::eLeftY ) > kStickThreshold;
            case CanvasNavigation::eDecrease:
                return key( KeyCode::Key_Left ) || button( GamepadButton::eDPadLeft ) || axis( GamepadAxis::eLeftX ) < -kStickThreshold;
            case CanvasNavigation::eIncrease:
                return key( KeyCode::Key_Right ) || button( GamepadButton::eDPadRight ) || axis( GamepadAxis::eLeftX ) > kStickThreshold;
            case CanvasNavigation::eHome:
                return key( KeyCode::Key_Home );
            case CanvasNavigation::eEnd:
                return key( KeyCode::Key_End );
            case CanvasNavigation::eCancel:
                return key( KeyCode::Key_Escape ) || button( GamepadButton::eEast );
        }

        return false;
    }

    auto GameUiInput::Update( scene::World &world, core::f32 deltaTime ) -> void {
        const auto *input{ platform::InputSystem::GetPtr() };
        const auto *service{ ScriptingService::GetPtr() };

        // The editor's game view must have the focus, as for scripts' Input.
        if ( input == nullptr || ( service != nullptr && !service->HasInputFocus() ) ) {
            Reset();
            return;
        }

        GameControls::Update();

        if ( GameControls::IsRebinding() ) {
            return;
        }

        for ( core::usize index{}; index < kActionCount; ++index ) {
            const auto action{ kActions[index] };
            auto &held{ mHeld[index] };
            const bool down{ IsHeld( *input, action ) };
            bool fire{ down && !held.mDown };

            if ( fire ) {
                held.mRepeatIn = kRepeatDelay;
            }
            else if ( down && IsRepeating( action ) ) {
                held.mRepeatIn -= deltaTime;

                if ( held.mRepeatIn <= 0.0f ) {
                    held.mRepeatIn += kRepeatInterval;
                    fire = true;
                }
            }

            held.mDown = down;

            if ( fire ) {
                graphics::NavigateCanvasInput( world, action );
            }
        }
    }

    auto GameUiInput::Reset() -> void {
        mHeld = {};
    }

}// namespace mikoto::scripting
