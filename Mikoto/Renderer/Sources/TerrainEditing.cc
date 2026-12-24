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
#include <limits>

#include <EASTL/shared_ptr.h>

#include <Core/Exception.hh>

#include <Renderer/Core/TerrainGeneration.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    TerrainSurfaceSettings::TerrainSurfaceSettings() {
        struct Preset {
            core::cstr mName{};
            float3 mColor{};
            float2 mHeights{};
            f32 mSlope{};
        };

        // The first four cover the ground by height and slope; the rest wait to be painted.
        static constexpr Preset kPresets[]{
            { "Sand", { 0.52f, 0.38f, 0.21f }, { -1.0f, 0.27f }, 0.0f },
            { "Grass", { 0.12f, 0.24f, 0.065f }, { 0.16f, 0.68f }, 0.0f },
            { "Rock", { 0.26f, 0.24f, 0.22f }, { 0.5f, 0.9f }, 1.0f },
            { "Snow", { 0.86f, 0.90f, 0.94f }, { 0.8f, 2.0f }, 0.0f },
            { "Dirt", { 0.24f, 0.16f, 0.1f }, { 0.0f, 1.0f }, 0.0f },
            { "Gravel", { 0.35f, 0.33f, 0.3f }, { 0.0f, 1.0f }, 0.0f },
            { "Mud", { 0.12f, 0.08f, 0.05f }, { 0.0f, 1.0f }, 0.0f },
            { "Burnt", { 0.03f, 0.027f, 0.025f }, { 0.0f, 1.0f }, 0.0f },
        };
        static constexpr u32 kAutomaticLayers{ 4 };

        for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
            const auto &preset{ kPresets[index] };
            mLayers[index].mName = preset.mName;
            mLayers[index].mTint = preset.mColor;
            mLayers[index].mHeightRange = preset.mHeights;
            mLayers[index].mSlopeInfluence = preset.mSlope;
            mLayers[index].mIsAutomatic = index < kAutomaticLayers;
        }
    }

    auto GetAutomaticTerrainWeights( const f32 height, const f32 normalY, const TerrainSurfaceSettings &surface ) -> TerrainWeights {
        constexpr f32 kFull{ 255.0f };
        eastl::array<f32, kTerrainSurfaceLayerCount> shares{};
        const f32 width{ glm::max( surface.mBlendWidth, 0.001f ) };
        const f32 slope{ glm::smoothstep( 0.15f, 0.65f, 1.0f - glm::abs( normalY ) ) };
        f32 total{};

        for ( u32 index{}; index < kTerrainSurfaceLayerCount; ++index ) {
            const auto &layer{ surface.mLayers[index] };

            if ( layer.mIsAutomatic ) {
                const f32 low{ glm::smoothstep( layer.mHeightRange.x - width, layer.mHeightRange.x + width, height ) };
                const f32 high{ 1.0f - glm::smoothstep( layer.mHeightRange.y - width, layer.mHeightRange.y + width, height ) };
                shares[index] = glm::mix( low * high * ( 1.0f - slope ), slope, glm::clamp( layer.mSlopeInfluence, 0.0f, 1.0f ) );
                total += shares[index];
            }
        }

        // Rounded down; the largest layer takes what is missing from the full weight.
        TerrainWeights weights{};
        u32 largest{};
        u32 sum{};

        for ( u32 index{}; index < kTerrainSurfaceLayerCount && total > 1e-6f; ++index ) {
            weights[index] = static_cast<ubyte>( shares[index] / total * kFull );
            sum += weights[index];
            largest = weights[index] > weights[largest] ? index : largest;
        }

        weights[largest] = static_cast<ubyte>( weights[largest] + static_cast<u32>( kFull ) - sum );
        return weights;
    }

    auto IntersectTerrain( const WorldDescription &world, const eastl::shared_ptr<const asset::Heightmap> &heights,
        float3 origin, float3 direction, float3 &position ) -> bool {
        if ( !IsTerrainDescriptionValid( world ) || glm::dot( direction, direction ) < 1e-12f ) {
            return false;
        }
        const auto size{ world.GetWorldSize() };
        float entry{};
        float exit{ 1 };
        for ( const int axis: { 0, 2 } ) {
            const float minimum{ axis == 0 ? world.mOrigin.x : world.mOrigin.y };
            const float maximum{ minimum + ( axis == 0 ? size.x : size.y ) };
            if ( glm::abs( direction[axis] ) < 1e-10f ) {
                if ( origin[axis] < minimum || origin[axis] > maximum ) {
                    return false;
                }
            }
            else {
                const float a{ ( minimum - origin[axis] ) / direction[axis] };
                const float b{ ( maximum - origin[axis] ) / direction[axis] };
                entry = glm::max( entry, glm::min( a, b ) );
                exit = glm::min( exit, glm::max( a, b ) );
            }
        }
        if ( entry > exit ) {
            return false;
        }
        const int columns{ as<int>( world.GetResolutionX() ) - 1 };
        const int rows{ as<int>( world.GetResolutionY() ) - 1 };
        const float3 start{ origin + direction * glm::min( entry + 1e-7f, exit ) };
        int x{ glm::clamp( as<int>( std::floor( ( start.x - world.mOrigin.x ) / world.mVertexSpacing ) ), 0, columns - 1 ) };
        int z{ glm::clamp( as<int>( std::floor( ( start.z - world.mOrigin.y ) / world.mVertexSpacing ) ), 0, rows - 1 ) };
        const int dx{ direction.x >= 0 ? 1 : -1 };
        const int dz{ direction.z >= 0 ? 1 : -1 };
        const float infinity{ std::numeric_limits<float>::infinity() };
        const float tx{ glm::abs( direction.x ) > 1e-10f ? world.mVertexSpacing / glm::abs( direction.x ) : infinity };
        const float tz{ glm::abs( direction.z ) > 1e-10f ? world.mVertexSpacing / glm::abs( direction.z ) : infinity };
        float nextX{ tx != infinity ? ( world.mOrigin.x + ( x + ( dx > 0 ? 1 : 0 ) ) * world.mVertexSpacing - origin.x ) / direction.x : infinity };
        float nextZ{ tz != infinity ? ( world.mOrigin.y + ( z + ( dz > 0 ? 1 : 0 ) ) * world.mVertexSpacing - origin.z ) / direction.z : infinity };
        const auto vertex{ [&]( int column, int row ) {
            const float height{ heights ? heights->Sample( float2{ float( column ) / columns, float( row ) / rows } ) : 0 };
            return float3{ world.mOrigin.x + column * world.mVertexSpacing,
                world.mBaseElevation + height * world.mHeightScale, world.mOrigin.y + row * world.mVertexSpacing };
        } };
        const auto triangle{ [&]( float3 a, float3 b, float3 c, float limit ) {
            const float3 e1{ b - a };
            const float3 e2{ c - a };
            const float3 p{ glm::cross( direction, e2 ) };
            const float det{ glm::dot( e1, p ) };
            if ( glm::abs( det ) < 1e-10f ) {
                return false;
            }
            const float3 offset{ origin - a };
            const float u{ glm::dot( offset, p ) / det };
            const float3 q{ glm::cross( offset, e1 ) };
            const float v{ glm::dot( direction, q ) / det };
            const float fraction{ glm::dot( e2, q ) / det };
            if ( u < -1e-5f || v < -1e-5f || u + v > 1.00001f || fraction < entry - 1e-6f || fraction > limit + 1e-6f ) {
                return false;
            }
            position = origin + direction * fraction;
            return true;
        } };
        // Grid traversal is bounded by crossed cells, rather than all mesh triangles.
        for ( int cell{}; cell < columns + rows + 4 && x >= 0 && x < columns && z >= 0 && z < rows; ++cell ) {
            const float limit{ glm::min( exit, glm::min( nextX, nextZ ) ) };
            const auto a{ vertex( x, z ) };
            const auto b{ vertex( x + 1, z ) };
            const auto c{ vertex( x, z + 1 ) };
            const auto d{ vertex( x + 1, z + 1 ) };
            if ( triangle( a, c, b, limit ) || triangle( b, c, d, limit ) ) {
                return true;
            }
            if ( limit >= exit ) {
                break;
            }
            if ( nextX < nextZ ) {
                x += dx;
                nextX += tx;
            }
            else {
                z += dz;
                nextZ += tz;
            }
        }
        return false;
    }

}// namespace mikoto::renderer
