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

#include <EASTL/shared_ptr.h>

#include <Application/EditorState.hh>
#include <Application/TerrainTools.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static auto CaptureTerrain( const scene::LandscapeComponent &landscape ) -> TerrainEditSnapshot {
        return { landscape.GetSculptedHeightmap(), landscape.GetPaintMap() };
    }

    auto TerrainToolState::SetTarget( scene::World *scene, u64 entity ) -> void {
        if ( mScene.GetPtr() != scene || mEntity != entity ) {
            mScene = scene::WorldHandle{ scene };
            mEntity = entity;
            mStrokeActive = false;
            mBefore = {};
        }
    }

    auto TerrainToolState::BeginStroke( const scene::LandscapeComponent &landscape, f32 height ) -> void {
        mBefore = CaptureTerrain( landscape );
        mFlattenHeight = height;
        mErosionElapsed = 1.0f / 15.0f;
        mStrokeActive = true;
    }

    auto TerrainToolState::EndStroke( EditorState &state, const scene::LandscapeComponent &landscape ) -> void {
        if ( !mStrokeActive ) {
            return;
        }

        mStrokeActive = false;
        const auto after{ CaptureTerrain( landscape ) };
        auto before{ eastl::move( mBefore ) };
        mBefore = {};

        // Brushes replace the shared maps, so an unchanged pointer means an unchanged map.
        if ( after.mHeightmap == before.mHeightmap && after.mPaintMap == before.mPaintMap ) {
            return;
        }

        const auto label{ MKT_LOC( mBrush.mMode == TerrainEditMode::ePaint ? "undo_terrain_paint" : "undo_terrain_sculpt" ) };
        state.mUndo.Push( state, label, eastl::make_unique<TerrainStrokeCommand>( mEntity, TerrainStroke{ eastl::move( before ), after } ) );
    }

    TerrainStrokeCommand::TerrainStrokeCommand( u64 entity, TerrainStroke stroke )
        : mEntity{ entity }, mStroke{ eastl::move( stroke ) } {
    }

    static auto ApplyTerrainSnapshot( EditorState &state, u64 entity, const TerrainEditSnapshot &snapshot ) -> void {
        auto *actor{ state.mActiveScene ? state.mActiveScene->FindByID( entity ) : nullptr };

        if ( !actor || !actor->HasComponent<scene::LandscapeComponent>() ) {
            return;
        }

        auto &landscape{ actor->GetComponent<scene::LandscapeComponent>() };
        landscape.SetSculptedHeightmap( snapshot.mHeightmap );
        landscape.SetPaintMap( snapshot.mPaintMap );
    }

    auto TerrainStrokeCommand::Undo( EditorState &state ) -> void {
        ApplyTerrainSnapshot( state, mEntity, mStroke.mBefore );
    }

    auto TerrainStrokeCommand::Redo( EditorState &state ) -> void {
        ApplyTerrainSnapshot( state, mEntity, mStroke.mAfter );
    }

    auto TerrainStrokeCommand::GetMemorySize() const -> usize {
        // Each side keeps its maps alive; heights are 32-bit floats, paint weights four of them.
        const auto size = []( const TerrainEditSnapshot &snapshot ) -> usize {
            usize bytes{};

            if ( snapshot.mHeightmap ) {
                bytes += usize{ snapshot.mHeightmap->mWidth } * snapshot.mHeightmap->mHeight * sizeof( f32 );
            }

            if ( snapshot.mPaintMap ) {
                bytes += snapshot.mPaintMap->mWeights.size() * sizeof( float4 );
            }

            return bytes;
        };

        return sizeof( *this ) + size( mStroke.mBefore ) + size( mStroke.mAfter );
    }

    static auto ApplyTerrainErosionBrush( eastl::vector<f32> &heights, u32 width, u32 height,
        const renderer::WorldDescription &world, const float4x4 &transform, const TerrainBrushSettings &brush,
        float3 center, int x0, int x1, int y0, int y1, f32 strength ) -> bool {
        // Simulate only the brush patch. Large brushes use a bounded simulation
        // grid, then interpolate height DELTAS back to the original map. This
        // retains fine authored detail instead of replacing it by a coarse map.
        constexpr u32 maxPatchSide{ 129 };
        x0 = glm::max( x0 - 1, 0 );
        y0 = glm::max( y0 - 1, 0 );
        x1 = glm::min( x1 + 1, as<int>( width - 1 ) );
        y1 = glm::min( y1 + 1, as<int>( height - 1 ) );
        const auto patchWidth{ glm::min( as<u32>( x1 - x0 + 1 ), maxPatchSide ) };
        const auto patchHeight{ glm::min( as<u32>( y1 - y0 + 1 ), maxPatchSide ) };
        if ( patchWidth < 2 || patchHeight < 2 ) {
            return false;
        }
        const auto size{ world.GetWorldSize() };
        const auto scaleX{ glm::length( float3{ transform[0] } ) };
        const auto scaleY{ glm::length( float3{ transform[1] } ) };
        const auto scaleZ{ glm::length( float3{ transform[2] } ) };
        if ( scaleX < 0.0001f || scaleY < 0.0001f || scaleZ < 0.0001f ) {
            return false;
        }
        const auto read{ []( const eastl::vector<f32> &values, u32 columns, u32 rows, float2 point ) {
            point = glm::clamp( point, float2{}, float2{ columns - 1, rows - 1 } );
            const auto x{ as<u32>( std::floor( point.x ) ) };
            const auto y{ as<u32>( std::floor( point.y ) ) };
            const auto nx{ glm::min( x + 1, columns - 1 ) };
            const auto ny{ glm::min( y + 1, rows - 1 ) };
            const auto fraction{ glm::fract( point ) };
            return glm::mix( glm::mix( values[usize{ y } * columns + x], values[usize{ y } * columns + nx], fraction.x ),
                glm::mix( values[usize{ ny } * columns + x], values[usize{ ny } * columns + nx], fraction.x ), fraction.y );
        } };
        eastl::vector<f32> localHeights( usize{ patchWidth } * patchHeight );
        eastl::vector<f32> mask( localHeights.size() );
        const float2 extent{ as<f32>( x1 - x0 ), as<f32>( y1 - y0 ) };
        for ( u32 y{}; y < patchHeight; ++y ) {
            for ( u32 x{}; x < patchWidth; ++x ) {
                const float2 cell{ float2{ x0, y0 } + float2{ f32( x ) / ( patchWidth - 1 ), f32( y ) / ( patchHeight - 1 ) } * extent };
                const float2 uv{ cell / float2{ width - 1, height - 1 } };
                const auto normalized{ read( heights, width, height, cell ) };
                const float3 point{ transform * float4{ world.mOrigin.x + uv.x * size.x,
                    world.mBaseElevation + normalized * world.mHeightScale, world.mOrigin.y + uv.y * size.y, 1.0f } };
                const auto distance{ glm::length( float2{ point.x - center.x, point.z - center.z } ) / brush.mRadius };
                const auto index{ usize{ y } * patchWidth + x };
                localHeights[index] = normalized * world.mHeightScale * scaleY;
                mask[index] = 1.0f - glm::smoothstep( 1.0f - glm::clamp( brush.mFalloff, 0.001f, 1.0f ), 1.0f, distance );
            }
        }
        const auto original{ localHeights };
        const renderer::TerrainErosionPatch patch{
            .mHeights = { localHeights.data(), localHeights.size() },
            .mMask = { mask.data(), mask.size() },
            .mWidth = patchWidth,
            .mHeight = patchHeight,
            .mSpacing = size * float2{ scaleX, scaleZ } * extent /
                ( float2{ width - 1, height - 1 } * float2{ patchWidth - 1, patchHeight - 1 } ),
            .mOrigin = world.mOrigin + size * float2{ x0, y0 } / float2{ width - 1, height - 1 },
        };
        const bool changed{ brush.mSculptTool == TerrainSculptTool::eThermalErosion ?
            renderer::ApplyThermalErosion( patch, brush.mThermalErosion, strength ) :
            renderer::ApplyHydraulicErosion( patch, brush.mHydraulicErosion, strength ) };
        if ( !changed ) {
            return false;
        }
        for ( usize index{}; index < localHeights.size(); ++index ) {
            localHeights[index] -= original[index];
        }
        bool applied{};
        for ( int y{ y0 }; y <= y1; ++y ) {
            for ( int x{ x0 }; x <= x1; ++x ) {
                const auto index{ usize{ as<u32>( y ) } * width + x };
                const float2 uv{ float2{ x, y } / float2{ width - 1, height - 1 } };
                const float3 point{ transform * float4{ world.mOrigin.x + uv.x * size.x,
                    world.mBaseElevation + heights[index] * world.mHeightScale, world.mOrigin.y + uv.y * size.y, 1.0f } };
                if ( glm::length( float2{ point.x - center.x, point.z - center.z } ) >= brush.mRadius ) {
                    continue;
                }
                const auto coordinate{ ( float2{ x - x0, y - y0 } / extent ) * float2{ patchWidth - 1, patchHeight - 1 } };
                const auto before{ heights[index] };
                heights[index] += read( localHeights, patchWidth, patchHeight, coordinate ) / ( world.mHeightScale * scaleY );
                applied |= heights[index] != before;
            }
        }
        return applied;
    }

    MKT_NODISCARD static auto GetTerrainHeightSamples( const eastl::shared_ptr<const asset::Heightmap> &source,
        u32 width, u32 height ) -> eastl::vector<f32> {
        eastl::vector<f32> heights( usize{ width } * height, 0.0f );
        if ( !source ) {
            return heights;
        }
        // The sculpt grid uses the source's exact dimensions. Copy texels
        // directly, avoiding four bilinear reads and UV conversion per sample.
        // Heightmap already validates four-channel float/byte storage.
        constexpr usize channelCount{ 4 };
        const auto *pixels{ source->mImage->mBufferSpan->GetData() };
        if ( source->mImage->mFormat == asset::ImageFormat::eRGBA32_FLOAT ) {
            const auto *values{ static_cast<const f32 *>( pixels ) };
            for ( usize index{}; index < heights.size(); ++index ) {
                heights[index] = values[index * channelCount];
            }
        }
        else {
            const auto *values{ static_cast<const ubyte *>( pixels ) };
            for ( usize index{}; index < heights.size(); ++index ) {
                heights[index] = values[index * channelCount] / 255.0f;
            }
        }
        return heights;
    }

    auto ApplyTerrainBrush( scene::LandscapeComponent &landscape, const float4x4 &transform,
        const TerrainBrushSettings &brush, float3 center, f32 elapsed, bool reverse, f32 flattenHeight ) -> bool {
        const auto world{ landscape.GetWorldDescription() };
        const auto source{ landscape.GetHeightmap() };
        const auto paint{ landscape.GetPaintMap() };
        const bool sculpt{ brush.mMode == TerrainEditMode::eSculpt };
        if ( brush.mMode == TerrainEditMode::eGenerate || elapsed <= 0 || brush.mRadius <= 0 ||
             ( sculpt && world.mHeightScale <= .0001f ) || ( source && ( source->mWidth > 2049 || source->mHeight > 2049 ) ) ) {
            return false;
        }
        if ( const auto noise{ landscape.GetNoiseGeneration() }; noise && !source ) {
            return false;
        }
        const u32 width{ sculpt ? source ? source->mWidth : glm::min( world.GetResolutionX(), 1025u ) : paint ? paint->mWidth
                                                                                                              : glm::min( world.GetResolutionX(), 1025u ) };
        const u32 height{ sculpt ? source ? source->mHeight : glm::min( world.GetResolutionY(), 1025u ) : paint ? paint->mHeight
                                                                                                                : glm::min( world.GetResolutionY(), 1025u ) };
        const auto size{ world.GetWorldSize() };
        if ( glm::abs( glm::determinant( float3x3{ transform } ) ) < 1e-8f ) {
            return false;
        }
        const auto inverse{ glm::inverse( transform ) };
        const float3 localCenter{ inverse * float4{ center, 1 } };
        const float localRadius{ brush.mRadius * ( glm::length( float3{ inverse[0] } ) + glm::length( float3{ inverse[2] } ) ) };
        const auto centerUV{ ( float2{ localCenter.x, localCenter.z } - world.mOrigin ) / size };
        const auto radiusUV{ float2{ localRadius } / size };
        const int x0{ glm::clamp( as<int>( std::floor( ( centerUV.x - radiusUV.x ) * ( width - 1 ) ) ), 0, as<int>( width - 1 ) ) };
        const int x1{ glm::clamp( as<int>( std::ceil( ( centerUV.x + radiusUV.x ) * ( width - 1 ) ) ), 0, as<int>( width - 1 ) ) };
        const int y0{ glm::clamp( as<int>( std::floor( ( centerUV.y - radiusUV.y ) * ( height - 1 ) ) ), 0, as<int>( height - 1 ) ) };
        const int y1{ glm::clamp( as<int>( std::ceil( ( centerUV.y + radiusUV.y ) * ( height - 1 ) ) ), 0, as<int>( height - 1 ) ) };
        const auto sample{ [&]( float2 uv ) {
            return source ? source->Sample( uv ) : 0.0f;
        } };
        eastl::vector<f32> heights{};
        eastl::shared_ptr<renderer::TerrainPaintMap> weights{};
        if ( sculpt ) {
            heights = GetTerrainHeightSamples( source, width, height );
        }
        else {
            weights = eastl::make_shared<renderer::TerrainPaintMap>();
            weights->mWidth = width;
            weights->mHeight = height;
            if ( paint ) {
                weights->mWeights = paint->mWeights;
            }
            else {
                weights->mWeights.reserve( usize{ width } * height );
                const float2 texel{ 1.0f / ( width - 1 ), 1.0f / ( height - 1 ) };
                for ( u32 y{}; y < height; ++y ) {
                    for ( u32 x{}; x < width; ++x ) {
                        const float2 uv{ float( x ) / ( width - 1 ), float( y ) / ( height - 1 ) };
                        const float dx{ ( sample( uv + float2{ texel.x, 0 } ) - sample( uv - float2{ texel.x, 0 } ) ) * world.mHeightScale / ( 2 * size.x * texel.x ) };
                        const float dz{ ( sample( uv + float2{ 0, texel.y } ) - sample( uv - float2{ 0, texel.y } ) ) * world.mHeightScale / ( 2 * size.y * texel.y ) };
                        weights->mWeights.push_back( renderer::TerrainAutomaticWeights( sample( uv ), 1 / std::sqrt( 1 + dx * dx + dz * dz ), landscape.GetSurfaceSettings() ) );
                    }
                }
            }
        }
        bool changed{};
        const float strength{ glm::clamp( brush.mStrength, 0.0f, 1.0f ) * glm::min( elapsed, .1f ) };
        const float scaleY{ glm::max( glm::length( float3{ transform[1] } ), .001f ) };
        if ( sculpt && ( brush.mSculptTool == TerrainSculptTool::eThermalErosion || brush.mSculptTool == TerrainSculptTool::eHydraulicErosion ) ) {
            const bool eroded{ ApplyTerrainErosionBrush( heights, width, height, world, transform, brush, center,
                x0, x1, y0, y1, glm::clamp( strength * 15.0f, 0.0f, 1.0f ) ) };
            if ( eroded ) {
                landscape.SetSculptedHeightmap( asset::CreateHeightmap( width, height, heights ) );
            }
            return eroded;
        }

        for ( int y{ y0 }; y <= y1; ++y ) {
            for ( int x{ x0 }; x <= x1; ++x ) {
                const float2 uv{ float( x ) / ( width - 1 ), float( y ) / ( height - 1 ) };
                const float normalized{ sample( uv ) };
                const float3 point{ transform * float4{ world.mOrigin.x + uv.x * size.x, world.mBaseElevation + normalized * world.mHeightScale, world.mOrigin.y + uv.y * size.y, 1 } };
                const float distance{ glm::length( float2{ point.x - center.x, point.z - center.z } ) / brush.mRadius };
                if ( distance >= 1 ) {
                    continue;
                }
                const float inner{ 1 - glm::clamp( brush.mFalloff, .001f, 1.0f ) };
                const float influence{ 1 - glm::smoothstep( inner, 1.0f, distance ) };
                const auto index{ usize{ as<u32>( y ) } * width + x };
                if ( sculpt ) {
                    float value{ normalized };
                    if ( brush.mSculptTool == TerrainSculptTool::eRaiseLower ) {
                        value += ( reverse ? -1 : 1 ) * strength * influence * brush.mRadius * .2f / ( world.mHeightScale * scaleY );
                    }
                    else {
                        const float2 texel{ 1.0f / ( width - 1 ), 1.0f / ( height - 1 ) };
                        const float target{ brush.mSculptTool == TerrainSculptTool::eFlatten ? flattenHeight : ( sample( uv + float2{ texel.x, 0 } ) + sample( uv - float2{ texel.x, 0 } ) + sample( uv + float2{ 0, texel.y } ) + sample( uv - float2{ 0, texel.y } ) ) * .25f };
                        value = glm::mix( normalized, target, glm::clamp( strength * influence * 8, 0.0f, 1.0f ) );
                    }
                    heights[index] = value;
                    changed |= value != normalized;
                }
                else {
                    auto &weight{ weights->mWeights[index] };
                    const auto layer{ glm::min( brush.mLayer, renderer::kTerrainSurfaceLayerCount - 1 ) };
                    const float blend{ glm::clamp( strength * influence * 4, 0.0f, 1.0f ) };
                    float4 target{};
                    if ( reverse ) {
                        target = weight;
                        target[layer] = 0;
                        const float total{ glm::dot( target, float4{ 1 } ) };
                        if ( total > 1e-6f ) {
                            target /= total;
                        }
                        else {
                            target[( layer + 1 ) % renderer::kTerrainSurfaceLayerCount] = 1;
                        }
                    }
                    else {
                        target[layer] = 1;
                    }
                    const auto before{ weight };
                    weight = glm::mix( weight, target, blend );
                    changed |= weight != before;
                }
            }
        }
        if ( changed ) {
            if ( sculpt ) {
                landscape.SetSculptedHeightmap( asset::CreateHeightmap( width, height, heights ) );
            }
            else {
                landscape.SetPaintMap( weights );
            }
        }
        return changed;
    }

}// namespace mikoto::editor
