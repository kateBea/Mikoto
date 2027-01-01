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

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Game/GameControls.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto FindBinding( const eastl::string_view action, const core::i32 binding ) -> const platform::InputBinding * {
        const auto *found{ GameControls::FindAction( action ) };
        return found && binding >= 0 && static_cast<core::usize>( binding ) < found->mBindings.size() ? &found->mBindings[static_cast<core::usize>( binding )] : nullptr;
    }

    auto Controls::GetActionCount() -> core::i32 {
        return static_cast<core::i32>( GameControls::GetActions().size() );
    }

    auto Controls::GetActionName( const core::i32 index ) -> eastl::string {
        const auto actions{ GameControls::GetActions() };
        return index >= 0 && static_cast<core::usize>( index ) < actions.size() ? actions[static_cast<core::usize>( index )].mName : eastl::string{};
    }

    auto Controls::GetBindingCount( const eastl::string_view action ) -> core::i32 {
        const auto *found{ GameControls::FindAction( action ) };
        return found ? static_cast<core::i32>( found->mBindings.size() ) : 0;
    }

    auto Controls::GetBindingName( const eastl::string_view action, const core::i32 binding ) -> eastl::string {
        const auto *found{ FindBinding( action, binding ) };
        return found ? platform::DescribeControl( *found ) : eastl::string{};
    }

    auto Controls::IsNegative( const eastl::string_view action, const core::i32 binding ) -> bool {
        const auto *found{ FindBinding( action, binding ) };

        // A stick goes both ways, however it is turned.
        return found && found->mKind != platform::InputControlKind::eGamepadAxis && found->mScale < 0.0f;
    }

    auto Controls::Rebind( const eastl::string_view action, const core::i32 binding, const bool negative ) -> bool {
        return binding >= 0 && GameControls::Rebind( action, static_cast<core::usize>( binding ), negative );
    }

    auto Controls::GetIsRebinding() -> bool {
        return GameControls::IsRebinding();
    }

    auto Controls::CancelRebind() -> void {
        GameControls::CancelRebind();
    }

    auto Controls::FindOther( const eastl::string_view action, const core::i32 binding ) -> eastl::string {
        return binding >= 0 ? GameControls::FindOther( action, static_cast<core::usize>( binding ) ) : eastl::string{};
    }

    auto Controls::Remove( const eastl::string_view action, const core::i32 binding ) -> bool {
        return binding >= 0 && GameControls::Remove( action, static_cast<core::usize>( binding ) );
    }

    auto Controls::Reset( const eastl::string_view action ) -> void {
        GameControls::Reset( action );
    }

    auto Controls::ResetAll() -> void {
        GameControls::ResetAll();
    }
}// namespace mikoto::scripting::api
