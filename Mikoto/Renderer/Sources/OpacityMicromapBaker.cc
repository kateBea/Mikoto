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

#include <EASTL/hash_map.h>
#include <EASTL/vector.h>

#include <Renderer/RayTracing/OpacityMicromapBaker.hh>

namespace mikoto::renderer {
    using namespace core;

    // A micro-triangle spans about this many texels across: finer only adds bits.
    static constexpr f32 kMicroTriangleTexels{ 8.0f };
    static constexpr u32 kMaxSubdivisionLevel{ 9 };

    // Texels added around a micro-triangle's box: one for the bilinear footprint, more for the
    // coarser mips that ray cones sample at a distance.
    static constexpr f32 kTexelMargin{ 2.0f };

    // A box with more texels than this is not searched; its micro-triangle stays opaque.
    static constexpr usize kMaxTexelsPerQuery{ 16384 };

    // Each micromap's states start on a 4-byte boundary.
    static constexpr usize kStateAlignment{ 4 };
    static constexpr u32 kBitsPerByte{ 8 };

    // The RGBA channel that carries alpha.
    static constexpr u32 kAlphaChannel{ 3 };
    static constexpr u32 kAlphaChannels{ 4 };
    static constexpr f32 kByteScale{ 1.0f / 255.0f };

    // ---------------------------------------------------------------------------------------------
    // Micro-triangle order
    // ---------------------------------------------------------------------------------------------
    // The bird curve: micro-triangle i of a level-L triangle as three barycentric corners ( u, v ),
    // the reference mapping of the Vulkan specification's micromap appendix ( also OptiX 7.6 ).

    static auto ExtractEvenBits( u32 x ) -> u32 {
        x &= 0x55555555u;
        x = ( x | ( x >> 1 ) ) & 0x33333333u;
        x = ( x | ( x >> 2 ) ) & 0x0f0f0f0fu;
        x = ( x | ( x >> 4 ) ) & 0x00ff00ffu;
        x = ( x | ( x >> 8 ) ) & 0x0000ffffu;
        return x;
    }

    // Exclusive prefix XOR.
    static auto PrefixEor( u32 x ) -> u32 {
        x ^= x >> 1;
        x ^= x >> 2;
        x ^= x >> 4;
        x ^= x >> 8;
        return x;
    }

    // Distance along the curve to discrete barycentrics.
    static auto IndexToDiscreteBarycentrics( const u32 index, u32 &u, u32 &v, u32 &w ) -> void {
        const u32 b0{ ExtractEvenBits( index ) };
        const u32 b1{ ExtractEvenBits( index >> 1 ) };
        const u32 fx{ PrefixEor( b0 ) };
        const u32 fy{ PrefixEor( b0 & ~b1 ) };
        const u32 t{ fy ^ b1 };

        u = ( fx & ~t ) | ( b0 & ~t ) | ( ~b0 & ~fx & t );
        v = fy ^ b0;
        w = ( ~fx & ~t ) | ( b0 & ~t ) | ( ~b0 & fx & t );
    }

    // The micro-triangle's three corners in the triangle's ( u, v ) barycentrics.
    static auto GetMicroTriangle( const u32 index, const u32 level ) -> eastl::array<float2, 3> {
        if ( level == 0 ) {
            return { float2{ 0.0f, 0.0f }, float2{ 1.0f, 0.0f }, float2{ 0.0f, 1.0f } };
        }

        u32 iu{};
        u32 iv{};
        u32 iw{};
        IndexToDiscreteBarycentrics( index, iu, iv, iw );

        const u32 mask{ ( 1u << level ) - 1u };
        iu &= mask;
        iv &= mask;
        iw &= mask;

        // Upright micro-triangles have an odd coordinate sum; the others point the other way.
        const bool upright{ ( ( iu ^ iv ^ iw ) & 1u ) != 0 };

        if ( !upright ) {
            ++iu;
            ++iv;
        }

        const f32 scale{ std::ldexp( 1.0f, -as<i32>( level ) ) };
        const f32 step{ upright ? scale : -scale };
        const float2 corner{ as<f32>( iu ) * scale, as<f32>( iv ) * scale };

        return { corner, corner + float2{ step, 0.0f }, corner + float2{ 0.0f, step } };
    }

    // ---------------------------------------------------------------------------------------------
    // Coverage bounds
    // ---------------------------------------------------------------------------------------------

    // The image's alpha, with the largest per row and per column, for boxes wider than the image.
    struct AlphaImage {
        u32 mWidth{};
        u32 mHeight{};
        eastl::vector<f32> mAlpha{};
        eastl::vector<f32> mRowMaximum{};
        eastl::vector<f32> mColumnMaximum{};
        f32 mMaximum{};
    };

    static auto ReadAlpha( const asset::Image &image ) -> eastl::optional<AlphaImage> {
        const bool bytes{ image.mFormat == asset::ImageFormat::eRGBA8_UINT };
        const bool floats{ image.mFormat == asset::ImageFormat::eRGBA32_FLOAT };

        if ( ( !bytes && !floats ) || image.mChannels != kAlphaChannels || !image.mBufferSpan || !image.mWidth || !image.mHeight ) {
            return eastl::nullopt;
        }

        AlphaImage result{ .mWidth = image.mWidth, .mHeight = image.mHeight };
        const usize count{ usize{ image.mWidth } * image.mHeight };
        result.mAlpha.resize( count );
        result.mRowMaximum.assign( image.mHeight, 0.0f );
        result.mColumnMaximum.assign( image.mWidth, 0.0f );

        const void *data{ image.mBufferSpan->GetData() };

        for ( usize texel{}; texel < count; ++texel ) {
            const f32 alpha{ bytes ? static_cast<const ubyte *>( data )[texel * kAlphaChannels + kAlphaChannel] * kByteScale
                                   : static_cast<const f32 *>( data )[texel * kAlphaChannels + kAlphaChannel] };
            const u32 x{ as<u32>( texel % image.mWidth ) };
            const u32 y{ as<u32>( texel / image.mWidth ) };
            result.mAlpha[texel] = alpha;
            result.mRowMaximum[y] = glm::max( result.mRowMaximum[y], alpha );
            result.mColumnMaximum[x] = glm::max( result.mColumnMaximum[x], alpha );
            result.mMaximum = glm::max( result.mMaximum, alpha );
        }

        return result;
    }

    // Repeat addressing, as the path tracer's material sampler.
    static auto Wrap( const i64 coordinate, const u32 size ) -> u32 {
        const i64 wrapped{ coordinate % i64{ size } };
        return as<u32>( wrapped < 0 ? wrapped + size : wrapped );
    }

    // The largest alpha any lookup inside a texel-space box could read; empty when the box is too
    // large to search, which keeps the micro-triangle opaque.
    static auto GetMaximumAlpha( const AlphaImage &image, const float2 minimum, const float2 maximum ) -> eastl::optional<f32> {
        // Bilinear lookups read the texels around the point less half a texel, plus the margin.
        const i64 x0{ as<i64>( std::floor( minimum.x - 0.5f - kTexelMargin ) ) };
        const i64 y0{ as<i64>( std::floor( minimum.y - 0.5f - kTexelMargin ) ) };
        const i64 x1{ as<i64>( std::floor( maximum.x - 0.5f + kTexelMargin ) ) + 1 };
        const i64 y1{ as<i64>( std::floor( maximum.y - 0.5f + kTexelMargin ) ) + 1 };
        const bool allColumns{ x1 - x0 + 1 >= i64{ image.mWidth } };
        const bool allRows{ y1 - y0 + 1 >= i64{ image.mHeight } };

        if ( allColumns && allRows ) {
            return image.mMaximum;
        }

        f32 largest{};

        if ( allColumns ) {
            for ( i64 y{ y0 }; y <= y1; ++y ) {
                largest = glm::max( largest, image.mRowMaximum[Wrap( y, image.mHeight )] );
            }

            return largest;
        }

        if ( allRows ) {
            for ( i64 x{ x0 }; x <= x1; ++x ) {
                largest = glm::max( largest, image.mColumnMaximum[Wrap( x, image.mWidth )] );
            }

            return largest;
        }

        if ( as<usize>( ( x1 - x0 + 1 ) * ( y1 - y0 + 1 ) ) > kMaxTexelsPerQuery ) {
            return eastl::nullopt;
        }

        for ( i64 y{ y0 }; y <= y1; ++y ) {
            const usize row{ usize{ Wrap( y, image.mHeight ) } * image.mWidth };

            for ( i64 x{ x0 }; x <= x1; ++x ) {
                largest = glm::max( largest, image.mAlpha[row + Wrap( x, image.mWidth )] );
            }
        }

        return largest;
    }

    // Whether a coverage bound means every hit there is rejected.
    static auto IsRejected( const OpacityMicromapInputs &inputs, const f32 coverage ) -> bool {
        return inputs.mBlend ? coverage <= 0.0f : coverage < inputs.mCutoff;
    }

    // The base colour's lookup coordinate, as the shader forms it: the material's UV transform,
    // then the role's texture transform rows ( KHR_texture_transform ).
    static auto TransformUv( const OpacityMicromapInputs &inputs, const float2 uv ) -> float2 {
        const float2 material{ uv * float2{ inputs.mUvTransform.x, inputs.mUvTransform.y } + float2{ inputs.mUvTransform.z, inputs.mUvTransform.w } };
        const auto &rows{ inputs.mTextureTransform };

        return float2{ rows[0].x * material.x + rows[0].y * material.y + rows[0].z, rows[1].x * material.x + rows[1].y * material.y + rows[1].z };
    }

    // ---------------------------------------------------------------------------------------------
    // Baking
    // ---------------------------------------------------------------------------------------------

    auto BakeOpacityMicromap( const OpacityMicromapInputs &inputs ) -> eastl::optional<rhi::OpacityMicromapCreateDescription> {
        eastl::optional<AlphaImage> image{};

        if ( inputs.mImage ) {
            image = ReadAlpha( *inputs.mImage );

            if ( !image ) {
                return eastl::nullopt;
            }
        }

        const float2 size{ image ? float2{ as<f32>( image->mWidth ), as<f32>( image->mHeight ) } : float2{ 1.0f } };
        const usize triangleCount{ inputs.mIndices.size() / 3 };

        rhi::OpacityMicromapCreateDescription result{ .mName = "Opacity Micromap" };
        result.mIndices.resize( triangleCount );

        // Identical micromaps ( repeated cards with the same UVs ) are stored once.
        eastl::hash_map<u64, i32> unique{};
        eastl::vector<ubyte> states{};
        bool anyTransparent{};

        for ( usize triangle{}; triangle < triangleCount; ++triangle ) {
            eastl::array<float2, 3> texels{};
            f32 vertexAlpha{};

            for ( u32 corner{}; corner < 3; ++corner ) {
                const u32 vertex{ inputs.mIndices[triangle * 3 + corner] };
                const float2 uv{ vertex < inputs.mUvs.size() ? inputs.mUvs[vertex] : float2{ 0.0f } };
                texels[corner] = TransformUv( inputs, uv ) * size;
                // Vertex alpha is linear over the triangle: its largest value is at a corner.
                vertexAlpha = glm::max( vertexAlpha, vertex < inputs.mColors.size() ? inputs.mColors[vertex].w : 1.0f );
            }

            const f32 scale{ inputs.mOpacity * vertexAlpha };
            const float2 minimum{ glm::min( texels[0], glm::min( texels[1], texels[2] ) ) };
            const float2 maximum{ glm::max( texels[0], glm::max( texels[1], texels[2] ) ) };

            // Untextured coverage is constant over the triangle.
            const auto whole{ image ? GetMaximumAlpha( *image, minimum, maximum ) : eastl::optional<f32>{ 1.0f } };

            if ( whole && IsRejected( inputs, *whole * scale ) ) {
                result.mIndices[triangle] = rhi::kOpacityMicromapFullyTransparent;
                anyTransparent = true;
                continue;
            }

            if ( !image ) {
                result.mIndices[triangle] = rhi::kOpacityMicromapFullyOpaque;
                continue;
            }

            const f32 extent{ glm::max( maximum.x - minimum.x, maximum.y - minimum.y ) };
            const u32 level{ extent > kMicroTriangleTexels
                                 ? glm::min( as<u32>( std::ceil( std::log2( extent / kMicroTriangleTexels ) ) ), kMaxSubdivisionLevel )
                                 : 0u };
            const u32 microTriangles{ 1u << ( 2 * level ) };
            const usize bytes{ ( ( microTriangles + kBitsPerByte - 1 ) / kBitsPerByte + kStateAlignment - 1 ) / kStateAlignment * kStateAlignment };

            states.assign( bytes, ubyte{ 0 } );
            bool transparent{};

            for ( u32 micro{}; micro < microTriangles; ++micro ) {
                const auto corners{ GetMicroTriangle( micro, level ) };
                float2 low{ std::numeric_limits<f32>::max() };
                float2 high{ std::numeric_limits<f32>::lowest() };

                for ( const auto &barycentric: corners ) {
                    const float2 texel{ texels[0] * ( 1.0f - barycentric.x - barycentric.y ) + texels[1] * barycentric.x + texels[2] * barycentric.y };
                    low = glm::min( low, texel );
                    high = glm::max( high, texel );
                }

                const auto alpha{ GetMaximumAlpha( *image, low, high ) };

                if ( alpha && IsRejected( inputs, *alpha * scale ) ) {
                    transparent = true;
                }
                else {
                    states[micro / kBitsPerByte] |= ubyte( 1u << ( micro % kBitsPerByte ) );
                }
            }

            if ( !transparent ) {
                result.mIndices[triangle] = rhi::kOpacityMicromapFullyOpaque;
                continue;
            }

            anyTransparent = true;

            // FNV-1a over the level and the states.
            u64 hash{ 1469598103934665603ull ^ level };

            for ( const auto byte: states ) {
                hash = ( hash ^ byte ) * 1099511628211ull;
            }

            const auto [slot, added]{ unique.try_emplace( hash, as<i32>( result.mMicromaps.size() ) ) };

            if ( added ) {
                result.mMicromaps.push_back( rhi::OpacityMicromapTriangle{
                    .mByteOffset = as<u32>( result.mStates.size() ),
                    .mSubdivisionLevel = as<u16>( level ),
                    .mFormat = rhi::OpacityMicromapFormat::eTwoState,
                } );
                result.mStates.insert( result.mStates.end(), states.begin(), states.end() );
            }

            result.mIndices[triangle] = slot->second;
        }

        if ( !anyTransparent ) {
            return eastl::nullopt;
        }

        return result;
    }

}// namespace mikoto::renderer
