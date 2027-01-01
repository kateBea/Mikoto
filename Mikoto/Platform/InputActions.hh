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

#ifndef MIKOTO_PLATFORM_INPUT_ACTIONS_HH
#define MIKOTO_PLATFORM_INPUT_ACTIONS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::yaml {
    class Emitter;
    class Node;
}// namespace mikoto::yaml

namespace mikoto::platform {

    /** What a binding reads. */
    enum class InputControlKind : core::u8 {
        eKey,
        eMouseButton,
        eGamepadButton,
        eGamepadAxis,
    };

    /** One control of an action. While a key or button is held it adds mScale ( -1 for the
     * negative side of an axis ); a gamepad axis adds its position times mScale.
     */
    struct InputBinding {
        InputControlKind mKind{ InputControlKind::eKey };

        /** A KeyCode, MouseButton, GamepadButton or GamepadAxis, by mKind. */
        core::i32 mControl{};

        core::f32 mScale{ 1.0f };

        MKT_NODISCARD auto operator==( const InputBinding & ) const -> bool = default;
    };

    /** A named action ( Jump, Horizontal ): its value is the sum of its bindings, clamped to
     * [-1, 1], and it counts as pressed from half way.
     */
    struct InputAction {
        eastl::string mName{};
        eastl::vector<InputBinding> mBindings{};

        MKT_NODISCARD auto operator==( const InputAction & ) const -> bool = default;
    };

    /** A project's actions ( Project Settings ), shared by every script and the game UI. */
    class InputActionMap {
    public:
        MKT_NODISCARD auto operator==( const InputActionMap & ) const -> bool = default;

        auto Add( InputAction action ) -> void;
        auto Remove( core::usize index ) -> void;

        auto Serialize( yaml::Emitter &out ) const -> void;

        MKT_NODISCARD auto GetActions() -> eastl::span<InputAction>;
        MKT_NODISCARD auto GetActions() const -> eastl::span<const InputAction>;

        /** The action's index, or -1. */
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> core::i32;

        /** Unity's usual set: Horizontal, Vertical, Look X/Y, Jump, Fire, Submit, Cancel, Pause. */
        MKT_NODISCARD static auto CreateDefault() -> InputActionMap;

        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> InputActionMap;

    private:
        eastl::vector<InputAction> mActions{};
    };

    MKT_NODISCARD auto GetInputControlKindName( InputControlKind kind ) -> const char *;

    /** The names of a gamepad's buttons, in the order of GamepadButton. */
    MKT_NODISCARD auto GetGamepadButtonNames() -> eastl::span<const core::cstr>;

    /** What a binding reads, for people: "Space", "Mouse 1" or "Gamepad South". */
    MKT_NODISCARD auto DescribeControl( const InputBinding &binding ) -> eastl::string;

}// namespace mikoto::platform

#endif// MIKOTO_PLATFORM_INPUT_ACTIONS_HH
