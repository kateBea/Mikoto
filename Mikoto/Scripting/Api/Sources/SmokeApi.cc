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


#include <glm/glm.hpp>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SmokeComponent.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto RequireSmoke( scene::Actor &self ) -> scene::SmokeComponent & {
        if ( !self.HasComponent<scene::SmokeComponent>() ) {
            ThrowScriptError( "the actor has no Smoke" );
        }

        return self.GetComponent<scene::SmokeComponent>();
    }

    // Applies a change and clamps the component back to valid values.
    template<typename Change>
    static auto Modify( scene::Actor &self, Change &&change ) -> void {
        auto &smoke{ RequireSmoke( self ) };
        change( smoke );
        smoke.Sanitize();
    }

    // Sources are given along the box's axes, which turn with the actor; metres and speeds are the world's.
    static auto MakeSource( scene::Actor &self, const core::float3 &position, const core::float3 &velocity, const core::f32 radius ) -> scene::SmokeSource {
        const auto &world{ self.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto scale{ glm::max( glm::length( core::float3{ world[0] } ), 1e-4f ) };
        const core::float3x3 rotation{ glm::normalize( core::float3{ world[0] } ), glm::normalize( core::float3{ world[1] } ), glm::normalize( core::float3{ world[2] } ) };

        return scene::SmokeSource{
            .mPosition = core::float3{ glm::inverse( world ) * core::float4{ position, 1.0f } },
            .mRadius = radius / scale,
            .mVelocity = velocity * rotation,
        };
    }

    auto Smoke::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::SmokeComponent>();
    }

    auto Smoke::GetDensity( scene::Actor &self ) -> core::f32 {
        return RequireSmoke( self ).mLook.mDensity;
    }

    auto Smoke::SetDensity( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SmokeComponent &smoke ) { smoke.mLook.mDensity = value; } );
    }

    auto Smoke::GetColor( scene::Actor &self ) -> core::float4 {
        return core::float4{ RequireSmoke( self ).mLook.mColor, 1.0f };
    }

    auto Smoke::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        Modify( self, [&value]( scene::SmokeComponent &smoke ) { smoke.mLook.mColor = core::float3{ value }; } );
    }

    auto Smoke::GetFire( scene::Actor &self ) -> core::f32 {
        return RequireSmoke( self ).mLook.mFire;
    }

    auto Smoke::SetFire( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SmokeComponent &smoke ) { smoke.mLook.mFire = value; } );
    }

    auto Smoke::GetTurbulence( scene::Actor &self ) -> core::f32 {
        return RequireSmoke( self ).mMotion.mTurbulence;
    }

    auto Smoke::SetTurbulence( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SmokeComponent &smoke ) { smoke.mMotion.mTurbulence = value; } );
    }

    auto Smoke::GetSpeed( scene::Actor &self ) -> core::f32 {
        return RequireSmoke( self ).mSpeed;
    }

    auto Smoke::SetSpeed( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::SmokeComponent &smoke ) { smoke.mSpeed = value; } );
    }

    auto Smoke::GetIsPaused( scene::Actor &self ) -> bool {
        return RequireSmoke( self ).mIsPaused;
    }

    auto Smoke::SetIsPaused( scene::Actor &self, bool value ) -> void {
        RequireSmoke( self ).mIsPaused = value;
    }

    auto Smoke::Burst( scene::Actor &self, const core::float3 &position, core::f32 radius, core::f32 speed, core::f32 density, core::f32 heat, core::f32 seconds ) -> void {
        auto source{ MakeSource( self, position, core::float3{ 0.0f }, radius ) };
        source.mSpread = speed;
        source.mDensity = density;
        source.mHeat = heat;
        RequireSmoke( self ).Burst( source, seconds );
    }

    auto Smoke::Blow( scene::Actor &self, const core::float3 &position, const core::float3 &velocity, core::f32 radius, core::f32 density, core::f32 heat ) -> void {
        auto source{ MakeSource( self, position, velocity, radius ) };
        source.mDensity = density;
        source.mHeat = heat;
        RequireSmoke( self ).Burst( source, 0.0f );
    }

    auto Smoke::Restart( scene::Actor &self ) -> void {
        RequireSmoke( self ).Restart();
    }
}// namespace mikoto::scripting::api
