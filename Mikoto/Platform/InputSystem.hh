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

#ifndef MIKOTO_PLATFORM_INPUT_SYSTEM_HH
#define MIKOTO_PLATFORM_INPUT_SYSTEM_HH

#include <EASTL/array.h>
#include <EASTL/bitset.h>
#include <EASTL/optional.h>
#include <EASTL/utility.h>
#include <EASTL/string.h>
#include <EASTL/hash_map.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>

#include <Platform/Window.hh>
#include <Platform/KeyCodes.hh>
#include <Platform/MouseCodes.hh>
#include <Platform/GamepadCodes.hh>
#include <Platform/InputActions.hh>
#include <Platform/SteeringWheelCodes.hh>
#include <Platform/TouchInput.hh>

struct SDL_Gamepad;
struct SDL_Joystick;
union SDL_Event;

namespace mikoto::platform {

    /** Settings of the input system. */
    struct InputServiceCreateInfo {
        platform::IWindow* mWindow{ nullptr };
    };

    /** What the keyboard, the mouse and gamepads do now and did since the last frame, and the project's input actions. */
    class InputSystem final : public core::SubsystemBase, public core::Singleton<InputSystem> {
    public:
        explicit InputSystem( const InputServiceCreateInfo& options );

        auto Shutdown() -> void override;
        auto Initialize() -> void override;
        auto Update( core::f32 timeStep ) -> void override;

        /** The project's input actions ( Project Settings ), read at every Update. */
        auto SetActionMap( InputActionMap map ) -> void;

        auto AddMouseScroll( const platform::IWindow* window, core::f32 x, core::f32 y ) -> void;

        /** Holds a key or mouse button down as if the user did, until released here.
         *
         * For automation ( agents driving Play, tests ): synthetic controls add to the real ones
         * and feed the actions bound to them.
         */
        auto SetSyntheticKey( KeyCode key, bool pressed ) -> void;
        auto SetSyntheticMouseButton( MouseButton button, bool pressed ) -> void;

        /** Adds a value to an action, on top of its bindings ( clamped like them ). */
        auto SetSyntheticAction( eastl::string_view name, core::f32 value ) -> void;

        /** Releases every synthetic key, button and action. */
        auto ClearSyntheticInput() -> void;

        /** Call when the cursor is put somewhere else or freed: that jump is no mouse movement. */
        auto SkipMouseJump() -> void;

        /**
         * What a game's own sticks and buttons on the screen hold, or nothing where it has none. They count as a gamepad,
         * the first one as long as no real one is connected.
         */
        auto SetTouchGamepad( const eastl::optional<TouchGamepad> &gamepad ) -> void;

        /** Shakes a gamepad until the time is over or another call replaces it; 0 stops it.
         * @param low The strong, slow motor, from 0 to 1.
         * @param high The weak, fast motor, from 0 to 1.
         * @return false when the gamepad can't.
         */
        auto Rumble( core::u32 deviceID, core::f32 low, core::f32 high, core::f32 seconds ) const -> bool;

        /** Stops every gamepad that still shakes. */
        auto StopRumble() const -> void;

        auto SetFocus( platform::IWindow* newHandle ) -> void;

        /** Forgets the window, so its keys no longer count, if it is the one input comes from. */
        auto ClearFocus( const platform::IWindow* window ) -> void;

        MKT_NODISCARD auto IsKeyPressed( KeyCode keyCode ) const -> bool;
        MKT_NODISCARD auto IsKeyReleased( KeyCode keyCode ) const -> bool;

        MKT_NODISCARD auto IsMouseKeyPressed( MouseButton button ) const -> bool;
        MKT_NODISCARD auto IsMouseKeyReleased( MouseButton button ) const -> bool;

        MKT_NODISCARD auto GetMouseX() const -> core::f64;
        MKT_NODISCARD auto GetMouseY() const -> core::f64;
        MKT_NODISCARD auto GetMousePos() const -> eastl::pair<core::f64, core::f64>;
        /** / Wheel movement accumulated during this frame, shared by all readers. */
        MKT_NODISCARD auto GetMouseScrollDelta() const -> eastl::pair<core::f32, core::f32>;

        /** Pressed or released between the last two Updates: true for exactly one frame,
         * however many readers ask ( Unity's GetKeyDown / GetKeyUp ).
         */
        MKT_NODISCARD auto WasKeyPressedThisFrame( KeyCode key ) const -> bool;
        MKT_NODISCARD auto WasKeyReleasedThisFrame( KeyCode key ) const -> bool;
        MKT_NODISCARD auto WasMouseButtonPressedThisFrame( MouseButton button ) const -> bool;
        MKT_NODISCARD auto WasMouseButtonReleasedThisFrame( MouseButton button ) const -> bool;
        MKT_NODISCARD auto WasGamepadButtonPressedThisFrame( core::u32 deviceID, GamepadButton button ) const -> bool;
        MKT_NODISCARD auto WasGamepadButtonReleasedThisFrame( core::u32 deviceID, GamepadButton button ) const -> bool;

        /** How far the mouse moved between the last two Updates, in window pixels. */
        MKT_NODISCARD auto GetMouseDelta() const -> eastl::pair<core::f64, core::f64>;

        /** Gamepads by player slot: the first connected is slot 0; a disconnect frees its slot. */
        MKT_NODISCARD auto GetGamepadID( core::u32 slot ) const -> eastl::optional<core::u32>;

        /** The fingers on the window in this frame, the first one first. */
        MKT_NODISCARD auto GetTouches() const -> eastl::span<const Touch>;

        /** Whether the system has a screen that feels fingers. */
        MKT_NODISCARD auto HasTouchScreen() const -> bool;

        /** Whether a gamepad is the one on the screen ( SetTouchGamepad ). */
        MKT_NODISCARD static auto IsTouchGamepad( core::u32 deviceID ) -> bool;

        MKT_NODISCARD auto GetActionMap() const -> const InputActionMap &;

        /** An action's value in [-1, 1]; 0 for a name the map does not have. Every gamepad counts. */
        MKT_NODISCARD auto GetActionValue( eastl::string_view name ) const -> core::f32;

        /** Held, or pressed / released this frame, from half way along the action's range. */
        MKT_NODISCARD auto IsActionPressed( eastl::string_view name ) const -> bool;
        MKT_NODISCARD auto WasActionPressedThisFrame( eastl::string_view name ) const -> bool;
        MKT_NODISCARD auto WasActionReleasedThisFrame( eastl::string_view name ) const -> bool;

        /** What was pressed in this frame, for a binding: a key, a mouse button, or the first gamepad's. */
        MKT_NODISCARD auto CaptureControl() const -> eastl::optional<InputBinding>;

        /** Whether any key, button or gamepad button is held, or a stick or trigger pushed. */
        MKT_NODISCARD auto IsAnythingHeld() const -> bool;

        /** Tests whether the gamepad with this connection ID is available. */
        MKT_NODISCARD auto IsGamepadConnected( core::u32 deviceID ) const -> bool;
        MKT_NODISCARD auto IsGamepadButtonPressed( core::u32 deviceID, GamepadButton button ) const -> bool;

        /** Stick position in [-1, 1] or trigger pressure in [0, 1]. */
        MKT_NODISCARD auto GetGamepadAxis( core::u32 deviceID, GamepadAxis axis ) const -> core::f32;

        /** Tests whether the steering wheel with this connection ID is available. */
        MKT_NODISCARD auto IsSteeringWheelConnected( core::u32 deviceID ) const -> bool;
        MKT_NODISCARD auto IsSteeringWheelButtonPressed( core::u32 deviceID, SteeringWheelButton button ) const -> bool;

        /** The raw device axis normalized to [-1, 1]. */
        MKT_NODISCARD auto GetSteeringWheelAxis( core::u32 deviceID, SteeringWheelAxis axis ) const -> core::f32;

        MKT_NODISCARD auto HasFocus() const -> bool;
        MKT_NODISCARD auto GetClipBoardContents() const -> eastl::string;

        ~InputSystem() override = default;

    private:
        // [Internal types]
        friend auto PollWindowEvents() -> void;

        // Control states at each Update, the last and the one before, for the frame edges.
        static constexpr core::usize kKeyCount{ MKT_KEY_MENU + 1 };
        static constexpr core::usize kMouseButtonCount{ MKT_MOUSE_BUTTON_LAST + 1 };
        static constexpr core::usize kGamepadButtonCount{ static_cast<core::usize>( GamepadButton::eCount ) };
        static constexpr core::usize kGamepadSlots{ 4 };

        // The window's event about a moved cursor can arrive one Update late.
        static constexpr core::u32 kMouseJumpFrames{ 2 };

        struct ControlFrame {
            eastl::bitset<kKeyCount> mKeys{};
            eastl::bitset<kMouseButtonCount> mMouseButtons{};
            eastl::array<eastl::bitset<kGamepadButtonCount>, kGamepadSlots> mGamepadButtons{};
            eastl::pair<core::f64, core::f64> mMouse{};

            // Each action's value, in the map's order.
            eastl::vector<core::f32> mActions{};
        };

    private:
        // [Internal usage]
        auto ProcessDeviceEvent( const SDL_Event& event ) -> void;
        auto ProcessTouchEvent( const SDL_Event& event ) -> void;

        // Gives a gamepad the first free slot. The one on the screen makes room for a real one.
        auto TakeGamepadSlot( core::u32 deviceID ) -> void;

        auto SampleControls() -> void;

        MKT_NODISCARD auto ReadBinding( const InputBinding &binding ) const -> core::f32;
        MKT_NODISCARD auto ReadAction( const ControlFrame &frame, eastl::string_view name ) const -> core::f32;

        MKT_NODISCARD auto FindGamepadSlot( core::u32 deviceID ) const -> eastl::optional<core::usize>;

    private:
        platform::IWindow* mEventWindow{};
        platform::IWindow* mHandle{ nullptr };
        eastl::pair<core::f32, core::f32> mMouseScroll{};

        eastl::hash_map<core::u32, SDL_Gamepad*> mGamepads{};

        ControlFrame mCurrent{};
        ControlFrame mPrevious{};
        core::u32 mMouseJumpFrames{};

        eastl::bitset<kKeyCount> mSyntheticKeys{};
        eastl::bitset<kMouseButtonCount> mSyntheticMouseButtons{};
        eastl::hash_map<eastl::string, core::f32> mSyntheticActions{};

        // A slot holds a connection ID, or nothing.
        eastl::array<eastl::optional<core::u32>, kGamepadSlots> mGamepadSlots{};

        TouchInput mTouch{};
        bool mHasTouchScreen{};
        eastl::optional<TouchGamepad> mTouchGamepad{};

        InputActionMap mActionMap{ InputActionMap::CreateDefault() };
        eastl::hash_map<core::u32, SDL_Joystick*> mSteeringWheels{};
        bool mControllerBackendInitialized{};
    };
}// namespace mikoto::platform

#endif// MIKOTO_PLATFORM_INPUT_SYSTEM_HH
