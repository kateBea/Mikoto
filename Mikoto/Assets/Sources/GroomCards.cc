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


#include <algorithm>
#include <cmath>
#include <limits>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>
#include <EASTL/span.h>

#include <Assets/GroomCards.hh>
#include <Assets/ImageProcessing.hh>

#include <Core/Profiler.hh>

#include <Memory/BufferSpan.hh>

namespace mikoto::asset {

    using namespace core;

    // More strands than this add nothing to a picture; each of the others then counts for several.
    static constexpr u32 kMostPictureStrands{ 65'536 };
    static constexpr u32 kBundleRounds{ 5 };
    static constexpr u32 kAxisRounds{ 12 };
    static constexpr f32 kWidestShare{ 0.95f };  // of a bundle's strands lie on its card
    static constexpr f32 kOutwardWeight{ 0.25f };// how much a card would rather lie flat on the head
    static constexpr f32 kDarkestStrand{ 0.72f };
    static constexpr u32 kCellMargin{ 2 };       // texels around a card's picture
    static constexpr u32 kCellAspect{ 4 };       // a card's picture is this much longer than it is wide

    // Where a strand is at a share of its length.
    static auto GetPoint( const Groom &groom, const u32 strand, const f32 share ) -> float4 {
        const auto place{ share * static_cast<f32>( groom.mPointsPerStrand - 1 ) };
        const auto first{ eastl::min( static_cast<u32>( place ), groom.mPointsPerStrand - 2 ) };
        const auto *points{ groom.mPoints.data() + usize{ strand } * groom.mPointsPerStrand + first };
        return glm::mix( points[0], points[1], place - static_cast<f32>( first ) );
    }

    using Shape = eastl::array<float3, 3>;

    static auto GetShape( const Groom &groom, const u32 strand ) -> Shape {
        return { float3{ GetPoint( groom, strand, 0.0f ) }, float3{ GetPoint( groom, strand, 0.5f ) }, float3{ GetPoint( groom, strand, 1.0f ) } };
    }

    static auto GetDistance( const Shape &a, const Shape &b ) -> f32 {
        const auto root{ a[0] - b[0] };
        const auto middle{ a[1] - b[1] };
        const auto tip{ a[2] - b[2] };
        return glm::dot( root, root ) + glm::dot( middle, middle ) + 0.5f * glm::dot( tip, tip );
    }

    // Strands into bundles of similar ones; empty bundles are left out.
    static auto GatherBundles( const Groom &groom, const u32 stride, const u32 count ) -> eastl::vector<eastl::vector<u32>> {
        const u32 strands{ groom.GetStrandCount() / stride };
        eastl::vector<Shape> shapes( strands );

        for ( u32 index{}; index < strands; ++index ) {
            shapes[index] = GetShape( groom, index * stride );
        }

        eastl::vector<Shape> middles( count );

        for ( u32 bundle{}; bundle < count; ++bundle ) {
            middles[bundle] = shapes[static_cast<usize>( bundle ) * strands / count];
        }

        eastl::vector<u32> owners( strands );

        for ( u32 round{}; round < kBundleRounds; ++round ) {
            eastl::vector<Shape> sums( count, Shape{} );
            eastl::vector<u32> sizes( count );

            for ( u32 index{}; index < strands; ++index ) {
                f32 nearest{ std::numeric_limits<f32>::max() };

                for ( u32 bundle{}; bundle < count; ++bundle ) {
                    if ( const auto distance{ GetDistance( shapes[index], middles[bundle] ) }; distance < nearest ) {
                        nearest = distance;
                        owners[index] = bundle;
                    }
                }

                for ( usize part{}; part < shapes[index].size(); ++part ) {
                    sums[owners[index]][part] += shapes[index][part];
                }

                ++sizes[owners[index]];
            }

            for ( u32 bundle{}; bundle < count; ++bundle ) {
                for ( usize part{}; part < sums[bundle].size() && sizes[bundle] != 0; ++part ) {
                    middles[bundle][part] = sums[bundle][part] / static_cast<f32>( sizes[bundle] );
                }
            }
        }

        eastl::vector<eastl::vector<u32>> bundles( count );

        for ( u32 index{}; index < strands; ++index ) {
            bundles[owners[index]].push_back( index * stride );
        }

        bundles.erase( eastl::remove_if( bundles.begin(), bundles.end(), []( const auto &bundle ) {
            return bundle.empty();
        } ), bundles.end() );
        return bundles;
    }

    GroomCards::GroomCards( const Groom &groom, const GroomCardShape &shape )
        : mPointsPerCard{ glm::clamp( shape.mPoints, 2u, kMaxGroomCardPoints ) },
          mTextureSize{ glm::clamp( shape.mTextureSize, 256u, 8'192u ) } {
        MKT_BEGIN_PROFILER();

        const u32 stride{ ( groom.GetStrandCount() + kMostPictureStrands - 1 ) / kMostPictureStrands };
        const u32 count{ glm::clamp( shape.mCount, 1u, eastl::min( kMaxGroomCards, groom.GetStrandCount() / stride ) ) };
        const auto bundles{ GatherBundles( groom, stride, count ) };
        const auto columns{ static_cast<u32>( std::ceil( std::sqrt( static_cast<f32>( bundles.size() * kCellAspect ) ) ) ) };
        const uint2 cells{ columns, ( static_cast<u32>( bundles.size() ) + columns - 1 ) / columns };

        // x how many strands lie over a texel, y the sum of their brightness.
        eastl::vector<float2> picture( usize{ mTextureSize } * mTextureSize, float2{ 0.0f } );

        for ( const auto &bundle: bundles ) {
            AddCard( groom, { bundle.data(), bundle.size() }, static_cast<f32>( stride ), cells, picture );
        }

        MakeImage( picture );
    }

    auto GroomCards::AddCard( const Groom &groom, const eastl::span<const u32> strands, const f32 widthScale, const uint2 cells,
        eastl::vector<float2> &picture ) -> void {
        const auto index{ static_cast<u32>( mCards.size() ) };
        const auto share{ [this]( const u32 point ) { return static_cast<f32>( point ) / static_cast<f32>( mPointsPerCard - 1 ); } };
        const auto head{ 0.5f * ( groom.mMinimum + groom.mMaximum ) };

        // The mean of the bundle.
        eastl::vector<float3> middle( mPointsPerCard );

        for ( u32 point{}; point < mPointsPerCard; ++point ) {
            for ( const auto strand: strands ) {
                middle[point] += float3{ GetPoint( groom, strand, share( point ) ) };
            }

            middle[point] /= static_cast<f32>( strands.size() );
        }

        const auto getTangent{ [&]( const u32 point ) {
            const auto along{ middle[eastl::min( point + 1, mPointsPerCard - 1 )] - middle[point > 0 ? point - 1 : 0] };
            return glm::dot( along, along ) > 0.0f ? glm::normalize( along ) : float3{ 0.0f, -1.0f, 0.0f };
        } };

        // Which way the bundle is widest: the main axis of how its strands spread, with a wish to lie flat on the head.
        float3x3 spread{ 0.0f };
        float3 flat{ 0.0f };

        for ( u32 point{}; point < mPointsPerCard; ++point ) {
            const auto tangent{ getTangent( point ) };
            flat += glm::cross( tangent, middle[point] - head );

            for ( const auto strand: strands ) {
                auto offset{ float3{ GetPoint( groom, strand, share( point ) ) } - middle[point] };
                offset -= tangent * glm::dot( tangent, offset );
                spread += glm::outerProduct( offset, offset );
            }
        }

        flat = glm::dot( flat, flat ) > 0.0f ? glm::normalize( flat ) : float3{ 1.0f, 0.0f, 0.0f };
        spread += glm::outerProduct( flat, flat ) * ( kOutwardWeight * ( spread[0][0] + spread[1][1] + spread[2][2] ) );
        auto axis{ flat };

        for ( u32 round{}; round < kAxisRounds; ++round ) {
            const auto next{ spread * axis };
            axis = glm::dot( next, next ) > 0.0f ? glm::normalize( next ) : axis;
        }

        // How wide it is at each point, less the few strands that stray.
        eastl::vector<f32> offsets( strands.size() );

        for ( u32 point{}; point < mPointsPerCard; ++point ) {
            const auto tangent{ getTangent( point ) };
            auto side{ axis - tangent * glm::dot( tangent, axis ) };
            side = glm::dot( side, side ) > 1e-8f ? glm::normalize( side ) : ( point > 0 ? float3{ mSides.back() } : flat );
            f32 radius{};

            for ( usize strand{}; strand < strands.size(); ++strand ) {
                const auto place{ GetPoint( groom, strands[strand], share( point ) ) };
                offsets[strand] = glm::abs( glm::dot( float3{ place } - middle[point], side ) );
                radius = glm::max( radius, place.w );
            }

            const auto rank{ offsets.begin() + static_cast<std::ptrdiff_t>( kWidestShare * static_cast<f32>( offsets.size() - 1 ) ) };
            eastl::nth_element( offsets.begin(), rank, offsets.end() );
            mPoints.push_back( { middle[point], glm::max( *rank, 2.0f * radius ) } );
            mSides.push_back( { side, 0.0f } );
        }

        // The strand it follows.
        u32 nearest{ strands.front() };
        f32 distance{ std::numeric_limits<f32>::max() };
        const Shape mean{ middle.front(), middle[mPointsPerCard / 2], middle.back() };

        for ( const auto strand: strands ) {
            if ( const auto other{ GetDistance( GetShape( groom, strand ), mean ) }; other < distance ) {
                distance = other;
                nearest = strand;
            }
        }

        const uint2 cell{ index % cells.x, index / cells.x };
        const uint2 size{ mTextureSize / cells.x, mTextureSize / cells.y };
        const auto corner{ cell * size + kCellMargin };
        const auto inner{ size - 2u * kCellMargin };
        mCards.push_back( GroomCard{
            .mStrand = nearest,
            .mRootUV = nearest < groom.mRootUVs.size() ? groom.mRootUVs[nearest] : float2{ 0.0f },
            .mRandom = glm::fract( static_cast<f32>( index ) * 0.61803399f ),
            .mPicture = float4{ corner, inner } / static_cast<f32>( mTextureSize ),
        } );

        // The strands as they lie on it, a row of texels at a time.
        const auto firstPoint{ usize{ index } * mPointsPerCard };

        for ( usize order{}; order < strands.size(); ++order ) {
            const auto brightness{ glm::mix( kDarkestStrand, 1.0f, glm::fract( static_cast<f32>( order ) * 0.61803399f ) ) };

            for ( u32 row{}; row < inner.y; ++row ) {
                const auto along{ ( static_cast<f32>( row ) + 0.5f ) / static_cast<f32>( inner.y ) };
                const auto segment{ along * static_cast<f32>( mPointsPerCard - 1 ) };
                const auto from{ eastl::min( static_cast<u32>( segment ), mPointsPerCard - 2 ) };
                const auto mix{ segment - static_cast<f32>( from ) };
                const auto centre{ glm::mix( mPoints[firstPoint + from], mPoints[firstPoint + from + 1], mix ) };
                const auto side{ glm::mix( mSides[firstPoint + from], mSides[firstPoint + from + 1], mix ) };
                const auto place{ GetPoint( groom, strands[order], along ) };
                const auto across{ glm::dot( float3{ place } - float3{ centre }, float3{ side } ) / glm::max( centre.w, 1e-6f ) };
                const auto column{ ( 0.5f + 0.5f * across ) * static_cast<f32>( inner.x ) - 0.5f };

                if ( column < 0.0f || column >= static_cast<f32>( inner.x - 1 ) ) {
                    continue;
                }

                // Its width in texels, shared by the two it lies between.
                const auto covered{ place.w * widthScale / glm::max( centre.w, 1e-6f ) * static_cast<f32>( inner.x ) };
                const auto left{ static_cast<u32>( column ) };
                const auto part{ column - static_cast<f32>( left ) };
                const auto first{ usize{ corner.y + row } * mTextureSize + corner.x + left };
                picture[first] += float2{ covered, covered * brightness } * ( 1.0f - part );
                picture[first + 1] += float2{ covered, covered * brightness } * part;
            }
        }
    }

    // Texels with their smaller levels. Strands lie on each other by chance, so a texel is covered to 1 - exp( -n ).
    auto GroomCards::MakeImage( eastl::vector<float2> &picture ) -> void {
        eastl::vector<ubyte> pixels{};
        u32 side{ mTextureSize };
        u32 levels{};

        while ( true ) {
            const auto first{ pixels.size() };
            pixels.resize( first + usize{ side } * side * 4 );

            for ( usize texel{}; texel < usize{ side } * side; ++texel ) {
                const auto &value{ picture[texel] };
                const auto brightness{ value.x > 0.0f ? value.y / value.x : 0.5f * ( 1.0f + kDarkestStrand ) };
                const auto shade{ static_cast<ubyte>( glm::clamp( brightness, 0.0f, 1.0f ) * 255.0f + 0.5f ) };
                pixels[first + texel * 4] = pixels[first + texel * 4 + 1] = pixels[first + texel * 4 + 2] = shade;
                pixels[first + texel * 4 + 3] = static_cast<ubyte>( ( 1.0f - std::exp( -value.x ) ) * 255.0f + 0.5f );
            }

            ++levels;

            if ( side == 1 ) {
                break;
            }

            const auto half{ side / 2 };

            for ( u32 y{}; y < half; ++y ) {
                for ( u32 x{}; x < half; ++x ) {
                    const auto from{ usize{ 2 * y } * side + 2 * x };
                    picture[usize{ y } * half + x] = 0.25f * ( picture[from] + picture[from + 1] + picture[from + side] + picture[from + side + 1] );
                }
            }

            side = half;
        }

        mImage = ImageHandle::New();
        mImage->mWidth = mTextureSize;
        mImage->mHeight = mTextureSize;
        mImage->mChannels = 4;
        mImage->mMipCount = levels;
        mImage->mFormat = ImageFormat::eRGBA8_UINT;
        mImage->mKind = TextureKind::eData;
        mImage->mBufferSpan = memory::BufferSpanHandle::New( pixels.data(), pixels.size() );
    }

    auto GroomCards::GetIndices() const -> eastl::vector<u32> {
        eastl::vector<u32> indices{};
        indices.reserve( mCards.size() * ( mPointsPerCard - 1 ) * 6 );

        for ( u32 card{}; card < mCards.size(); ++card ) {
            for ( u32 segment{}; segment + 1 < mPointsPerCard; ++segment ) {
                const auto first{ ( card * mPointsPerCard + segment ) * 2 };

                for ( const auto corner: { 0u, 1u, 2u, 2u, 1u, 3u } ) {
                    indices.push_back( first + corner );
                }
            }
        }

        return indices;
    }

    auto GroomCards::GetTexture( renderer::rhi::IGpuDevice &device ) const -> const renderer::rhi::TextureHandle & {
        if ( !mTexture || mTexture->GetOwningDevice() != &device ) {
            mTexture = device.CreateTexture( DescribeTexture( *mImage )
                .SetName( "Hair cards" )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );
        }

        return mTexture;
    }
}// namespace mikoto::asset
