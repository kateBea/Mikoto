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

#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameTerrain.hh>

#include "ScriptApiImplementation.g.hh"

// Terrain ( scripting::GameTerrain ). Mask paths are relative to the project.

namespace mikoto::scripting::api {

    auto Terrain::IsAt( const core::float3 &position ) -> bool {
        return GameTerrain::FindGround( ScriptContext::RequireCurrent(), position ).has_value();
    }

    auto Terrain::GetHeight( const core::float3 &position ) -> core::f32 {
        const auto ground{ GameTerrain::FindGround( ScriptContext::RequireCurrent(), position ) };
        return ground ? static_cast<core::f32>( ground->mPosition.y ) : position.y;
    }

    auto Terrain::GetNormal( const core::float3 &position ) -> core::float3 {
        const auto ground{ GameTerrain::FindGround( ScriptContext::RequireCurrent(), position ) };
        return ground ? ground->mNormal : core::float3{ 0.0f, 1.0f, 0.0f };
    }

    auto Terrain::GetLayer( const core::float3 &position ) -> eastl::string {
        const auto ground{ GameTerrain::FindGround( ScriptContext::RequireCurrent(), position ) };
        return ground ? ground->mLayer : eastl::string{};
    }

    auto Terrain::Sculpt( const core::float3 &position, const core::f32 radius, const core::f32 depth, const eastl::string_view mask ) -> void {
        GameTerrain::Sculpt( ScriptContext::RequireCurrent(), position, radius, depth, mask.empty() ? filesystem::Path{} : ProjectScripts::Resolve( mask ) );
    }

    auto Terrain::Paint( const core::float3 &position, const core::f32 radius, const eastl::string_view layer, const core::f32 strength ) -> void {
        GameTerrain::Paint( ScriptContext::RequireCurrent(), position, radius, layer, strength );
    }
}// namespace mikoto::scripting::api
