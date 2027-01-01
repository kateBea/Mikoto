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

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SpriteComponents.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

// SpriteRenderer and Tilemap.

namespace mikoto::scripting::api {

    template<typename Component>
    static auto Require( scene::Actor &self, const char *name ) -> Component & {
        if ( !self.HasComponent<Component>() ) {
            ThrowScriptError( std::string{ "the actor has no " } + name );
        }

        return self.GetComponent<Component>();
    }

    static auto RequireSprite( scene::Actor &self ) -> scene::SpriteRendererComponent & {
        return Require<scene::SpriteRendererComponent>( self, "SpriteRenderer" );
    }

    static auto RequirePlayback( scene::Actor &self ) -> scene::SpritePlayback & {
        ( void )RequireSprite( self );
        return self.GetOrEmplace<scene::SpritePlayback>();
    }

    static auto RequireTilemap( scene::Actor &self ) -> scene::TilemapComponent & {
        return Require<scene::TilemapComponent>( self, "Tilemap" );
    }

    auto SpriteRenderer::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::SpriteRendererComponent>();
    }

    auto SpriteRenderer::GetFrame( scene::Actor &self ) -> eastl::string {
        return RequireSprite( self ).mFrame;
    }

    auto SpriteRenderer::SetFrame( scene::Actor &self, eastl::string_view value ) -> void {
        RequireSprite( self ).mFrame = value;
    }

    auto SpriteRenderer::GetColor( scene::Actor &self ) -> core::float4 {
        return RequireSprite( self ).mColor;
    }

    auto SpriteRenderer::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        RequireSprite( self ).mColor = value;
    }

    auto SpriteRenderer::GetFlipX( scene::Actor &self ) -> bool {
        return RequireSprite( self ).mFlipX;
    }

    auto SpriteRenderer::SetFlipX( scene::Actor &self, bool value ) -> void {
        RequireSprite( self ).mFlipX = value;
    }

    auto SpriteRenderer::GetFlipY( scene::Actor &self ) -> bool {
        return RequireSprite( self ).mFlipY;
    }

    auto SpriteRenderer::SetFlipY( scene::Actor &self, bool value ) -> void {
        RequireSprite( self ).mFlipY = value;
    }

    auto SpriteRenderer::GetSortingOrder( scene::Actor &self ) -> core::i32 {
        return RequireSprite( self ).mSortingOrder;
    }

    auto SpriteRenderer::SetSortingOrder( scene::Actor &self, core::i32 value ) -> void {
        RequireSprite( self ).mSortingOrder = value;
    }

    auto SpriteRenderer::GetIsLit( scene::Actor &self ) -> bool {
        return RequireSprite( self ).mIsLit;
    }

    auto SpriteRenderer::SetIsLit( scene::Actor &self, const bool value ) -> void {
        RequireSprite( self ).mIsLit = value;
    }

    auto SpriteRenderer::GetFlash( scene::Actor &self ) -> core::float4 {
        return RequireSprite( self ).mFlash;
    }

    auto SpriteRenderer::SetFlash( scene::Actor &self, const core::float4 &value ) -> void {
        RequireSprite( self ).mFlash = value;
    }

    auto SpriteRenderer::Play( scene::Actor &self, eastl::string_view animation ) -> bool {
        const auto &sprite{ RequireSprite( self ) };
        auto &slot{ self.GetOrEmplace<scene::SpriteSheetSlot>() };
        slot.Follow( sprite.mSource );
        const auto sheet{ slot.GetSheet() };
        return RequirePlayback( self ).Play( sprite, sheet.get(), animation );
    }

    auto SpriteRenderer::Stop( scene::Actor &self ) -> void {
        RequirePlayback( self ).Stop();
    }

    auto SpriteRenderer::GetIsPlaying( scene::Actor &self ) -> bool {
        return RequirePlayback( self ).IsPlaying();
    }

    auto SpriteRenderer::GetAnimation( scene::Actor &self ) -> eastl::string {
        return RequirePlayback( self ).GetAnimation();
    }

    auto Tilemap::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::TilemapComponent>();
    }

    auto Tilemap::GetWidth( scene::Actor &self ) -> core::i32 {
        return RequireTilemap( self ).GetWidth();
    }

    auto Tilemap::GetHeight( scene::Actor &self ) -> core::i32 {
        return RequireTilemap( self ).GetHeight();
    }

    auto Tilemap::GetFirstCell( scene::Actor &self ) -> core::float2 {
        return core::float2{ RequireTilemap( self ).mFirstCell };
    }

    auto Tilemap::GetCellSize( scene::Actor &self ) -> core::f32 {
        return RequireTilemap( self ).mCellSize;
    }

    auto Tilemap::GetIsLit( scene::Actor &self ) -> bool {
        return RequireTilemap( self ).mIsLit;
    }

    auto Tilemap::SetIsLit( scene::Actor &self, const bool value ) -> void {
        RequireTilemap( self ).mIsLit = value;
    }

    auto Tilemap::GetTile( scene::Actor &self, core::i32 x, core::i32 y ) -> eastl::string {
        const auto symbol{ RequireTilemap( self ).GetTile( x, y ) };
        return scene::WriteTileSymbols( { &symbol, 1 } );
    }

    auto Tilemap::SetTile( scene::Actor &self, core::i32 x, core::i32 y, eastl::string_view symbol ) -> void {
        const auto symbols{ scene::ReadTileSymbols( symbol ) };

        if ( symbols.size() != 1 ) {
            ThrowScriptError( "a tile is one character of the legend ( a space empties the cell )" );
        }

        RequireTilemap( self ).SetTile( x, y, symbols.front() );
    }

    auto Tilemap::WorldToCell( scene::Actor &self, const core::float3 &position ) -> core::float2 {
        // The grid lies on the actor's XY plane from its origin; tile maps are not rotated.
        const auto &tilemap{ RequireTilemap( self ) };
        const auto local{ position - Transform::GetPosition( self ) };
        return { std::floor( local.x / tilemap.mCellSize ), std::floor( local.y / tilemap.mCellSize ) };
    }

}// namespace mikoto::scripting::api
