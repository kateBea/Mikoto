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

// World-wide services scripts reach without an actor: wind gusts and material parameter
// collections.

#include <cmath>

#include <Material/Graph/MaterialParameterCollection.hh>

#include <Scene/Wind.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto IsFinite( const core::float3 &value ) -> bool {
        return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
    }

    auto Wind::AddEmitter( WindEmitterKind kind, const core::float3 &position, core::f32 radius, const core::float3 &direction, core::f32 strength, core::f32 duration ) -> void {
        if ( !IsFinite( position ) || !IsFinite( direction ) || !std::isfinite( strength ) || !( radius > 0.0f ) || !( duration > 0.0f ) ) {
            ThrowScriptError( "a wind gust needs finite values, and a positive radius and duration" );
        }

        // The script enum follows scene::WindEmitterKind's order ( Radial, Vortex, Directional ).
        ScriptContext::RequireCurrent().GetWind().AddEmitter( scene::WindEmitter{
            .mKind = static_cast<scene::WindEmitterKind>( kind ),
            .mPosition = position,
            .mRadius = radius,
            .mDirection = direction,
            .mStrength = strength,
            .mDuration = duration,
        } );
    }

    // A scalar fills the entry's first component, as the material graph reads scalars.
    auto MaterialParameters::SetFloat( eastl::string_view collection, eastl::string_view entry, core::f32 value ) -> void {
        SetVector( collection, entry, core::float4{ value, 0.0f, 0.0f, 0.0f } );
    }

    auto MaterialParameters::SetVector( eastl::string_view collection, eastl::string_view entry, const core::float4 &value ) -> void {
        if ( !material::graph::SetCollectionFloats( collection, entry, value ) ) {
            ThrowScriptError( "no material parameter collection entry with this name" );
        }
    }

    auto MaterialParameters::ClearValues() -> void {
        material::graph::ClearCollectionValues();
    }

}// namespace mikoto::scripting::api
