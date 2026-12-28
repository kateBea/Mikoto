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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Application/FaceShadowView.hh>
#include <Application/ParallelRows.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    using material::AnimePart;

    static constexpr glm::u8vec4 kBackground{ 59, 65, 72, 255 };
    static constexpr glm::u8vec4 kEdgeBefore{ 30, 120, 235, 255 };
    static constexpr glm::u8vec4 kIslandBorder{ 51, 140, 237, 255 };
    static constexpr f32 kWhite{ 255.0f };
    static constexpr f32 kHalf{ 0.5f };

    // Lengths in half widths of a face. A texel is seen if nothing lies farther before it than this.
    static constexpr f32 kSeenDepth{ 0.04f };

    // An outline is drawn where the next surface lies this much deeper.
    static constexpr f32 kOutlineDepth{ 0.12f };

    // The sun of the finished view stands this high, so that the hair's shadow falls down a little.
    static constexpr f32 kSunHeight{ glm::radians( 30.0f ) };

    // Hair before the face, as LightingAnime_Comp.slang finds it. In metres.
    static constexpr f32 kHairShadeReach{ 0.016f };
    static constexpr f32 kHairShadeDrop{ 0.25f };
    static constexpr f32 kHairShadeGap{ 0.002f };
    static constexpr f32 kHairShadeDepth{ 0.24f };

    // How soft a painted edge looks between texels.
    static constexpr f32 kEdgeSharpness{ 3.0f };

    MKT_NODISCARD static auto IsAlwaysLit( const AnimePart part ) -> bool {
        return part == AnimePart::eEyes || part == AnimePart::eLens;
    }

    // Reads a texture's color between texels, with repetition.
    MKT_NODISCARD static auto SampleColor( const FaceShadowSurface &surface, const float2 &uv ) -> float4 {
        if ( surface.mPixels.empty() ) {
            return float4{ glm::pow( glm::max( surface.mColor, float3{ 0.0f } ), float3{ 1.0f / 2.2f } ), 1.0f } * kWhite;
        }

        const glm::ivec2 size{ surface.mWidth, surface.mHeight };
        const float2 place{ ( uv - glm::floor( uv ) ) * float2{ size } - kHalf };
        const glm::ivec2 low{ glm::floor( place ) };
        const float2 share{ place - float2{ low } };

        const auto read{ [&]( const i32 x, const i32 y ) {
            const glm::ivec2 at{ ( low + glm::ivec2{ x, y } + size ) % size };
            return float4{ surface.mPixels[static_cast<usize>( at.y ) * size.x + at.x] };
        } };

        return glm::mix( glm::mix( read( 0, 0 ), read( 1, 0 ), share.x ), glm::mix( read( 0, 1 ), read( 1, 1 ), share.x ), share.y );
    }

    // Reads what @p read says about texels, between them. Outside of the islands the nearest texel counts.
    template<typename Read>
    MKT_NODISCARD static auto SampleTexels( const FaceTexels &texels, const float2 &uv, Read &&read ) -> f32 {
        const auto size{ static_cast<i32>( texels.mSize ) };
        const float2 place{ ( uv - glm::floor( uv ) ) * static_cast<f32>( size ) - kHalf };
        const glm::ivec2 low{ glm::floor( place ) };
        const float2 share{ place - float2{ low } };

        const auto at{ [&]( const i32 x, const i32 y ) {
            const auto column{ glm::clamp( low.x + x, 0, size - 1 ) };
            const auto row{ glm::clamp( low.y + y, 0, size - 1 ) };
            return read( texels.mNearest[static_cast<usize>( row ) * size + column] );
        } };

        return glm::mix( glm::mix( at( 0, 0 ), at( 1, 0 ), share.x ), glm::mix( at( 0, 1 ), at( 1, 1 ), share.x ), share.y );
    }

    // =================================================
    // What each pixel shows

    auto FaceShadowView::GetAxes( const FaceShadowCamera &camera ) -> glm::mat3 {
        const float3 toward{ std::sin( camera.mYaw ) * std::cos( camera.mPitch ), std::sin( camera.mPitch ), std::cos( camera.mYaw ) * std::cos( camera.mPitch ) };
        const float3 right{ std::cos( camera.mYaw ), 0.0f, -std::sin( camera.mYaw ) };
        return { right, glm::cross( toward, right ), toward };
    }

    auto FaceShadowView::Render( const FaceShadowModel &model, const FaceShadowCamera &camera, const uint2 &size, const bool showsAll ) -> void {
        mCamera = camera;
        mSize = size;
        mSampled = size * kSamples;

        const auto count{ static_cast<usize>( mSampled.x ) * mSampled.y };
        mDepths.assign( count, std::numeric_limits<f32>::lowest() );
        mSurfaces.assign( count, kNoSurface );
        mShown.resize( count );

        // Places in samples, and how near the eye they are.
        const auto axes{ GetAxes( camera ) };
        const f32 scale{ camera.mScale * static_cast<f32>( kSamples ) };
        eastl::vector<float3> places( model.mPlaces.size() );

        RunRows( static_cast<u32>( places.size() ), [&]( const u32 begin, const u32 end ) {
            for ( u32 vertex{ begin }; vertex < end; ++vertex ) {
                const float3 seen{ model.mPlaces[vertex] * axes };
                places[vertex] = {
                    ( seen.x - camera.mCenter.x ) * scale + static_cast<f32>( mSampled.x ) * kHalf - kHalf,
                    ( camera.mCenter.y - seen.y ) * scale + static_cast<f32>( mSampled.y ) * kHalf - kHalf,
                    seen.z,
                };
            }
        } );

        const auto indexCount{ showsAll ? static_cast<u32>( model.mIndices.size() ) : model.mParts.front().mIndexCount };

        RunRows( mSampled.y, [&]( const u32 begin, const u32 end ) {
            RasterizeRows( model, places, indexCount, begin, end );
        } );
    }

    auto FaceShadowView::RasterizeRows( const FaceShadowModel &model, const eastl::span<const float3> places, const u32 indexCount, const u32 begin, const u32 end ) -> void {
        const auto axes{ GetAxes( mCamera ) };

        for ( const auto &part: model.mParts ) {
            if ( part.mFirstIndex >= indexCount ) {
                break;
            }

            const auto &surface{ model.mSurfaces[part.mSurface] };

            for ( u32 corner{ part.mFirstIndex }; corner + 2 < part.mFirstIndex + part.mIndexCount; corner += 3 ) {
                const eastl::array<u32, 3> vertices{ model.mIndices[corner], model.mIndices[corner + 1], model.mIndices[corner + 2] };
                const auto &a{ places[vertices[0]] };
                const auto &b{ places[vertices[1]] };
                const auto &c{ places[vertices[2]] };
                const i32 top{ glm::max( static_cast<i32>( std::ceil( glm::min( a.y, glm::min( b.y, c.y ) ) ) ), static_cast<i32>( begin ) ) };
                const i32 bottom{ glm::min( static_cast<i32>( std::floor( glm::max( a.y, glm::max( b.y, c.y ) ) ) ), static_cast<i32>( end ) - 1 ) };

                if ( top > bottom ) {
                    continue;
                }

                // Rows go down, so a triangle that turns to the left faces the eye where this is below 0.
                const f32 area{ ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ) };

                if ( area == 0.0f || ( area > 0.0f && !surface.mIsDoubleSided ) ) {
                    continue;
                }

                const i32 first{ glm::max( static_cast<i32>( std::ceil( glm::min( a.x, glm::min( b.x, c.x ) ) ) ), 0 ) };
                const i32 last{ glm::min( static_cast<i32>( std::floor( glm::max( a.x, glm::max( b.x, c.x ) ) ) ), static_cast<i32>( mSampled.x ) - 1 ) };

                for ( i32 row{ top }; row <= bottom; ++row ) {
                    for ( i32 column{ first }; column <= last; ++column ) {
                        const float2 offset{ static_cast<f32>( column ) - a.x, static_cast<f32>( row ) - a.y };
                        const f32 second{ ( offset.x * ( c.y - a.y ) - offset.y * ( c.x - a.x ) ) / area };
                        const f32 third{ ( ( b.x - a.x ) * offset.y - ( b.y - a.y ) * offset.x ) / area };

                        if ( second < 0.0f || third < 0.0f || second + third > 1.0f ) {
                            continue;
                        }

                        const f32 depth{ a.z + ( b.z - a.z ) * second + ( c.z - a.z ) * third };
                        const auto sample{ static_cast<usize>( row ) * mSampled.x + column };

                        if ( depth <= mDepths[sample] ) {
                            continue;
                        }

                        const auto blend{ [&]( const auto &values ) {
                            return values[vertices[0]] * ( 1.0f - second - third ) + values[vertices[1]] * second + values[vertices[2]] * third;
                        } };
                        const auto color{ SampleColor( surface, blend( model.mColorUvs ) ) };

                        if ( color.a < surface.mAlphaCutoff * kWhite ) {
                            continue;
                        }

                        auto normal{ blend( model.mNormals ) };
                        normal = glm::dot( normal, axes[2] ) < 0.0f && surface.mIsDoubleSided ? -normal : normal;
                        mDepths[sample] = depth;
                        mSurfaces[sample] = static_cast<ubyte>( part.mSurface );
                        mShown[sample] = {
                            .mColor = glm::u8vec4{ color },
                            .mMapUv = part.mFirstIndex == 0 ? blend( model.mMapUvs ) : float2{ 0.0f },
                            .mNormal = normal,
                        };
                    }
                }
            }
        }
    }

    // =================================================
    // Light

    auto FaceShadowView::IsShadedByHair( const FaceShadowModel &model, const usize sample, const glm::ivec2 &offset ) const -> bool {
        const glm::ivec2 beside{ glm::ivec2{ sample % mSampled.x, sample / mSampled.x } + offset };

        if ( glm::any( glm::lessThan( beside, glm::ivec2{ 0 } ) ) || glm::any( glm::greaterThanEqual( beside, glm::ivec2{ mSampled } ) ) ) {
            return false;
        }

        const auto other{ static_cast<usize>( beside.y ) * mSampled.x + beside.x };
        const f32 distance{ ( mDepths[other] - mDepths[sample] ) * model.mRadius };
        return mSurfaces[other] != kNoSurface && model.mSurfaces[mSurfaces[other]].mSettings.mPart == AnimePart::eHair && distance > kHairShadeGap && distance < kHairShadeDepth;
    }

    auto FaceShadowView::HasOutline( const FaceShadowModel &model, const u32 column, const u32 row ) const -> bool {
        const auto sample{ static_cast<usize>( row ) * mSampled.x + column };
        const auto &settings{ model.mSurfaces[mSurfaces[sample]].mSettings };

        if ( !settings.DrawsOutline() ) {
            return false;
        }

        // A slanted surface goes deeper by itself.
        const f32 facing{ glm::max( glm::abs( glm::dot( glm::normalize( mShown[sample].mNormal ), GetAxes( mCamera )[2] ) ), 0.2f ) };
        const auto reach{ glm::max( static_cast<i32>( settings.mOutlineWidth * static_cast<f32>( kSamples ) * kHalf + kHalf ), 1 ) };
        const f32 least{ kOutlineDepth + static_cast<f32>( reach ) / ( mCamera.mScale * static_cast<f32>( kSamples ) * facing ) };

        const auto isDeeper{ [&]( const i32 x, const i32 y ) {
            const glm::ivec2 beside{ static_cast<i32>( column ) + x, static_cast<i32>( row ) + y };

            if ( glm::any( glm::lessThan( beside, glm::ivec2{ 0 } ) ) || glm::any( glm::greaterThanEqual( beside, glm::ivec2{ mSampled } ) ) ) {
                return false;
            }

            return mDepths[static_cast<usize>( beside.y ) * mSampled.x + beside.x] < mDepths[sample] - least;
        } };

        return isDeeper( reach, 0 ) || isDeeper( -reach, 0 ) || isDeeper( 0, reach ) || isDeeper( 0, -reach );
    }

    auto FaceShadowView::Shade( const FaceShadowModel &model, const FaceTexels &texels, const FaceShadowMap &map, const eastl::span<const f32> values, const FaceShadowLight &light ) const
        -> eastl::vector<glm::u8vec4> {
        const auto &counts{ map.GetCounts( texels, light.mSide ) };
        const auto &face{ model.mSurfaces.front().mSettings };
        const f32 side{ light.mSide == FaceLightSide::eRight ? 1.0f : -1.0f };
        const float3 toLight{ side * std::sin( light.mAngle ) * std::cos( kSunHeight ), std::sin( kSunHeight ), std::cos( light.mAngle ) * std::cos( kSunHeight ) };
        const float3 seenLight{ toLight * GetAxes( mCamera ) };
        const glm::ivec2 toHair{ float2{ seenLight.x, -glm::max( seenLight.y, kHairShadeDrop ) } * kHairShadeReach / model.mRadius * mCamera.mScale * static_cast<f32>( kSamples ) };
        const bool hasEdge{ light.mShowsEdgeBefore && light.mPaintedAngle && *light.mPaintedAngle > 0 };

        // How much of a painted angle's light a spot gets.
        const auto getPainted{ [&]( const float2 &uv, const u32 angle ) {
            const f32 lit{ SampleTexels( texels, uv, [&]( const u32 texel ) { return counts[texel] > angle ? 1.0f : 0.0f; } ) };
            return glm::clamp( ( lit - kHalf ) * kEdgeSharpness + kHalf, 0.0f, 1.0f );
        } };

        // As GetAnimeFacing in base/AnimeShading.slang.
        const auto getFinished{ [&]( const float2 &uv ) {
            const f32 softness{ glm::max( face.mSoftness, 1.0e-4f ) };
            const f32 angle{ glm::mix( softness, 1.0f - softness, FaceShadowMap::GetMapValue( light.mAngle ) ) };
            return glm::smoothstep( angle - softness, angle + softness, SampleTexels( texels, uv, [&]( const u32 texel ) { return values[texel]; } ) );
        } };

        const auto getLit{ [&]( const usize sample ) {
            const auto &settings{ model.mSurfaces[mSurfaces[sample]].mSettings };
            const auto &shown{ mShown[sample] };

            if ( mSurfaces[sample] == 0 ) {
                const f32 lit{ light.mPaintedAngle ? getPainted( shown.mMapUv, *light.mPaintedAngle ) : getFinished( shown.mMapUv ) };
                return light.mIsFinished && lit > 0.0f && IsShadedByHair( model, sample, toHair ) ? 0.0f : lit;
            }

            if ( !light.mIsFinished || IsAlwaysLit( settings.mPart ) ) {
                return 1.0f;
            }

            const f32 softness{ glm::max( settings.mSoftness, 1.0e-4f ) };
            const f32 facing{ glm::dot( glm::normalize( shown.mNormal ), toLight ) * kHalf + kHalf };
            return glm::smoothstep( settings.mEdge - softness, settings.mEdge + softness, facing );
        } };

        const auto isBefore{ [&]( const usize sample ) {
            return getPainted( mShown[sample].mMapUv, *light.mPaintedAngle - 1 ) > kHalf;
        } };

        const auto shadeSample{ [&]( const u32 column, const u32 row ) -> float3 {
            const auto sample{ static_cast<usize>( row ) * mSampled.x + column };

            if ( mSurfaces[sample] == kNoSurface ) {
                return float3{ kBackground };
            }

            if ( hasEdge && mSurfaces[sample] == 0 ) {
                const auto right{ column + kSamples < mSampled.x ? sample + kSamples : sample };
                const auto below{ row + kSamples < mSampled.y ? sample + static_cast<usize>( mSampled.x ) * kSamples : sample };
                const bool isLit{ isBefore( sample ) };

                if ( ( mSurfaces[right] == 0 && isBefore( right ) != isLit ) || ( mSurfaces[below] == 0 && isBefore( below ) != isLit ) ) {
                    return float3{ kEdgeBefore };
                }
            }

            const auto &settings{ model.mSurfaces[mSurfaces[sample]].mSettings };
            const float3 color{ mShown[sample].mColor };
            const float3 shown{ color * glm::mix( settings.mShadowTints.front(), float3{ 1.0f }, getLit( sample ) ) };
            return HasOutline( model, column, row ) ? shown * settings.mOutlineShade : shown;
        } };

        eastl::vector<glm::u8vec4> pixels( static_cast<usize>( mSize.x ) * mSize.y );

        RunRows( mSize.y, [&]( const u32 begin, const u32 end ) {
            for ( u32 row{ begin }; row < end; ++row ) {
                for ( u32 column{}; column < mSize.x; ++column ) {
                    float3 sum{ 0.0f };

                    for ( u32 index{}; index < kSamples * kSamples; ++index ) {
                        sum += shadeSample( column * kSamples + index % kSamples, row * kSamples + index / kSamples );
                    }

                    pixels[static_cast<usize>( row ) * mSize.x + column] = glm::u8vec4{ sum / static_cast<f32>( kSamples * kSamples ) + kHalf, 255 };
                }
            }
        } );

        return pixels;
    }

    // =================================================
    // Texels

    auto FaceShadowView::PlaceTexels( const FaceTexels &texels, const bool isReflected ) -> void {
        static constexpr f32 kHidden{ std::numeric_limits<f32>::quiet_NaN() };
        const auto axes{ GetAxes( mCamera ) };
        mTexelPlaces.resize( texels.mPlaces.size() );

        RunRows( texels.mSize, [&]( const u32 begin, const u32 end ) {
            for ( usize texel{ static_cast<usize>( begin ) * texels.mSize }; texel < static_cast<usize>( end ) * texels.mSize; ++texel ) {
                mTexelPlaces[texel] = float2{ kHidden };

                if ( !texels.mIsCovered[texel] ) {
                    continue;
                }

                auto spot{ texels.mPlaces[texel] };
                spot.x = isReflected ? -spot.x : spot.x;
                const float3 seen{ spot * axes };
                const float2 place{ ( seen.x - mCamera.mCenter.x ) * mCamera.mScale + static_cast<f32>( mSize.x ) * kHalf,
                    ( mCamera.mCenter.y - seen.y ) * mCamera.mScale + static_cast<f32>( mSize.y ) * kHalf };

                if ( place.x < 0.0f || place.y < 0.0f || place.x >= static_cast<f32>( mSize.x ) || place.y >= static_cast<f32>( mSize.y ) ) {
                    continue;
                }

                const uint2 at{ place * static_cast<f32>( kSamples ) };
                const auto sample{ static_cast<usize>( at.y ) * mSampled.x + at.x };

                if ( mDepths[sample] < seen.z + kSeenDepth ) {
                    mTexelPlaces[texel] = place;
                }
            }
        } );
    }

    auto FaceShadowView::GetTexelPlace( const usize texel ) const -> const float2 & {
        return mTexelPlaces[texel];
    }

    auto FaceShadowView::GetSize() const -> const uint2 & {
        return mSize;
    }

    // =================================================
    // The map

    auto MakeMapPicture( const FaceTexels &texels, const eastl::span<const f32> right, const eastl::span<const f32> left, const bool hasBorders ) -> eastl::vector<glm::u8vec4> {
        const auto size{ texels.mSize };
        eastl::vector<glm::u8vec4> pixels( texels.mPlaces.size() );

        RunRows( size, [&]( const u32 begin, const u32 end ) {
            for ( u32 row{ begin }; row < end; ++row ) {
                for ( u32 column{}; column < size; ++column ) {
                    const auto texel{ static_cast<usize>( row ) * size + column };
                    const auto red{ static_cast<ubyte>( right[texel] * kWhite + kHalf ) };
                    const auto green{ static_cast<ubyte>( left[texel] * kWhite + kHalf ) };
                    pixels[texel] = { red, green, red, 255 };

                    if ( !hasBorders ) {
                        continue;
                    }

                    const auto isCovered{ [&]( const u32 x, const u32 y ) {
                        return texels.mIsCovered[static_cast<usize>( glm::min( y, size - 1 ) ) * size + glm::min( x, size - 1 )] != 0;
                    } };
                    const bool isInside{ isCovered( column, row ) };
                    const bool isBorder{ isCovered( column + 2, row ) != isInside || isCovered( column, row + 2 ) != isInside };
                    pixels[texel] = isBorder ? kIslandBorder : isInside ? pixels[texel] : kBackground;
                }
            }
        } );

        return pixels;
    }
}// namespace mikoto::editor
