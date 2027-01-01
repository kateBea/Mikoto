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

#include <cstddef>

#include <glm/common.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/iterator.h>
#include <EASTL/optional.h>

#include <Core/YamlParser.hh>

#include <Platform/InputSystem.hh>
#include <Platform/KeyCodes.hh>

#include <Scripting/Game/GameControls.hh>

namespace mikoto::scripting {

    using platform::InputAction;
    using platform::InputActionMap;
    using platform::InputBinding;
    using platform::InputControlKind;

    enum class RebindStep {
        eNone,
        eLettingGo, /**< what chose the binding in the menu is still held */
        eListening,
        eHolding, /**< what was pressed for it is still held, and must not do anything in the game */
    };

    struct ControlsState {
        InputActionMap mProject{};
        InputActionMap mChanged{}; /**< only the actions that the player changed */
        InputActionMap mAll{};

        RebindStep mStep{};
        eastl::string mWantedAction{};
        core::usize mWantedBinding{};
        bool mIsWantedNegative{};
    };

    static auto GetState() -> ControlsState & {
        static ControlsState state{};
        return state;
    }

    static auto Find( InputActionMap &map, const eastl::string_view name ) -> InputAction * {
        const auto index{ map.Find( name ) };
        return index >= 0 ? &map.GetActions()[static_cast<core::usize>( index )] : nullptr;
    }

    // The player's actions in the places of the project's.
    auto GameControls::Apply() -> void {
        auto &state{ GetState() };
        state.mAll = state.mProject;

        for ( auto &action: state.mAll.GetActions() ) {
            if ( const auto *changed{ Find( state.mChanged, action.mName ) } ) {
                action.mBindings = changed->mBindings;
            }
        }

        if ( auto *input{ platform::InputSystem::GetPtr() } ) {
            input->SetActionMap( state.mAll );
        }
    }

    auto GameControls::Begin() -> void {
        const auto *input{ platform::InputSystem::GetPtr() };
        auto &state{ GetState() };
        state = {};
        state.mProject = input ? input->GetActionMap() : InputActionMap{};
        state.mAll = state.mProject;
    }

    auto GameControls::End() -> void {
        auto &state{ GetState() };
        state.mChanged = {};
        state.mStep = RebindStep::eNone;
        Apply();
    }

    auto GameControls::Change( InputAction action ) -> void {
        auto &state{ GetState() };
        const auto *original{ Find( state.mProject, action.mName ) };
        const auto index{ state.mChanged.Find( action.mName ) };

        if ( index >= 0 ) {
            state.mChanged.Remove( static_cast<core::usize>( index ) );
        }

        // Back at the project's, it follows the project again.
        if ( original && *original != action ) {
            state.mChanged.Add( eastl::move( action ) );
        }

        Apply();
    }

    // The new control does what the old one did: the key for going left still goes left.
    static auto MakeBinding( const InputBinding &old, InputBinding pressed ) -> InputBinding {
        const bool isAxis{ pressed.mKind == InputControlKind::eGamepadAxis };
        const bool wasAxis{ old.mKind == InputControlKind::eGamepadAxis };
        pressed.mScale = isAxis && !wasAxis ? old.mScale * glm::sign( pressed.mScale ) : old.mScale;
        return pressed;
    }

    auto GameControls::Update() -> void {
        auto &state{ GetState() };
        const auto *input{ platform::InputSystem::GetPtr() };

        if ( !input ) {
            return;
        }

        if ( state.mStep == RebindStep::eLettingGo || state.mStep == RebindStep::eHolding ) {
            if ( !input->IsAnythingHeld() ) {
                state.mStep = state.mStep == RebindStep::eLettingGo ? RebindStep::eListening : RebindStep::eNone;
            }

            return;
        }

        const auto pressed{ state.mStep == RebindStep::eListening ? input->CaptureControl() : eastl::optional<InputBinding>{} };

        if ( !pressed ) {
            return;
        }

        state.mStep = RebindStep::eHolding;

        if ( pressed->mKind == InputControlKind::eKey && pressed->mControl == platform::Key_Escape ) {
            return;
        }

        if ( const auto *found{ Find( state.mAll, state.mWantedAction ) } ) {
            auto action{ *found };

            if ( const auto binding{ state.mWantedBinding }; binding < action.mBindings.size() ) {
                action.mBindings[binding] = MakeBinding( action.mBindings[binding], *pressed );
            }
            else {
                action.mBindings.push_back( MakeBinding( { .mScale = state.mIsWantedNegative ? -1.0f : 1.0f }, *pressed ) );
            }

            Change( eastl::move( action ) );
        }
    }

    auto GameControls::Rebind( const eastl::string_view action, const core::usize binding, const bool isNegative ) -> bool {
        auto &state{ GetState() };
        const auto *found{ Find( state.mAll, action ) };

        if ( !found || binding > found->mBindings.size() ) {
            return false;
        }

        state.mStep = RebindStep::eLettingGo;
        state.mWantedAction = action;
        state.mWantedBinding = binding;
        state.mIsWantedNegative = isNegative;
        return true;
    }

    auto GameControls::CancelRebind() -> void {
        if ( auto &state{ GetState() }; state.mStep != RebindStep::eNone ) {
            state.mStep = RebindStep::eHolding;
        }
    }

    auto GameControls::Remove( const eastl::string_view action, const core::usize binding ) -> bool {
        const auto *found{ Find( GetState().mAll, action ) };

        if ( !found || binding >= found->mBindings.size() ) {
            return false;
        }

        auto changed{ *found };
        changed.mBindings.erase( eastl::next( changed.mBindings.begin(), static_cast<std::ptrdiff_t>( binding ) ) );
        Change( eastl::move( changed ) );
        return true;
    }

    auto GameControls::Reset( const eastl::string_view action ) -> void {
        if ( const auto *original{ Find( GetState().mProject, action ) } ) {
            Change( *original );
        }
    }

    auto GameControls::ResetAll() -> void {
        GetState().mChanged = {};
        Apply();
    }

    auto GameControls::Serialize( yaml::Emitter &out ) -> void {
        GetState().mChanged.Serialize( out );
    }

    auto GameControls::Deserialize( const yaml::Node &node ) -> void {
        auto &state{ GetState() };
        state.mChanged = {};

        if ( node && node.IsSequence() ) {
            const auto saved{ InputActionMap::Deserialize( node ) };

            for ( const auto &action: saved.GetActions() ) {
                if ( state.mProject.Find( action.mName ) >= 0 ) {
                    state.mChanged.Add( action );
                }
            }
        }

        Apply();
    }

    auto GameControls::IsRebinding() -> bool {
        return GetState().mStep != RebindStep::eNone;
    }

    auto GameControls::GetActions() -> eastl::span<const InputAction> {
        const auto &all{ GetState().mAll };
        return all.GetActions();
    }

    auto GameControls::FindAction( const eastl::string_view name ) -> const InputAction * {
        return Find( GetState().mAll, name );
    }

    auto GameControls::FindOther( const eastl::string_view action, const core::usize binding ) -> eastl::string {
        const auto *found{ FindAction( action ) };

        if ( !found || binding >= found->mBindings.size() ) {
            return {};
        }

        const auto &control{ found->mBindings[binding] };

        for ( const auto &other: GetActions() ) {
            const bool isShared{ other.mName != action && eastl::any_of( other.mBindings.begin(), other.mBindings.end(), [&control]( const InputBinding &candidate ) {
                return candidate.mKind == control.mKind && candidate.mControl == control.mControl;
            } ) };

            if ( isShared ) {
                return other.mName;
            }
        }

        return {};
    }
}// namespace mikoto::scripting
