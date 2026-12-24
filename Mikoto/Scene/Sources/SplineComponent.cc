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

#include <glm/glm.hpp>

#include <Scene/Components/SplineComponent.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    static constexpr f32 kSmallestStep{ 1e-4f };

    // How finely the spline is walked to measure it and to look for the nearest place.
    static constexpr u32 kStepsPerSegment{ 16 };
    static constexpr u32 kNearestRefinements{ 12 };

    auto SplineComponent::SetPoints( eastl::vector<SplinePoint> points ) -> void {
        if ( points.size() < kFewestPoints ) {
            return;
        }

        mPoints = eastl::move( points );
        BumpRevision();
    }

    auto SplineComponent::SetClosed( const bool closed ) -> void {
        mIsClosed = closed;
        BumpRevision();
    }

    auto SplineComponent::IsClosed() const -> bool {
        return mIsClosed;
    }

    auto SplineComponent::GetPoints() const -> const eastl::vector<SplinePoint> & {
        return mPoints;
    }

    auto SplineComponent::GetEnd() const -> f32 {
        if ( mPoints.size() < 2 ) {
            return 0.0f;
        }

        return static_cast<f32>( mPoints.size() - ( mIsClosed ? 0 : 1 ) );
    }

    // Barry and Goldman's Catmull-Rom spline with centripetal spacing, which has no loops or cusps
    // ( Yuksel, Schaefer and Keyser, "Parameterization and applications of Catmull-Rom curves",
    // Computer-Aided Design 2011 ).
    auto SplineComponent::Evaluate( const f32 place ) const -> SplinePoint {
        if ( mPoints.size() < 2 ) {
            return mPoints.empty() ? SplinePoint{} : mPoints.front();
        }

        const auto count{ static_cast<i32>( mPoints.size() ) };
        const f32 inside{ glm::clamp( place, 0.0f, GetEnd() ) };
        const i32 segment{ glm::min( static_cast<i32>( inside ), static_cast<i32>( GetEnd() ) - 1 ) };
        const f32 share{ inside - static_cast<f32>( segment ) };

        // Open ends continue straight past their last point.
        const auto at{ [&]( const i32 index ) -> SplinePoint {
            if ( mIsClosed ) {
                return mPoints[static_cast<usize>( ( index + count ) % count )];
            }

            if ( index < 0 ) {
                return { .mPosition = 2.0f * mPoints[0].mPosition - mPoints[1].mPosition, .mWidth = mPoints[0].mWidth };
            }

            if ( index >= count ) {
                return { .mPosition = 2.0f * mPoints[count - 1].mPosition - mPoints[count - 2].mPosition, .mWidth = mPoints[count - 1].mWidth };
            }

            return mPoints[static_cast<usize>( index )];
        } };

        const SplinePoint points[4]{ at( segment - 1 ), at( segment ), at( segment + 1 ), at( segment + 2 ) };
        f32 knots[4]{};

        for ( u32 index{ 1 }; index < 4; ++index ) {
            knots[index] = knots[index - 1] + glm::max( glm::sqrt( glm::distance( points[index - 1].mPosition, points[index].mPosition ) ), kSmallestStep );
        }

        const f32 time{ glm::mix( knots[1], knots[2], share ) };
        const auto blend{ [time]( const float4 &from, const float4 &to, const f32 start, const f32 end ) {
            return glm::mix( from, to, ( time - start ) / ( end - start ) );
        } };
        const auto value{ [&]( const u32 index ) { return float4{ points[index].mPosition, points[index].mWidth }; } };
        const float4 a{ blend( value( 0 ), value( 1 ), knots[0], knots[1] ) };
        const float4 b{ blend( value( 1 ), value( 2 ), knots[1], knots[2] ) };
        const float4 c{ blend( value( 2 ), value( 3 ), knots[2], knots[3] ) };
        const float4 result{ blend( blend( a, b, knots[0], knots[2] ), blend( b, c, knots[1], knots[3] ), knots[1], knots[2] ) };

        return { .mPosition = float3{ result }, .mWidth = glm::max( result.w, 0.0f ) };
    }

    auto SplineComponent::GetDirection( const f32 place ) const -> float3 {
        constexpr f32 kStep{ 0.01f };
        const float3 along{ Evaluate( place + kStep ).mPosition - Evaluate( place - kStep ).mPosition };
        const f32 length{ glm::length( along ) };
        return length > 0.0f ? along / length : float3{ 1.0f, 0.0f, 0.0f };
    }

    auto SplineComponent::Sample( const f32 spacing ) const -> eastl::vector<SplinePoint> {
        eastl::vector<SplinePoint> samples{};
        const auto segments{ static_cast<u32>( GetEnd() ) };

        for ( u32 segment{}; segment < segments; ++segment ) {
            const auto start{ static_cast<f32>( segment ) };
            f32 length{};

            for ( u32 step{}; step < kStepsPerSegment; ++step ) {
                length += glm::distance( Evaluate( start + static_cast<f32>( step ) / kStepsPerSegment ).mPosition,
                    Evaluate( start + static_cast<f32>( step + 1 ) / kStepsPerSegment ).mPosition );
            }

            const auto count{ glm::max( 1u, static_cast<u32>( std::ceil( length / glm::max( spacing, kSmallestStep ) ) ) ) };

            for ( u32 step{}; step < count; ++step ) {
                samples.push_back( Evaluate( start + static_cast<f32>( step ) / static_cast<f32>( count ) ) );
            }
        }

        if ( !mPoints.empty() ) {
            samples.push_back( Evaluate( GetEnd() ) );
        }

        return samples;
    }

    auto SplineComponent::FindNearest( const float3 &position ) const -> f32 {
        const auto steps{ static_cast<u32>( GetEnd() ) * kStepsPerSegment };
        f32 nearest{};
        f32 shortest{ std::numeric_limits<f32>::max() };
        const auto consider{ [&]( const f32 place ) {
            if ( const f32 distance{ glm::distance( Evaluate( place ).mPosition, position ) }; distance < shortest ) {
                shortest = distance;
                nearest = place;
            }
        } };

        for ( u32 step{}; step <= steps; ++step ) {
            consider( static_cast<f32>( step ) / kStepsPerSegment );
        }

        for ( f32 step{ 0.5f / kStepsPerSegment }; step > 0.5f / ( kStepsPerSegment << kNearestRefinements ); step *= 0.5f ) {
            consider( nearest - step );
            consider( nearest + step );
        }

        return glm::clamp( nearest, 0.0f, GetEnd() );
    }
}// namespace mikoto::scene
