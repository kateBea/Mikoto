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
#include <filesystem>
#include <fstream>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Logging/Logger.hh>

#include <Scene/Component.hh>
#include <Scene/Components/RiverComponent.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    using namespace mikoto::core;

    // "MKRV", then the version, rows, columns and the length.
    static constexpr u32 kFlowSignature{ 0x56524b4d };
    static constexpr u32 kFlowVersion{ 1 };
    static constexpr u32 kLargestFlowSide{ 16384 };

    // The slope a river runs its given speed on; the speed follows the slope's square root ( Manning ).
    static constexpr f32 kGentleSlope{ .01f };
    static constexpr f32 kSlowestShare{ .6f };
    static constexpr f32 kFastestShare{ 6.0f };

    static constexpr f32 kShortestAlong{ 1e-6f };

    struct FlowHeader {
        u32 mSignature{ kFlowSignature };
        u32 mVersion{ kFlowVersion };
        u32 mRows{};
        u32 mColumns{};
        f32 mLength{};
    };

    auto RiverFlow::Sample( const f32 along, const f32 across ) const -> float4 {
        const float2 place{ glm::clamp( float2{ across, along }, float2{ 0.0f }, float2{ 1.0f } ) * float2{ mColumns - 1, mRows - 1 } };
        const uint2 low{ place };
        const uint2 high{ glm::min( low + 1u, uint2{ mColumns, mRows } - 1u ) };
        const float2 share{ place - float2{ low } };
        const auto at{ [&]( const u32 column, const u32 row ) -> const float4 & {
            return mCells[static_cast<usize>( row ) * mColumns + column];
        } };

        return glm::mix( glm::mix( at( low.x, low.y ), at( high.x, low.y ), share.x ), glm::mix( at( low.x, high.y ), at( high.x, high.y ), share.x ), share.y );
    }

    auto RiverFlow::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const RiverFlow> {
        if ( path.IsEmpty() ) {
            return nullptr;
        }

        std::ifstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        FlowHeader header{};
        stream.read( reinterpret_cast<char *>( &header ), sizeof( header ) );

        const bool isValid{ stream && header.mSignature == kFlowSignature && header.mVersion == kFlowVersion &&
                            header.mRows > 1 && header.mColumns > 1 && header.mRows <= kLargestFlowSide && header.mColumns <= kLargestFlowSide };

        if ( isValid ) {
            auto flow{ eastl::make_shared<RiverFlow>() };
            flow->mRows = header.mRows;
            flow->mColumns = header.mColumns;
            flow->mLength = header.mLength;
            flow->mCells.resize( static_cast<usize>( header.mRows ) * header.mColumns );
            stream.read( reinterpret_cast<char *>( flow->mCells.data() ), static_cast<std::streamsize>( flow->mCells.size() * sizeof( float4 ) ) );

            if ( stream ) {
                return flow;
            }
        }

        MKT_CORE_LOGGER_WARN( "River flow '{}' cannot be read.", path.GetC_Str() );
        return nullptr;
    }

    auto RiverFlow::Save( const filesystem::Path &path, const RiverFlow &flow ) -> bool {
        const FlowHeader header{ .mRows = flow.mRows, .mColumns = flow.mColumns, .mLength = flow.mLength };
        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream.write( reinterpret_cast<const char *>( &header ), sizeof( header ) );
        stream.write( reinterpret_cast<const char *>( flow.mCells.data() ), static_cast<std::streamsize>( flow.mCells.size() * sizeof( float4 ) ) );
        stream.close();
        return static_cast<bool>( stream );
    }

    auto RiverComponent::SetSettings( const RiverSettings &settings ) -> void {
        mSettings = {
            .mWidth = glm::clamp( settings.mWidth, .5f, 500.0f ),
            .mDepth = glm::clamp( settings.mDepth, .05f, 100.0f ),
            .mSpeed = glm::clamp( settings.mSpeed, 0.0f, 20.0f ),
            .mBankFoam = glm::clamp( settings.mBankFoam, 0.0f, 1.0f ),
            .mRapidsFoam = glm::clamp( settings.mRapidsFoam, 0.0f, 1.0f ),
            .mJoinLength = glm::clamp( settings.mJoinLength, 0.0f, 200.0f ),
        };
        BumpRevision();
    }

    auto RiverComponent::SetFlow( const filesystem::Path &path ) -> void {
        mFlowPath = path;
        mFlow = RiverFlow::Load( path );
        BumpRevision();
    }

    auto RiverComponent::GetSettings() const -> const RiverSettings & {
        return mSettings;
    }

    auto RiverComponent::GetFlowPath() const -> const filesystem::Path & {
        return mFlowPath;
    }

    auto RiverComponent::GetFlow() const -> const eastl::shared_ptr<const RiverFlow> & {
        return mFlow;
    }

    RiverCourse::RiverCourse( const SplineComponent &spline, const RiverSettings &settings, const float4x4 &world ) {
        const auto points{ spline.Sample( kSpacing ) };
        const f32 scale{ glm::length( float3{ world[0] } ) };
        const auto getHeight{ [&]( const SplinePoint &point ) { return ( world * float4{ point.mPosition, 1.0f } ).y; } };

        // Water never climbs: where the curve swings up before a fall, the river stays level.
        const bool runsDown{ !points.empty() && getHeight( points.back() ) <= getHeight( points.front() ) };

        for ( const auto &point: points ) {
            float3 position{ world * float4{ point.mPosition, 1.0f } };

            if ( runsDown && !mSections.empty() ) {
                position.y = glm::min( position.y, mSections.back().mPosition.y );
            }

            // Points that meet would leave a section without a direction.
            if ( !mSections.empty() && glm::distance( mSections.back().mPosition, position ) < kShortestAlong ) {
                continue;
            }

            mSections.push_back( {
                .mPosition = position,
                .mHalfWidth = .5f * settings.mWidth * point.mWidth * scale,
                .mDepth = settings.mDepth,
                .mSpeed = settings.mSpeed / glm::max( point.mWidth, .05f ),
            } );
        }

        if ( mSections.size() < 2 ) {
            mSections.clear();
            return;
        }

        mLowest = mHighest = { mSections.front().mPosition.x, mSections.front().mPosition.z };

        for ( usize index{}; index < mSections.size(); ++index ) {
            auto &section{ mSections[index] };
            const auto &before{ mSections[index > 0 ? index - 1 : 0].mPosition };
            const auto &after{ mSections[eastl::min( index + 1, mSections.size() - 1 )].mPosition };
            section.mAlong = glm::normalize( after - before );

            // Straight down has no level direction of its own; the section above it does.
            const float3 across{ -section.mAlong.z, 0.0f, section.mAlong.x };
            const f32 length{ glm::length( across ) };
            section.mAcross = length > .01f ? across / length : mSections[index > 0 ? index - 1 : 0].mAcross;

            const f32 slope{ glm::max( -section.mAlong.y, 0.0f ) / glm::max( length, .01f ) };
            section.mSpeed *= glm::clamp( glm::sqrt( slope / kGentleSlope ), kSlowestShare, kFastestShare );
            section.mDistance = index > 0 ? mSections[index - 1].mDistance + glm::distance( before, section.mPosition ) : 0.0f;

            const float2 middle{ section.mPosition.x, section.mPosition.z };
            mLowest = glm::min( mLowest, middle - section.mHalfWidth * kOverhang );
            mHighest = glm::max( mHighest, middle + section.mHalfWidth * kOverhang );
        }
    }

    auto RiverCourse::GetSections() const -> const eastl::vector<RiverSection> & {
        return mSections;
    }

    auto RiverCourse::GetLength() const -> f32 {
        return mSections.empty() ? 0.0f : mSections.back().mDistance;
    }

    auto RiverCourse::Find( const float3 &position ) const -> eastl::optional<Place> {
        const float2 target{ position.x, position.z };

        if ( mSections.empty() || glm::any( glm::lessThan( target, mLowest ) ) || glm::any( glm::greaterThan( target, mHighest ) ) ) {
            return eastl::nullopt;
        }

        f32 nearest{ eastl::numeric_limits<f32>::max() };
        usize segment{};
        f32 share{};

        for ( usize index{}; index + 1 < mSections.size(); ++index ) {
            const auto &from{ mSections[index].mPosition };
            const auto &to{ mSections[index + 1].mPosition };
            const float2 start{ from.x, from.z };
            const float2 along{ to.x - from.x, to.z - from.z };
            const f32 place{ glm::clamp( glm::dot( target - start, along ) / glm::max( glm::dot( along, along ), kShortestAlong ), 0.0f, 1.0f ) };
            const f32 distance{ glm::distance( target, start + along * place ) };

            if ( distance < nearest ) {
                nearest = distance;
                segment = index;
                share = place;
            }
        }

        const auto &from{ mSections[segment] };
        const auto &to{ mSections[segment + 1] };
        const RiverSection section{
            .mPosition = glm::mix( from.mPosition, to.mPosition, share ),
            .mAlong = glm::normalize( glm::mix( from.mAlong, to.mAlong, share ) ),
            .mAcross = glm::normalize( glm::mix( from.mAcross, to.mAcross, share ) ),
            .mHalfWidth = glm::mix( from.mHalfWidth, to.mHalfWidth, share ),
            .mDepth = glm::mix( from.mDepth, to.mDepth, share ),
            .mSpeed = glm::mix( from.mSpeed, to.mSpeed, share ),
            .mDistance = glm::mix( from.mDistance, to.mDistance, share ),
        };
        const f32 offset{ glm::dot( position - section.mPosition, section.mAcross ) };

        if ( glm::max( nearest, glm::abs( offset ) ) > section.mHalfWidth * kOverhang ) {
            return eastl::nullopt;
        }

        return Place{ .mSection = section, .mOffset = offset };
    }

    auto RiverCourse::GetBedDepth( const RiverSection &section, const f32 offset ) -> f32 {
        const f32 share{ offset / glm::max( section.mHalfWidth, .01f ) };
        return section.mDepth * ( 1.0f - share * share );
    }

    auto UpdateRivers( World &world ) -> void {
        auto &registry{ world.GetRegistry() };

        for ( const auto entity: registry.view<RiverComponent, SplineComponent, TransformComponent>() ) {
            const auto [river, spline, transform]{ registry.get<RiverComponent, SplineComponent, TransformComponent>( entity ) };
            const auto &matrix{ transform.GetWorldTransform() };
            const auto *state{ registry.try_get<RiverState>( entity ) };

            if ( state && river.IsRevision( state->mRiverRevision ) && spline.IsRevision( state->mSplineRevision ) && state->mWorld == matrix ) {
                continue;
            }

            registry.emplace_or_replace<RiverState>( entity, RiverState{
                .mCourse = eastl::make_shared<RiverCourse>( spline, river.GetSettings(), matrix ),
                .mRiverRevision = river.GetRevision(),
                .mSplineRevision = spline.GetRevision(),
                .mWorld = matrix,
            } );
        }
    }
}// namespace mikoto::scene
