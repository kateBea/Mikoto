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

#include <cmath>

#include <glm/glm.hpp>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SplineComponent.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // How far Advance walks at once, in metres: short enough to follow a tight bend.
    static constexpr core::f32 kLongestStep{ 0.5f };

    // The change of place used to measure how fast the curve moves there.
    static constexpr core::f32 kPlaceStep{ 0.01f };

    static auto RequireSpline( scene::Actor &self ) -> scene::SplineComponent & {
        if ( !self.HasComponent<scene::SplineComponent>() ) {
            ThrowScriptError( "the actor has no Spline" );
        }

        return self.GetComponent<scene::SplineComponent>();
    }

    static auto GetWorldTransform( scene::Actor &self ) -> core::float4x4 {
        return self.GetComponent<scene::TransformComponent>().GetWorldTransform();
    }

    // A place on the spline: a closed one goes round, an open one ends.
    static auto WrapPlace( const scene::SplineComponent &spline, const core::f32 place ) -> core::f32 {
        const auto end{ spline.GetEnd() };
        return spline.IsClosed() ? place - std::floor( place / end ) * end : glm::clamp( place, 0.0f, end );
    }

    auto Spline::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::SplineComponent>();
    }

    auto Spline::GetEnd( scene::Actor &self ) -> core::f32 {
        return RequireSpline( self ).GetEnd();
    }

    auto Spline::GetIsClosed( scene::Actor &self ) -> bool {
        return RequireSpline( self ).IsClosed();
    }

    auto Spline::SetIsClosed( scene::Actor &self, const bool value ) -> void {
        RequireSpline( self ).SetClosed( value );
    }

    auto Spline::GetPosition( scene::Actor &self, const core::f32 place ) -> core::float3 {
        const auto &spline{ RequireSpline( self ) };
        return core::float3{ GetWorldTransform( self ) * core::float4{ spline.Evaluate( WrapPlace( spline, place ) ).mPosition, 1.0f } };
    }

    auto Spline::GetDirection( scene::Actor &self, const core::f32 place ) -> core::float3 {
        const auto &spline{ RequireSpline( self ) };
        return glm::normalize( core::float3{ GetWorldTransform( self ) * core::float4{ spline.GetDirection( WrapPlace( spline, place ) ), 0.0f } } );
    }

    auto Spline::FindNearest( scene::Actor &self, const core::float3 &position ) -> core::f32 {
        const auto &spline{ RequireSpline( self ) };
        return spline.FindNearest( core::float3{ glm::inverse( GetWorldTransform( self ) ) * core::float4{ position, 1.0f } } );
    }

    auto Spline::Advance( scene::Actor &self, core::f32 place, core::f32 distance ) -> core::f32 {
        const auto &spline{ RequireSpline( self ) };
        const auto sign{ distance < 0.0f ? -1.0f : 1.0f };
        auto left{ glm::abs( distance ) };
        place = WrapPlace( spline, place );

        while ( left > 0.0f ) {
            const auto step{ glm::min( left, kLongestStep ) };

            // Metres a change of place moves, looking forward from the start and back from the end.
            const auto other{ place + kPlaceStep <= spline.GetEnd() ? place + kPlaceStep : place - kPlaceStep };
            const auto speed{ glm::distance( GetPosition( self, place ), GetPosition( self, other ) ) / kPlaceStep };

            if ( speed <= 0.0f ) {
                return place;
            }

            place = WrapPlace( spline, place + sign * step / speed );
            left -= step;
        }

        return place;
    }
}// namespace mikoto::scripting::api
