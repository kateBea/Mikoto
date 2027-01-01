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
#include <EASTL/optional.h>
#include <EASTL/unordered_map.h>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Graphics/Modules/Landscape/TerrainEditing.hh>

#include <Scene/Component.hh>

#include <Scripting/Game/GameTerrain.hh>

namespace mikoto::scripting {

    using namespace mikoto::core;

    // A terrain and the position asked for, in the terrain's own space.
    struct FoundTerrain {
        scene::LandscapeComponent *mLandscape{};
        float4x4 mTransform{ 1.0f };
        float2 mPlace{};
        float2 mUV{};
    };

    // The terrain edited last, unpacked, so a burst of craters doesn't unpack it each time.
    struct OpenStroke {
        graphics::TerrainMaps mMaps{};
        graphics::WorldDescription mWorld{};
        eastl::optional<graphics::TerrainStroke> mStroke{};
    };

    static auto GetOpenStroke() -> OpenStroke & {
        static OpenStroke stroke{};
        return stroke;
    }

    static auto FindTerrain( scene::World &scene, const double3 &position ) -> eastl::optional<FoundTerrain> {
        for ( auto [entity, landscape, transform]: scene.GetRegistry().view<scene::LandscapeComponent, scene::TransformComponent>().each() ) {
            const auto toWorld{ transform.GetWorldTransform() };
            const float3 local{ glm::inverse( toWorld ) * float4{ float3{ position }, 1.0f } };
            const auto world{ landscape.GetWorldDescription() };
            const float2 place{ local.x, local.z };
            const float2 uv{ ( place - world.mOrigin ) / world.GetWorldSize() };

            if ( glm::all( glm::greaterThanEqual( uv, float2{ 0.0f } ) ) && glm::all( glm::lessThanEqual( uv, float2{ 1.0f } ) ) ) {
                return FoundTerrain{ .mLandscape = &landscape, .mTransform = toWorld, .mPlace = place, .mUV = uv };
            }
        }

        return eastl::nullopt;
    }

    auto GameTerrain::FindGround( scene::World &scene, const double3 &position ) -> eastl::optional<Ground> {
        const auto found{ FindTerrain( scene, position ) };

        if ( !found ) {
            return eastl::nullopt;
        }

        const auto &landscape{ *found->mLandscape };
        const auto world{ landscape.GetWorldDescription() };

        if ( const auto holes{ landscape.GetHoleMap() } ) {
            const auto quad{ glm::min( uint2{ found->mUV * float2{ holes->mWidth, holes->mHeight } }, uint2{ holes->mWidth - 1, holes->mHeight - 1 } ) };

            if ( holes->IsOpen( quad.x, quad.y ) ) {
                return eastl::nullopt;
            }
        }

        const auto heights{ landscape.GetHeightmap() };
        const float2 step{ 1.0f / static_cast<f32>( world.GetResolutionX() - 1 ), 1.0f / static_cast<f32>( world.GetResolutionY() - 1 ) };
        const auto getHeight{ [&]( const float2 uv ) { return heights ? heights->Sample( glm::clamp( uv, 0.0f, 1.0f ) ) : 0.0f; } };
        const f32 height{ getHeight( found->mUV ) };
        const f32 slopeX{ ( getHeight( found->mUV + float2{ step.x, 0.0f } ) - getHeight( found->mUV - float2{ step.x, 0.0f } ) ) * world.mHeightScale / ( 2.0f * world.mVertexSpacing ) };
        const f32 slopeZ{ ( getHeight( found->mUV + float2{ 0.0f, step.y } ) - getHeight( found->mUV - float2{ 0.0f, step.y } ) ) * world.mHeightScale / ( 2.0f * world.mVertexSpacing ) };
        const auto normal{ glm::normalize( float3{ -slopeX, 1.0f, -slopeZ } ) };
        const auto &surface{ landscape.GetSurfaceSettings() };
        graphics::TerrainWeights weights{};

        if ( const auto paint{ landscape.GetPaintMap() } ) {
            const auto point{ glm::min( uint2{ found->mUV * float2{ paint->mWidth - 1, paint->mHeight - 1 } + 0.5f }, uint2{ paint->mWidth - 1, paint->mHeight - 1 } ) };
            weights = paint->mWeights[static_cast<usize>( point.y ) * paint->mWidth + point.x];
        }
        else {
            weights = graphics::GetAutomaticTerrainWeights( height, normal.y, surface );
        }

        const auto strongest{ static_cast<usize>( eastl::max_element( weights.begin(), weights.end() ) - weights.begin() ) };
        const float3 local{ found->mPlace.x, world.mBaseElevation + height * world.mHeightScale, found->mPlace.y };

        return Ground{
            .mPosition = double3{ found->mTransform * float4{ local, 1.0f } },
            .mNormal = glm::normalize( glm::transpose( glm::inverse( float3x3{ found->mTransform } ) ) * normal ),
            .mLayer = surface.mLayers[strongest].mName,
        };
    }

    // Changes the terrain with one stroke, which stays open for the next change.
    template<typename Change>
    static auto EditTerrain( scene::LandscapeComponent &landscape, Change &&change ) -> void {
        auto &open{ GetOpenStroke() };
        const auto world{ landscape.GetWorldDescription() };
        const bool isOpen{ open.mStroke && open.mMaps == landscape.GetMaps() && open.mWorld.mHeightScale == world.mHeightScale &&
                           open.mWorld.mBaseElevation == world.mBaseElevation && open.mWorld.mVertexSpacing == world.mVertexSpacing && open.mWorld.mOrigin == world.mOrigin };

        if ( !isOpen ) {
            open.mStroke.emplace( world, landscape.GetSurfaceSettings(), landscape.GetMaps() );
            open.mWorld = world;
        }

        if ( change( *open.mStroke ) ) {
            open.mMaps = open.mStroke->GetMaps();
            landscape.SetMaps( open.mMaps );
        }
    }

    // Masks are read once; a game uses few of them.
    static auto GetMask( const filesystem::Path &file ) -> graphics::TerrainMaskHandle {
        static eastl::unordered_map<eastl::string, graphics::TerrainMaskHandle> masks{};
        auto &mask{ masks[eastl::string{ file.GetAbsolute() }] };

        if ( !mask ) {
            mask = graphics::LoadTerrainMask( file );
        }

        return mask;
    }

    auto GameTerrain::Sculpt( scene::World &scene, const double3 &position, const f32 radius, const f32 depth, const filesystem::Path &mask ) -> bool {
        const auto found{ FindTerrain( scene, position ) };

        if ( !found || radius <= 0.0f ) {
            return found.has_value();
        }

        graphics::TerrainBrush brush{ .mRadius = radius, .mFalloff = 1.0f };

        if ( !mask.IsEmpty() ) {
            brush.mShape = graphics::TerrainBrushShape::eAlpha;
            brush.mMask = GetMask( mask );
        }

        EditTerrain( *found->mLandscape, [&]( graphics::TerrainStroke &stroke ) {
            return stroke.Stamp( { .mPosition = found->mPlace }, brush, -depth );
        } );

        return true;
    }

    auto GameTerrain::Paint( scene::World &scene, const double3 &position, const f32 radius, const eastl::string_view layer, const f32 strength ) -> bool {
        const auto found{ FindTerrain( scene, position ) };

        if ( !found || radius <= 0.0f ) {
            return found.has_value();
        }

        const auto &layers{ found->mLandscape->GetSurfaceSettings().mLayers };
        const auto named{ eastl::find_if( layers.begin(), layers.end(), [&]( const graphics::TerrainSurfaceLayer &entry ) { return entry.mName == layer; } ) };

        if ( named == layers.end() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The terrain has no material layer called \"{}\".", layer ) );
        }

        const graphics::TerrainBrush brush{ .mRadius = radius, .mStrength = strength, .mFalloff = 1.0f };
        const graphics::TerrainToolSettings settings{ .mPaintLayer = static_cast<u32>( named - layers.begin() ) };

        EditTerrain( *found->mLandscape, [&]( graphics::TerrainStroke &stroke ) {
            return stroke.Apply( { .mTool = graphics::TerrainTool::ePaint, .mPosition = found->mPlace, .mSeconds = 1.0f / graphics::kTerrainPaintRate }, brush, settings );
        } );

        return true;
    }
}// namespace mikoto::scripting
