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

#include <limits>

#include <glm/glm.hpp>

#include <Scene/Actor.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

// Decal ( the component ) and Decals ( spawned at runtime, scene::DecalPool ). Asset paths are
// relative to the project, as every path scripts pass.

namespace mikoto::scripting::api {

    // A spawned decal fades out over its last second.
    static constexpr core::f32 kSpawnedFadeOut{ 1.0f };
    // The smallest box edge a spawn takes.
    static constexpr core::f32 kMinSpawnSize{ 1e-3f };
    // A frame of -1 keeps the decal asset's own.
    static constexpr core::i32 kAssetFrame{ -1 };

    static auto RequireDecal( scene::Actor &self ) -> scene::DecalComponent & {
        if ( !self.HasComponent<scene::DecalComponent>() ) {
            ThrowScriptError( "the actor has no Decal" );
        }

        return self.GetComponent<scene::DecalComponent>();
    }

    auto Decal::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::DecalComponent>();
    }

    auto Decal::GetAsset( scene::Actor &self ) -> eastl::string {
        const auto &asset{ RequireDecal( self ).mAsset };
        return asset.IsEmpty() ? eastl::string{} : ProjectScripts::MakeRelative( asset );
    }

    auto Decal::SetAsset( scene::Actor &self, eastl::string_view value ) -> void {
        RequireDecal( self ).mAsset = value.empty() ? filesystem::Path{} : ProjectScripts::Resolve( value );
    }

    auto Decal::GetSize( scene::Actor &self ) -> core::float3 {
        return RequireDecal( self ).mSize;
    }

    auto Decal::SetSize( scene::Actor &self, const core::float3 &value ) -> void {
        RequireDecal( self ).mSize = glm::max( value, core::float3{ kMinSpawnSize } );
    }

    auto Decal::GetColor( scene::Actor &self ) -> core::float4 {
        return RequireDecal( self ).mTint;
    }

    auto Decal::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        RequireDecal( self ).mTint = value;
    }

    auto Decal::GetSortOrder( scene::Actor &self ) -> core::i32 {
        return RequireDecal( self ).mSortOrder;
    }

    auto Decal::SetSortOrder( scene::Actor &self, core::i32 value ) -> void {
        RequireDecal( self ).mSortOrder = value;
    }

    auto Decal::GetLayers( scene::Actor &self ) -> core::u32 {
        return RequireDecal( self ).mLayers;
    }

    auto Decal::SetLayers( scene::Actor &self, core::u32 value ) -> void {
        RequireDecal( self ).mLayers = value & scene::kDecalLayersAll;
    }

    auto Decal::GetFadeDistance( scene::Actor &self ) -> core::f32 {
        return RequireDecal( self ).mFadeDistance;
    }

    auto Decal::SetFadeDistance( scene::Actor &self, core::f32 value ) -> void {
        RequireDecal( self ).mFadeDistance = glm::max( value, 0.0f );
    }

    auto Decal::GetFadeLength( scene::Actor &self ) -> core::f32 {
        return RequireDecal( self ).mFadeLength;
    }

    auto Decal::SetFadeLength( scene::Actor &self, core::f32 value ) -> void {
        RequireDecal( self ).mFadeLength = glm::max( value, 0.0f );
    }

    auto Decal::GetFrame( scene::Actor &self ) -> core::i32 {
        return RequireDecal( self ).mFrame;
    }

    auto Decal::SetFrame( scene::Actor &self, core::i32 value ) -> void {
        RequireDecal( self ).mFrame = glm::max( value, kAssetFrame );
    }

    // Handles cross the ABI as u32; the pool counts in u64 and wraps long after any game ends.
    static auto ToScriptHandle( core::u64 handle ) -> core::u32 {
        return static_cast<core::u32>( handle & std::numeric_limits<core::u32>::max() );
    }

    auto Decals::SpawnBox( eastl::string_view asset, const core::float3 &position, const core::float3 &normal, const core::float3 &size,
        const core::float4 &color, core::f32 rotation, core::f32 lifetime, core::i32 frame ) -> core::u32 {
        const scene::DecalSpawn spawn{
            .mAsset = ProjectScripts::Resolve( asset ),
            .mPosition = position,
            .mNormal = normal,
            .mSize = glm::max( size, core::float3{ kMinSpawnSize } ),
            .mRotation = rotation,
            .mLifetime = glm::max( lifetime, 0.0f ),
            .mFadeOut = kSpawnedFadeOut,
            .mTint = color,
            .mFrame = glm::max( frame, kAssetFrame ),
        };

        return ToScriptHandle( scene::GetDecalPool( ScriptContext::RequireCurrent() ).Spawn( spawn ) );
    }

    auto Decals::Spawn( eastl::string_view asset, const core::float3 &position, const core::float3 &normal, core::f32 size,
        core::f32 rotation, core::f32 lifetime ) -> core::u32 {
        return SpawnBox( asset, position, normal, core::float3{ size }, core::float4{ 1.0f }, rotation, lifetime, kAssetFrame );
    }

    auto Decals::Remove( core::u32 handle ) -> void {
        scene::GetDecalPool( ScriptContext::RequireCurrent() ).Remove( handle );
    }

    auto Decals::Clear() -> void {
        scene::GetDecalPool( ScriptContext::RequireCurrent() ).Clear();
    }

    auto Decals::GetCapacity() -> core::u32 {
        return scene::GetDecalPool( ScriptContext::RequireCurrent() ).GetCapacity();
    }

    auto Decals::SetCapacity( core::u32 value ) -> void {
        scene::GetDecalPool( ScriptContext::RequireCurrent() ).SetCapacity( value );
    }

    auto Decals::GetCount() -> core::u32 {
        return static_cast<core::u32>( scene::GetDecalPool( ScriptContext::RequireCurrent() ).GetDecals().size() );
    }

}// namespace mikoto::scripting::api
