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
#include <EASTL/numeric_limits.h>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/matrix_access.hpp>

#include <Core/Profiler.hh>

#include <Renderer/ForwardRenderer/Passes/KeptCascade.hh>

namespace mikoto::renderer {

    using namespace core;

    // The view follows the camera in steps of this many texels, so that a strip is drawn now and then instead of a line every frame.
    static constexpr i32 kStep{ 16 };

    // Around a changed caster, for the filter and for rounding.
    static constexpr f32 kChangeBorder{ 2.0f };

    // From this share of the map on, all of it is drawn again.
    static constexpr f32 kMostShare{ 0.6f };

    // The sun may turn this far before the map follows; the cosines of 0.05 and 1 degree.
    static constexpr f32 kSameDirection{ 0.99999962f };
    static constexpr f32 kNearDirection{ 0.99984770f };

    // Frames until a map is drawn again: finer clusters and textures may have streamed in. A near one doesn't wait as
    // long, but only when some clusters did.
    static constexpr u64 kOldestMap{ 300 };
    static constexpr u64 kOldestNearMap{ 30 };

    static auto Wrap( const i32 value, const i32 size ) -> i32 {
        const auto rest{ value % size };
        return rest < 0 ? rest + size : rest;
    }

    auto ShadowArea::IsEmpty() const -> bool {
        return mFirst.x >= mLast.x || mFirst.y >= mLast.y;
    }

    auto ShadowArea::GetSize() const -> u64 {
        return IsEmpty() ? 0 : static_cast<u64>( mLast.x - mFirst.x ) * static_cast<u64>( mLast.y - mFirst.y );
    }

    static auto Join( const ShadowArea &a, const ShadowArea &b ) -> ShadowArea {
        return { .mFirst = glm::min( a.mFirst, b.mFirst ), .mLast = glm::max( a.mLast, b.mLast ) };
    }

    auto KeptCascade::Reset() -> void {
        mIsReset = true;
    }

    auto KeptCascade::GetBorder() -> u32 {
        return kStep / 2 + 1;
    }

    auto KeptCascade::GetMatrix() const -> const float4x4 & {
        return mMatrix;
    }

    auto KeptCascade::GetAreas() const -> const eastl::fixed_vector<ShadowArea, kMostAreas, false> & {
        return mAreas;
    }

    auto KeptCascade::GetShift() const -> uint2 {
        const auto size{ static_cast<i32>( mFit.mSize ) };
        return { static_cast<u32>( Wrap( mOrigin.x, size ) ), static_cast<u32>( Wrap( mOrigin.y, size ) ) };
    }

    auto KeptCascade::GetAreaMatrix( const ShadowArea &area ) const -> float4x4 {
        // From -1 to 1 across the area, y upward.
        const auto size{ static_cast<f32>( mFit.mSize ) };
        const float2 extent{ area.mLast - area.mFirst };
        const float2 middle{ float2{ area.mFirst + area.mLast } * 0.5f };
        const float2 scale{ size / extent };
        const float2 place{ middle.x / size * 2.0f - 1.0f, 1.0f - middle.y / size * 2.0f };
        return glm::scale( float4x4{ 1.0f }, float3{ scale, 1.0f } ) * glm::translate( float4x4{ 1.0f }, float3{ -place, 0.0f } ) * mMatrix;
    }

    auto KeptCascade::GetPieces( const ShadowArea &area ) const -> Pieces {
        const auto size{ static_cast<i32>( mFit.mSize ) };
        const glm::ivec2 shift{ GetShift() };
        Pieces pieces{};

        // The part of the view that is past the texture's end starts over at its beginning.
        for ( const auto y: { shift.y, shift.y - size } ) {
            for ( const auto x: { shift.x, shift.x - size } ) {
                const glm::ivec2 place{ x, y };
                const ShadowPiece piece{
                    .mArea = {
                        .mFirst = glm::max( area.mFirst + place, glm::ivec2{ 0 } ),
                        .mLast = glm::min( area.mLast + place, glm::ivec2{ size } ),
                    },
                    .mShift = place,
                };

                if ( !piece.mArea.IsEmpty() ) {
                    pieces.push_back( piece );
                }
            }
        }

        return pieces;
    }

    auto KeptCascade::AddArea( ShadowArea area ) -> void {
        const auto size{ static_cast<i32>( mFit.mSize ) };
        area.mFirst = glm::clamp( area.mFirst, glm::ivec2{ 0 }, glm::ivec2{ size } );
        area.mLast = glm::clamp( area.mLast, glm::ivec2{ 0 }, glm::ivec2{ size } );

        if ( area.IsEmpty() ) {
            return;
        }

        if ( mAreas.size() < kMostAreas ) {
            mAreas.push_back( area );
            return;
        }

        // It joins the area that grows least by it.
        const auto getGrowth{ [&]( const ShadowArea &other ) { return Join( other, area ).GetSize() - other.GetSize(); } };
        const auto closest{ eastl::min_element( mAreas.begin(), mAreas.end(), [&]( const ShadowArea &a, const ShadowArea &b ) { return getGrowth( a ) < getGrowth( b ); } ) };
        *closest = Join( *closest, area );
    }

    auto KeptCascade::Update( const CascadeFit &fit, const GeometryWorld &geometry, const bool mayRefresh ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Its rows are the light's axes: right, up, and against the light.
        const auto getForward{ []( const float4x4 &rotation ) { return -float3{ glm::row( rotation, 2 ) }; } };
        const f32 turn{ glm::dot( getForward( fit.mRotation ), getForward( mFit.mRotation ) ) };
        const bool isSameShape{ fit.mRadius == mFit.mRadius && fit.mPadding == mFit.mPadding && fit.mSize == mFit.mSize };
        const bool keepsDirection{ fit.mIsNear ? fit.mRotation == mFit.mRotation : turn >= kSameDirection || ( turn >= kNearDirection && !mayRefresh ) };
        const auto clusterRevision{ geometry.mClusters.GetRevision() };
        const bool isOld{ mAge > kOldestMap || ( fit.mIsNear && mAge > kOldestNearMap && clusterRevision != mClusterRevision ) };
        bool isWhole{ mIsReset || !isSameShape || !keepsDirection || ( isOld && mayRefresh ) };

        const auto rotation{ isWhole ? fit.mRotation : mFit.mRotation };
        mFit = fit;
        mFit.mRotation = rotation;

        const auto size{ static_cast<i32>( fit.mSize ) };
        const f32 texel{ 2.0f * fit.mRadius / static_cast<f32>( fit.mSize ) };
        const float3 center{ rotation * float4{ fit.mCenter, 1.0f } };

        // Steps across, and longer ones along the light, where the depth of everything changes.
        const auto step{ [&]( const f32 place ) { return static_cast<i32>( glm::round( place / ( texel * static_cast<f32>( kStep ) ) ) ) * kStep; } };
        const glm::ivec2 middle{ step( center.x ), step( center.y ) };
        const f32 depthCenter{ glm::round( -center.z / fit.mPadding ) * fit.mPadding };
        const f32 reach{ fit.mRadius + fit.mPadding * 1.5f };
        isWhole |= depthCenter != mDepthCenter;
        mDepthCenter = depthCenter;

        auto projection{ glm::orthoRH_ZO( -fit.mRadius, fit.mRadius, -fit.mRadius, fit.mRadius, depthCenter - reach, depthCenter + reach ) };
        projection[3].x = -2.0f * static_cast<f32>( middle.x ) / static_cast<f32>( size );
        projection[3].y = -2.0f * static_cast<f32>( middle.y ) / static_cast<f32>( size );
        mMatrix = projection * rotation;

        // Rows of the map go down while the light's axis goes up.
        const glm::ivec2 origin{ middle.x - size / 2, -middle.y - size / 2 };
        const auto moved{ origin - mOrigin };
        mOrigin = origin;

        // A frame without this view would have taken its changes along.
        isWhole |= mChangeFrame + 1 != geometry.mCasterChangeFrame || glm::any( glm::greaterThanEqual( glm::abs( moved ), glm::ivec2{ size } ) );
        mChangeFrame = geometry.mCasterChangeFrame;
        mIsReset = false;
        mAreas.clear();

        if ( !isWhole ) {
            // The strips that have come into view.
            AddArea( { .mFirst = { moved.x > 0 ? size - moved.x : 0, 0 }, .mLast = { moved.x > 0 ? size : -moved.x, size } } );
            AddArea( { .mFirst = { 0, moved.y > 0 ? size - moved.y : 0 }, .mLast = { size, moved.y > 0 ? size : -moved.y } } );

            const glm::mat3 axes{ rotation };
            const glm::mat3 sizes{ glm::abs( axes[0] ), glm::abs( axes[1] ), glm::abs( axes[2] ) };
            const auto &changes{ geometry.mCasterChanges };

            for ( usize change{}; change < changes.size(); change += 2 ) {
                if ( changes[change].w == 0.0f ) {
                    continue;
                }

                const float3 place{ axes * float3{ changes[change] } };
                const float3 extent{ sizes * float3{ changes[change + 1] } };
                const float2 middleTexel{ float2{ place.x, -place.y } / texel - float2{ origin } };
                const float2 reachTexels{ float2{ extent } / texel + kChangeBorder };

                // Far outside, numbers may not fit into a texel's.
                if ( glm::all( glm::lessThan( glm::abs( middleTexel - static_cast<f32>( size / 2 ) ), reachTexels + static_cast<f32>( size / 2 ) ) ) ) {
                    const float2 most{ static_cast<f32>( size ) };
                    AddArea( {
                        .mFirst = glm::ivec2{ glm::clamp( glm::floor( middleTexel - reachTexels ), float2{ 0.0f }, most ) },
                        .mLast = glm::ivec2{ glm::clamp( glm::ceil( middleTexel + reachTexels ), float2{ 0.0f }, most ) },
                    } );
                }
            }

            u64 area{};

            for ( const auto &part: mAreas ) {
                area += part.GetSize();
            }

            isWhole = static_cast<f32>( area ) > kMostShare * static_cast<f32>( size ) * static_cast<f32>( size );
        }

        ++mAge;

        if ( isWhole ) {
            mAge = 0;
            mClusterRevision = clusterRevision;
            mAreas.clear();
            mAreas.push_back( { .mFirst = { 0, 0 }, .mLast = { size, size } } );
        }
    }
}// namespace mikoto::renderer
