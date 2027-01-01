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

#include <Navigation/NavigationSystem.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto RequireAgent( scene::Actor &self ) -> scene::NavigationAgentComponent & {
        if ( !self.HasComponent<scene::NavigationAgentComponent>() ) {
            MKT_THROW_RUNTIME_ERROR( "the actor has no NavigationAgent component" );
        }

        return self.GetComponent<scene::NavigationAgentComponent>();
    }

    static auto FindNavigation() -> const navigation::NavigationSystem * {
        return ScriptContext::RequireCurrent().GetNavigation();
    }

    // ---------------------------------------------------------------- NavigationAgent

    auto NavigationAgent::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::NavigationAgentComponent>();
    }

    auto NavigationAgent::GetSpeed( scene::Actor &self ) -> core::f32 {
        return RequireAgent( self ).mSpeed;
    }

    auto NavigationAgent::SetSpeed( scene::Actor &self, const core::f32 value ) -> void {
        RequireAgent( self ).mSpeed = eastl::max( value, 0.0f );
    }

    auto NavigationAgent::GetAcceleration( scene::Actor &self ) -> core::f32 {
        return RequireAgent( self ).mAcceleration;
    }

    auto NavigationAgent::SetAcceleration( scene::Actor &self, const core::f32 value ) -> void {
        RequireAgent( self ).mAcceleration = eastl::max( value, 0.0f );
    }

    auto NavigationAgent::GetTurnSpeed( scene::Actor &self ) -> core::f32 {
        return RequireAgent( self ).mTurnSpeed;
    }

    auto NavigationAgent::SetTurnSpeed( scene::Actor &self, const core::f32 value ) -> void {
        RequireAgent( self ).mTurnSpeed = eastl::max( value, 0.0f );
    }

    auto NavigationAgent::GetStoppingDistance( scene::Actor &self ) -> core::f32 {
        return RequireAgent( self ).mStoppingDistance;
    }

    auto NavigationAgent::SetStoppingDistance( scene::Actor &self, const core::f32 value ) -> void {
        RequireAgent( self ).mStoppingDistance = eastl::max( value, 0.0f );
    }

    auto NavigationAgent::GetRadius( scene::Actor &self ) -> core::f32 {
        return RequireAgent( self ).mRadius;
    }

    auto NavigationAgent::SetRadius( scene::Actor &self, const core::f32 value ) -> void {
        RequireAgent( self ).mRadius = eastl::max( value, scene::kNavigationMinRadius );
    }

    auto NavigationAgent::GetAvoidsOthers( scene::Actor &self ) -> bool {
        return RequireAgent( self ).mAvoidsOthers;
    }

    auto NavigationAgent::SetAvoidsOthers( scene::Actor &self, const bool value ) -> void {
        RequireAgent( self ).mAvoidsOthers = value;
    }

    auto NavigationAgent::MoveTo( scene::Actor &self, const core::float3 &position ) -> void {
        RequireAgent( self ).MoveTo( core::double3{ position } );
    }

    auto NavigationAgent::Stop( scene::Actor &self ) -> void {
        RequireAgent( self ).Stop();
    }

    auto NavigationAgent::GetIsWalking( scene::Actor &self ) -> bool {
        const auto &agent{ RequireAgent( self ) };
        return agent.mTarget && !agent.mHasArrived;
    }

    auto NavigationAgent::GetHasArrived( scene::Actor &self ) -> bool {
        return RequireAgent( self ).mHasArrived;
    }

    auto NavigationAgent::GetRemainingDistance( scene::Actor &self ) -> core::f32 {
        return RequireAgent( self ).mRemaining;
    }

    auto NavigationAgent::GetVelocity( scene::Actor &self ) -> core::float3 {
        return RequireAgent( self ).mVelocity;
    }

    auto NavigationAgent::GetIsOnSurface( scene::Actor &self ) -> bool {
        return RequireAgent( self ).mIsOnSurface;
    }

    // ---------------------------------------------------------------- Navigation

    auto Navigation::FindPath( const core::float3 &from, const core::float3 &to ) -> eastl::vector<core::float3> {
        eastl::vector<core::float3> corners{};

        if ( const auto *navigation{ FindNavigation() } ) {
            for ( const auto &corner: navigation->FindPath( core::double3{ from }, core::double3{ to } ) ) {
                corners.emplace_back( corner );
            }
        }

        return corners;
    }

    auto Navigation::FindNearest( const core::float3 &position, core::float3 &nearest, const core::f32 maxDistance ) -> bool {
        const auto *navigation{ FindNavigation() };
        const auto found{ navigation ? navigation->FindNearest( core::double3{ position }, maxDistance ) : eastl::nullopt };
        nearest = found ? core::float3{ *found } : position;
        return found.has_value();
    }

    auto Navigation::FindRandomPoint( const core::float3 &center, const core::f32 radius, core::float3 &point ) -> bool {
        const auto *navigation{ FindNavigation() };
        const auto found{ navigation ? navigation->FindRandom( core::double3{ center }, radius ) : eastl::nullopt };
        point = found ? core::float3{ *found } : center;
        return found.has_value();
    }
}// namespace mikoto::scripting::api
