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

#include <Assets/Fracture.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/DestructibleComponent.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto RequireDestructible( scene::Actor &self ) -> scene::DestructibleComponent & {
        if ( !self.HasComponent<scene::DestructibleComponent>() ) {
            ThrowScriptError( "the actor has no Destructible" );
        }

        return self.GetComponent<scene::DestructibleComponent>();
    }

    static auto Damage( const core::u64 actor, const core::float3 &point, const core::f32 radius, const core::f32 energy, const core::f32 push ) -> void {
        if ( auto *physics{ ScriptContext::RequireCurrent().GetPhysics() } ) {
            physics->AddDestruction( {
                .mActor = actor,
                .mPoint = core::double3{ point },
                .mRadius = radius,
                .mEnergy = energy,
                .mPush = push,
            } );
        }
    }

    auto Destruction::ApplyDamage( const core::float3 &point, core::f32 radius, core::f32 energy, core::f32 push ) -> void {
        Damage( 0, point, radius, energy, push );
    }

    auto Destruction::GetLoosePieceCount() -> core::i32 {
        const auto *physics{ ScriptContext::RequireCurrent().GetPhysics() };
        return physics ? static_cast<core::i32>( physics->GetLoosePieceCount() ) : 0;
    }

    auto Destructible::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::DestructibleComponent>();
    }

    auto Destructible::GetIsBroken( scene::Actor &self ) -> bool {
        return RequireDestructible( self ).mState.mIsBroken;
    }

    auto Destructible::GetPieceCount( scene::Actor &self ) -> core::i32 {
        const auto &fracture{ RequireDestructible( self ).GetFracture() };
        return fracture ? static_cast<core::i32>( fracture->mPieces.size() ) : 0;
    }

    auto Destructible::GetStandingShare( scene::Actor &self ) -> core::f32 {
        const auto &component{ RequireDestructible( self ) };
        const auto &fracture{ component.GetFracture() };

        if ( !component.mState.mIsBroken || !fracture ) {
            return 1.0f;
        }

        // The main part comes first.
        core::f32 whole{};
        core::f32 standing{};

        for ( const auto &piece: fracture->mPieces ) {
            whole += piece.mVolume;
        }

        if ( !component.mState.mIslands.empty() ) {
            for ( const auto piece: component.mState.mIslands.front().mPieces ) {
                standing += piece < fracture->mPieces.size() ? fracture->mPieces[piece].mVolume : 0.0f;
            }
        }

        return whole > 0.0f ? standing / whole : 0.0f;
    }

    auto Destructible::GetStrength( scene::Actor &self ) -> core::f32 {
        return RequireDestructible( self ).mStrength;
    }

    auto Destructible::SetStrength( scene::Actor &self, core::f32 value ) -> void {
        auto &component{ RequireDestructible( self ) };

        if ( component.mStrength != value ) {
            component.mStrength = value;
            component.Sanitize();
            component.Repair();
        }
    }

    auto Destructible::GetUsesStress( scene::Actor &self ) -> bool {
        return RequireDestructible( self ).mUsesStress;
    }

    auto Destructible::SetUsesStress( scene::Actor &self, bool value ) -> void {
        RequireDestructible( self ).mUsesStress = value;
    }

    auto Destructible::ApplyDamage( scene::Actor &self, const core::float3 &point, core::f32 radius, core::f32 energy, core::f32 push ) -> void {
        static_cast<void>( RequireDestructible( self ) );
        Damage( self.GetComponent<scene::TagComponent>().GetGuid(), point, radius, energy, push );
    }

    auto Destructible::Repair( scene::Actor &self ) -> void {
        RequireDestructible( self ).Repair();
    }
}// namespace mikoto::scripting::api
