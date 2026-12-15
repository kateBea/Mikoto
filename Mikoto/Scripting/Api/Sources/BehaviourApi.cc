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

#include <Scene/Actor.hh>
#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // The instance of a behaviour reference is its slot id ( BehaviourWorldSystem makes them ).
    static auto RequireSlot( scene::Actor &self, core::u64 instance ) -> scene::BehaviourSlot & {
        auto *slot{ self.HasComponent<scene::BehaviourComponent>() ? self.GetComponent<scene::BehaviourComponent>().Find( instance ) : nullptr };

        if ( slot == nullptr ) {
            ThrowScriptError( "the behaviour was removed from its actor" );
        }

        return *slot;
    }

    auto Behaviour::GetEnabled( scene::Actor &self, core::u64 instance ) -> bool {
        return RequireSlot( self, instance ).mEnabled;
    }

    // OnEnable or OnDisable runs before the setter returns, as in Unity.
    auto Behaviour::SetEnabled( scene::Actor &self, core::u64 instance, bool value ) -> void {
        RequireSlot( self, instance ).mEnabled = value;

        if ( auto *system{ BehaviourWorldSystem::Find( ScriptContext::RequireCurrent() ) } ) {
            system->RefreshSlot( ScriptContext::GetActorId( self ), instance );
        }
    }

    auto Behaviour::GetIsActiveAndEnabled( scene::Actor &self, core::u64 instance ) -> bool {
        return RequireSlot( self, instance ).mEnabled && Actor::GetActiveInHierarchy( self );
    }

}// namespace mikoto::scripting::api
