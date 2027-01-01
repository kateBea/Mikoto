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
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Assets/SmokeClip.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/Clouds.hh>
#include <Graphics/Modules/Atmosphere/Smoke.hh>

#include <Logging/Logger.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SmokeComponent.hh>
#include <Scene/World.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // Import of clips
    // =================================================

    static constexpr const char *kPartialExtension{ ".partial" };

    // A file's name before its number, and the number.
    static auto SplitName( const std::string &stem ) -> std::pair<std::string, u64> {
        auto begin{ stem.size() };

        while ( begin > 0 && std::isdigit( static_cast<unsigned char>( stem[begin - 1] ) ) != 0 ) {
            --begin;
        }

        u64 number{ std::numeric_limits<u64>::max() };

        if ( begin < stem.size() ) {
            std::from_chars( stem.data() + begin, stem.data() + stem.size(), number );
        }

        return { stem.substr( 0, begin ), number };
    }

    auto SmokeClipImport::FindFiles( const filesystem::Path &source ) -> eastl::vector<filesystem::Path> {
        const auto path{ source.GetPathTyped<std::filesystem::path>() };
        const auto [name, number]{ SplitName( path.stem().string() ) };

        if ( number == std::numeric_limits<u64>::max() ) {
            return { source };
        }

        std::vector<std::pair<u64, std::filesystem::path>> found{};
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ path.parent_path(), error } ) {
            if ( entry.is_regular_file( error ) && entry.path().extension() == path.extension() ) {
                const auto [otherName, otherNumber]{ SplitName( entry.path().stem().string() ) };

                if ( otherName == name && otherNumber != std::numeric_limits<u64>::max() ) {
                    found.emplace_back( otherNumber, entry.path() );
                }
            }
        }

        std::sort( found.begin(), found.end() );
        eastl::vector<filesystem::Path> files{};

        for ( const auto &[index, file]: found ) {
            files.push_back( filesystem::Path{ file } );
        }

        return files;
    }

    // The first grid with one of these names: the programs that write such files don't agree on them.
    static auto FindGrid( const eastl::vector<eastl::string> &grids, const std::initializer_list<const char *> names ) -> const eastl::string * {
        for ( const auto *name: names ) {
            const auto *found{ eastl::find_if( grids.begin(), grids.end(), [name]( const eastl::string &grid ) { return grid.comparei( name ) == 0; } ) };

            if ( found != grids.end() ) {
                return found;
            }
        }

        return nullptr;
    }

    SmokeClipImport::SmokeClipImport( const SmokeClipImportSettings &settings ) {
        const auto source{ settings.mSource.GetPathTyped<std::filesystem::path>() };
        auto name{ SplitName( source.stem().string() ).first };

        while ( !name.empty() && ( name.back() == '_' || name.back() == '.' || name.back() == '-' ) ) {
            name.pop_back();
        }

        mTarget = filesystem::Path{ source.parent_path() / ( ( name.empty() ? source.parent_path().filename().string() : name ) + asset::SmokeClip::kExtension ) };

        threading::TaskService::Get()->ExecuteWorkerTask( [progress = mProgress, settings, target = mTarget]() {
            try {
                Run( settings, target, *progress );
                progress->mState = State::eDone;
            } catch ( const std::exception &error ) {
                progress->mError = error.what();
                progress->mState = State::eFailed;
                MKT_CORE_LOGGER_ERROR( "'{}' was not imported: {}", settings.mSource.GetC_Str(), error.what() );
            }
        } );
    }

    SmokeClipImport::~SmokeClipImport() {
        mProgress->mIsCancelled = true;
    }

    auto SmokeClipImport::Run( const SmokeClipImportSettings &settings, const filesystem::Path &target, Progress &progress ) -> void {
        const auto files{ FindFiles( settings.mSource ) };

        if ( files.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "There is no .vdb file." );
        }

        const auto names{ CloudVolumeIO::ListVdbGrids( files.front() ) };
        const auto *density{ FindGrid( names, { "density", "smoke", "density_scale" } ) };
        const auto *heat{ FindGrid( names, { "flames", "flame", "fire", "burn", "temperature", "heat" } ) };

        if ( !density ) {
            MKT_THROW_RUNTIME_ERROR( "The files have no channel named density." );
        }

        eastl::vector<eastl::string> grids{ *density };

        if ( heat ) {
            grids.push_back( *heat );
        }

        // First how large everything gets, then the frames.
        const auto finish{ [&progress, count = static_cast<f32>( 2 * files.size() )]( const usize done ) {
            progress.mDone = static_cast<f32>( done ) / count;

            if ( progress.mIsCancelled ) {
                MKT_THROW_RUNTIME_ERROR( "It was stopped." );
            }
        } };

        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };
        f32 finest{ std::numeric_limits<f32>::max() };
        eastl::vector<f32> peaks( grids.size(), 0.0f );

        for ( usize index{}; index < files.size(); ++index ) {
            const auto extent{ CloudVolumeIO::GetVdbExtent( files[index], grids ) };

            if ( !extent.mIsEmpty ) {
                minimum = glm::min( minimum, extent.mMinimum );
                maximum = glm::max( maximum, extent.mMaximum );
                finest = glm::min( finest, extent.mVoxelSize );
            }

            for ( usize channel{}; channel < peaks.size(); ++channel ) {
                peaks[channel] = glm::max( peaks[channel], extent.mPeaks[channel] );
            }

            finish( index + 1 );
        }

        if ( glm::any( glm::greaterThanEqual( minimum, maximum ) ) || peaks.front() <= 0.0f ) {
            MKT_THROW_RUNTIME_ERROR( "There is no smoke in the files." );
        }

        // Sides of the clip's box along the axes of the files: with z up, y runs into the picture.
        const auto extent{ maximum - minimum };
        const auto side{ settings.mIsZUp ? float3{ extent.x, extent.z, extent.y } : extent };
        const auto mostVoxels{ glm::clamp( settings.mMaxSide, asset::kSmokeBrickSide, asset::kMaxSmokeSide ) };
        const auto voxel{ glm::max( finest, glm::max( side.x, glm::max( side.y, side.z ) ) / static_cast<f32>( mostVoxels ) ) };
        const auto bricks{ glm::clamp( uint3{ glm::ceil( side / ( voxel * static_cast<f32>( asset::kSmokeBrickSide ) ) - 1e-3f ) }, uint3{ 1 },
            uint3{ asset::kMaxSmokeSide / asset::kSmokeBrickSide } ) };

        VdbSampling sampling{
            .mStepX = { voxel, 0.0f, 0.0f },
            .mStepY = settings.mIsZUp ? float3{ 0.0f, 0.0f, voxel } : float3{ 0.0f, voxel, 0.0f },
            .mStepZ = settings.mIsZUp ? float3{ 0.0f, -voxel, 0.0f } : float3{ 0.0f, 0.0f, voxel },
            .mSize = bricks * asset::kSmokeBrickSide,
        };

        // The box is a little larger than the smoke, which stays in its middle and stands on its floor.
        const float3 spare{ 0.5f * ( static_cast<f32>( sampling.mSize.x ) * voxel - side.x ), 0.0f, 0.5f * ( static_cast<f32>( sampling.mSize.z ) * voxel - side.z ) };
        const auto corner{ settings.mIsZUp ? float3{ minimum.x - spare.x, maximum.y + spare.z, minimum.z } : minimum - spare };
        sampling.mOrigin = corner + 0.5f * ( sampling.mStepX + sampling.mStepY + sampling.mStepZ );

        const auto partial{ filesystem::Path{ target.GetPathTyped<std::filesystem::path>().string() + kPartialExtension } };
        asset::SmokeClipWriter writer{ partial, bricks, static_cast<u32>( files.size() ), voxel * settings.mScale, settings.mFramesPerSecond };

        for ( usize index{}; index < files.size(); ++index ) {
            auto values{ CloudVolumeIO::SampleVdb( files[index], grids, sampling ) };

            for ( usize channel{}; channel < values.size(); ++channel ) {
                const auto scale{ peaks[channel] > 0.0f ? 1.0f / peaks[channel] : 0.0f };

                for ( auto &value: values[channel] ) {
                    value *= scale;
                }
            }

            writer.AddFrame( values.front(), values.size() > 1 ? eastl::span<const f32>{ values.back() } : eastl::span<const f32>{} );
            finish( files.size() + index + 1 );
        }

        writer.Finish();
        std::filesystem::rename( partial.GetPathTyped<std::filesystem::path>(), target.GetPathTyped<std::filesystem::path>() );
    }

    auto SmokeClipImport::GetState() const -> State {
        return mProgress->mState;
    }

    auto SmokeClipImport::GetProgress() const -> f32 {
        return mProgress->mDone;
    }

    auto SmokeClipImport::GetError() const -> const eastl::string & {
        return mProgress->mError;
    }

    auto SmokeClipImport::GetTarget() const -> const filesystem::Path & {
        return mTarget;
    }

    // =================================================
    // Playing them
    // =================================================

    SmokeClipPlayer::SmokeClipPlayer( const filesystem::Path &path )
        : mPath{ path } {
        mReading->mIsBusy = true;

        threading::TaskService::Get()->ExecuteWorkerTask( [reading = mReading, path]() {
            reading->mClip = asset::SmokeClip::Open( path );
            reading->mIsOpen = reading->mClip.has_value();

            if ( !reading->mClip ) {
                MKT_CORE_LOGGER_ERROR( "The smoke clip '{}' can't be read.", path.GetC_Str() );
                reading->mHasFailed = true;
            }

            reading->mIsBusy = false;
        } );
    }

    auto SmokeClipPlayer::Read( const u32 frame ) -> void {
        mReading->mIsBusy = true;

        threading::TaskService::Get()->ExecuteWorkerTask( [reading = mReading, path = mPath, frame, isRewinding = mIsRewinding]() {
            try {
                if ( isRewinding ) {
                    reading->mClip->Rewind();
                }

                reading->mFrame = eastl::make_unique<asset::SmokeClipFrame>( reading->mClip->Decode( frame ) );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "The smoke clip '{}' stopped: {}", path.GetC_Str(), error.what() );
                reading->mHasFailed = true;
            }

            reading->mIsBusy = false;
        } );

        mIsRewinding = false;
    }

    auto SmokeClipPlayer::Advance( const f64 seconds, const bool isLooping ) -> eastl::unique_ptr<asset::SmokeClipFrame> {
        const auto *header{ GetHeader() };

        if ( !header || mReading->mIsBusy ) {
            return nullptr;
        }

        const u64 count{ header->mFrameCount };
        const auto passed{ static_cast<u64>( std::floor( glm::max( seconds, 0.0 ) * header->mFramesPerSecond ) ) };
        const auto due{ static_cast<u32>( isLooping ? passed % count : eastl::min( passed, count - 1 ) ) };
        const auto next{ static_cast<u32>( isLooping ? ( due + 1 ) % count : eastl::min<u64>( due + 1, count - 1 ) ) };

        // After Rewind the frame that waits is worth nothing: it only tells what changed.
        if ( mIsRewinding ) {
            mReading->mFrame.reset();
            mShown.reset();
        }

        eastl::unique_ptr<asset::SmokeClipFrame> result{};

        // The next one waits for its time; any other was asked for before somebody jumped, and shows until the right one is there.
        if ( mReading->mFrame && ( mReading->mFrame->mFrame != next || next == due ) ) {
            result = eastl::move( mReading->mFrame );
            mShown = result->mFrame;
        }

        if ( !mReading->mFrame ) {
            const auto wanted{ mShown == due ? next : due };

            if ( mShown != wanted ) {
                Read( wanted );
            }
        }

        return result;
    }

    auto SmokeClipPlayer::Rewind() -> void {
        mIsRewinding = true;
    }

    auto SmokeClipPlayer::GetHeader() const -> const asset::SmokeClipHeader * {
        if ( mReading->mHasFailed || !mReading->mIsOpen ) {
            return nullptr;
        }

        return &mReading->mClip->GetHeader();
    }

    auto SmokeClipPlayer::HasFailed() const -> bool {
        return mReading->mHasFailed;
    }

    // =================================================
    // The volume
    // =================================================

    static constexpr u32 kBrickSide{ asset::kSmokeBrickSide };
    static constexpr u32 kBrickBytes{ asset::kSmokeBrickVoxels * sizeof( u16 ) };
    static constexpr u32 kShadowBytes{ asset::kSmokeBrickVoxels / 8 * sizeof( u32 ) };// a word for 2 x 2 x 2 voxels
    static constexpr u32 kMaxBricksPerSide{ asset::kMaxSmokeSide / kBrickSide };

    // A simulation needs about 60 bytes a voxel for its fields, a clip none.
    static constexpr u32 kMaxSimulatedBricks{ 8'192 };

    // Seconds: slower frames slow the smoke down instead of tearing it apart.
    static constexpr f32 kMaxStep{ 1.0f / 30.0f };

    static constexpr f32 kSunTurned{ 1e-4f };
    static constexpr u32 kActivateGroup{ 64 };
    static constexpr u32 kWaitingSources{ static_cast<u32>( scene::kMaxSmokeSources ) };

    // The two dispatches over bricks ( base/SmokeSimulation.slang ).
    static constexpr u32 kActiveArguments{ 0 };
    static constexpr u32 kAsleepArguments{ 3 * sizeof( u32 ) };

    static_assert( sizeof( SmokeSimulationFrame ) == 112 );
    static_assert( sizeof( SmokeSourceRecord ) == 48 );
    static_assert( sizeof( SmokeColliderRecord ) == 96 );

    /** SmokeParameters in base/SmokeSimulation.slang. */
    struct SmokeParameters {
        u64 mFrame{};
        u64 mArguments{};
        u64 mLists{};
        u64 mState{};
        u64 mVoxels{};
        u32 mSampler{};
        u32 mVelocity{};
        u32 mSmoke{};
        u32 mCurl{};
        u32 mDivergence{};
        u32 mPressure{};
        u32 mPredicted{};
        eastl::array<u32, 7> mOutputs{};
        u32 mStage{};
        u32 mPadding{};
    };

    /** Parameters in smoke/SmokeShadow_Comp.slang. */
    struct SmokeShadowParameters {
        u64 mData{};
        uint3 mBricks{};
        u32 mVoxels{};
        u32 mMaxima{};
        u32 mShadows{};
        f32 mVoxelSize{};
        eastl::array<u32, 3> mPadding{};
        float4 mToSun{};
        float4 mUp{};
    };

    struct SmokeVolume::Resources {
        FGBufferHandle mVoxels{};
        FGBufferHandle mFrame{};
        FGBufferHandle mArguments{};
        FGBufferHandle mLists{};
        FGBufferHandle mState{};
        FGSamplerHandle mSampler{};

        // Fields of the simulation.
        FGTextureHandle mVelocity{};
        FGTextureHandle mForced{}; /**< the velocity between forces and pressure; w: inside of a collider */
        FGTextureHandle mSmoke{};
        FGTextureHandle mNextSmoke{};
        FGTextureHandle mPredicted{};
        FGTextureHandle mCurl{};
        FGTextureHandle mDivergence{};
        FGTextureHandle mPressure{};
    };

    // Rotation and scale of a transform apart: directions keep their length.
    static auto GetRotation( const float4x4 &transform ) -> float3x3 {
        float3x3 rotation{ transform };

        for ( u32 axis{}; axis < 3; ++axis ) {
            const auto length{ glm::length( rotation[axis] ) };
            rotation[axis] = length > 0.0f ? rotation[axis] / length : rotation[axis];
        }

        return rotation;
    }

    SmokeVolume::SmokeVolume( eastl::shared_ptr<FGSharedBufferStorage> voxels )
        : mVoxels{ eastl::move( voxels ) } {
    }

    auto SmokeVolume::IsSimulated() const -> bool {
        return !mClip;
    }

    auto SmokeVolume::GetClip() const -> const SmokeClipPlayer * {
        return mClip.get();
    }

    auto SmokeVolume::GetBytes() const -> u32 {
        return mBricks.x * mBricks.y * mBricks.z * ( kBrickBytes + sizeof( f32 ) + kShadowBytes );
    }

    auto SmokeVolume::GetMaximaOffset() const -> u32 {
        return mOffset + mBricks.x * mBricks.y * mBricks.z * kBrickBytes;
    }

    auto SmokeVolume::GetShadowOffset() const -> u32 {
        return GetMaximaOffset() + mBricks.x * mBricks.y * mBricks.z * static_cast<u32>( sizeof( f32 ) );
    }

    auto SmokeVolume::MakeRecord() const -> VolumeRecord {
        const auto density{ mColor.w };
        return VolumeRecord{
            .mWorldToLocal = glm::inverse( mBox ),
            .mAbsorptionDensity = { 1.0f - float3{ mColor }, density },
            .mScatteringPhase = { float3{ mColor }, mLight.x },
            .mDimensionsHeight = { float3{ mBricks * kBrickSide } * mVoxelSize * mScale, 0.0f },
            .mNoise = { mLight.y, mVoxelSize * mScale, 0.0f, 0.0f },
            .mFlags = { 0, kVolumeSmoke, mLight.z > 0.0f ? 1u : 0u, mLight.w > 0.0f ? 1u : 0u },
            .mGrid = { GetShadowOffset(), 0, 0, mOffset },
            .mExtinctionMajorant = float4{ density },
            .mMajorantGrid = { mBricks, GetMaximaOffset() },
            .mGraphOptions = { 0, mRevision, 0, 0 },
        };
    }

    auto SmokeVolume::Update( const scene::SmokeComponent &smoke, const SmokeInputs &inputs ) -> void {
        MKT_BEGIN_PROFILER();

        UpdateLayout( smoke );

        if ( GetBytes() == 0 ) {
            return;
        }

        const auto &look{ smoke.mLook };
        const auto rotation{ GetRotation( inputs.mTransform ) };
        mScale = glm::max( glm::length( float3{ inputs.mTransform[0] } ), 1e-4f );
        mBox = inputs.mTransform * glm::scale( float4x4{ 1.0f }, float3{ mBricks * kBrickSide } * mVoxelSize );
        mColor = { look.mColor, look.mDensity };
        mLight = { look.mAnisotropy, LuminanceToShader( look.mFire ), look.mCastsShadows ? 1.0f : 0.0f, look.mReceivesShadows ? 1.0f : 0.0f };
        mToSun = inputs.mToSun ? *inputs.mToSun * rotation : float3{ 0.0f };
        mFrame.mUp = { float3{ 0.0f, 1.0f, 0.0f } * rotation, 0.0f };
        mIsStepping = false;

        if ( IsSimulated() ) {
            UpdateSimulation( smoke, inputs );
        }
        else if ( !mClipFrame ) {
            mClipFrame = mClip->Advance( smoke.mClipTime, smoke.mIsLooping );
            mRevision += mClipFrame ? 1 : 0;
        }

        mIsShadowDue = mIsShadowDue || mIsStepping || mClipFrame || glm::distance( mToSun, mLitToSun ) > kSunTurned;
    }

    auto SmokeVolume::UpdateLayout( const scene::SmokeComponent &smoke ) -> void {
        uint3 bricks{ 0 };
        f32 voxelSize{};
        const bool wasSimulated{ IsSimulated() };

        if ( smoke.mMode == scene::SmokeMode::eClip ) {
            if ( !mClip || mClip->GetPath().GetPathTyped<eastl::string_view>() != smoke.mClip.GetPathTyped<eastl::string_view>() ) {
                mClip = eastl::make_unique<SmokeClipPlayer>( smoke.mClip );
                mClipFrame.reset();
                mIsReset = true;
            }

            if ( const auto *header{ mClip->GetHeader() } ) {
                bricks = header->mBricks;
                voxelSize = header->mVoxelSize;
            }
        }
        else {
            mClip.reset();
            mClipFrame.reset();
            voxelSize = smoke.mVoxelSize;

            // Too many voxels: larger ones.
            while ( true ) {
                bricks = glm::max( uint3{ glm::ceil( smoke.mSize / ( voxelSize * static_cast<f32>( kBrickSide ) ) - 1e-3f ) }, uint3{ 1 } );

                if ( glm::all( glm::lessThanEqual( bricks, uint3{ kMaxBricksPerSide } ) ) && bricks.x * bricks.y * bricks.z <= kMaxSimulatedBricks ) {
                    break;
                }

                voxelSize *= 1.1f;
            }
        }

        if ( bricks != mBricks || wasSimulated != IsSimulated() ) {
            mGraph.RequestRebuild();
            mIsReset = true;
        }

        if ( voxelSize != mVoxelSize || mRestarts != smoke.mRestarts ) {
            mIsReset = mIsReset || IsSimulated();
        }

        mBricks = bricks;
        mVoxelSize = voxelSize;
        mRestarts = smoke.mRestarts;
    }

    auto SmokeVolume::UpdateSimulation( const scene::SmokeComponent &smoke, const SmokeInputs &inputs ) -> void {
        const auto &motion{ smoke.mMotion };
        const auto seconds{ smoke.mIsPaused ? 0.0f : glm::min( inputs.mDelta, kMaxStep ) };
        const auto cell{ mVoxelSize * mScale };
        const auto rotation{ GetRotation( inputs.mTransform ) };
        const float3 cells{ mBricks * kBrickSide };

        mIsStepping = seconds > 0.0f || mIsReset;
        mIterations = motion.mIterations;
        mTime += seconds;
        mRevision += mIsStepping ? 1 : 0;

        // The middles of cells lie on whole numbers.
        const auto toCell{ [this, &cells]( const float3 &place ) { return place / mVoxelSize + 0.5f * cells - 0.5f; } };
        mSources.clear();

        const auto addSource{ [this, &toCell]( const scene::SmokeSource &source ) {
            if ( mSources.size() == scene::kMaxSmokeSources ) {
                return;
            }

            mSources.push_back( {
                .mPlace = { toCell( source.mPosition ), source.mRadius / mVoxelSize },
                .mVelocity = { source.mVelocity, source.mDensity },
                .mHeat = { source.mHeat, source.mSpread, 30.0f, source.mUnevenness },
            } );
        } };

        for ( const auto &burst: smoke.mBursts ) {
            addSource( burst.mSource );
        }

        for ( const auto &source: smoke.mSources ) {
            addSource( source );
        }

        const auto cellsToWorld{ inputs.mTransform * glm::scale( float4x4{ 1.0f }, float3{ mVoxelSize } ) *
                                 glm::translate( float4x4{ 1.0f }, 0.5f - 0.5f * cells ) };
        const float3 middle{ inputs.mTransform[3] };
        const auto reach{ 0.5f * glm::length( cells ) * cell };
        mColliders.clear();

        for ( const auto &obstacle: inputs.mObstacles ) {
            const auto size{ glm::length( obstacle.mHalfSize ) + obstacle.mRounding };

            if ( mColliders.size() == kMaxSmokeColliders || glm::distance( float3{ obstacle.mPose[3] }, middle ) > reach + size ) {
                continue;
            }

            mColliders.push_back( {
                .mToShape = glm::inverse( obstacle.mPose ) * cellsToWorld,
                .mShape = { obstacle.mHalfSize, obstacle.mRounding },
                .mVelocity = { obstacle.mVelocity * rotation, 0.0f },
            } );
        }

        mFrame.mBricks = { mBricks, mBricks.x * mBricks.y * mBricks.z };
        mFrame.mStep = { seconds, cell, seconds / cell, static_cast<f32>( mTime ) };
        mFrame.mForces = { motion.mLift, motion.mSwirl, motion.mTurbulence, motion.mWind };
        mFrame.mWind = { inputs.mWind * rotation, 0.0f };
        mFrame.mUp.w = std::exp( -motion.mFading * seconds );
        mFrame.mHeat.x = std::exp( -motion.mCooling * seconds );
        mFrame.mCounts.x = static_cast<u32>( mSources.size() );
        mFrame.mCounts.y = static_cast<u32>( mColliders.size() );
    }

    auto SmokeVolume::Clear() -> void {
        mClip.reset();
        mClipFrame.reset();
        mIsReset = true;
        mTime = 0.0;
    }

    auto SmokeVolume::Place( const u32 offset, const bool isMoved ) -> void {
        mOffset = offset;

        if ( isMoved || mIsReset ) {
            mIsMoved = true;
            mIsShadowDue = true;

            if ( mClip ) {
                mClip->Rewind();
                mClipFrame.reset();
            }
        }

        mFrame.mCounts.z = mOffset;
        mFrame.mCounts.w = GetMaximaOffset();
    }

    auto SmokeVolume::Prepare( const u64 frame, const usize bytes ) -> void {
        mBufferBytes = bytes;
        mGraph.AddWork( "Smoke",
            [this]( FrameGraph &graph ) { Register( graph ); },
            [this]( FGResourcePreparationContext &context, Blackboard &blackboard ) {
                (void)context.EnsureBufferCapacity( blackboard.Get<Resources>().mVoxels, mBufferBytes );
            } );
        mGraph.Prepare( frame );
    }

    auto SmokeVolume::Execute( const u64 frame ) -> void {
        mGraph.Execute( frame );
        mIsReset = false;
        mIsMoved = false;
        mIsStepping = false;
        mClipFrame.reset();

        if ( mIsShadowDue ) {
            mLitToSun = mToSun;
            mIsShadowDue = false;
        }
    }

    auto SmokeVolume::Register( FrameGraph &graph ) -> void {
        auto &resources{ graph.GetOrCreate<Resources>() };
        const usize brickCount{ mBricks.x * mBricks.y * mBricks.z };

        const auto buffer{ [&graph]( cstr name, const usize bytes, const BufferUsageFlags usage ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( usage | BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest )
                .SetHeapType( HeapType::eDeviceLocal ) );
        } };

        resources.mVoxels = graph.ImportBuffer( "Smoke_Voxels", [voxels = mVoxels] { return voxels; } );
        auto upload{ FGTask::Transfer( "Smoke_Upload", kPassGroup ) };
        upload.CopyDestination( resources.mVoxels );

        if ( IsSimulated() ) {
            const usize frameBytes{ sizeof( SmokeSimulationFrame ) + kWaitingSources * sizeof( SmokeSourceRecord ) + kMaxSmokeColliders * sizeof( SmokeColliderRecord ) };
            resources.mFrame = buffer( "Smoke_Frame", frameBytes, {} );
            resources.mArguments = buffer( "Smoke_Arguments", 2 * kAsleepArguments, BufferUsageFlagsBits::IndirectDraw );
            resources.mLists = buffer( "Smoke_Lists", 2 * brickCount * sizeof( u32 ), {} );
            resources.mState = buffer( "Smoke_State", 2 * brickCount * sizeof( u32 ), {} );
            upload.CopyDestination( resources.mFrame )
                .CopyDestination( resources.mArguments )
                .CopyDestination( resources.mState );
        }

        graph.AddTask( upload.RunsWhen( [this] { return mIsMoved || mIsStepping || mClipFrame; } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                Upload( context, blackboard.Get<Resources>() );
            } ) );

        if ( IsSimulated() ) {
            RegisterSimulation( graph );
        }

        RegisterShadow( graph );
    }

    auto SmokeVolume::Upload( TransferContext &context, const Resources &resources ) -> void {
        const usize brickCount{ mBricks.x * mBricks.y * mBricks.z };

        if ( mIsMoved ) {
            const eastl::vector<ubyte> nothing( GetBytes(), 0 );
            context.UploadArray( resources.mVoxels, mOffset, nothing );
        }

        if ( IsSimulated() ) {
            context.UploadValue( resources.mFrame, 0, mFrame );

            if ( !mSources.empty() ) {
                context.UploadArray( resources.mFrame, sizeof( SmokeSimulationFrame ), mSources );
            }

            if ( !mColliders.empty() ) {
                context.UploadArray( resources.mFrame, sizeof( SmokeSimulationFrame ) + kWaitingSources * sizeof( SmokeSourceRecord ), mColliders );
            }

            if ( mIsStepping ) {
                context.UploadValue( resources.mArguments, 0, eastl::array<u32, 6>{ 0, 1, 1, 0, 1, 1 } );
            }

            if ( mIsReset ) {
                context.UploadArray( resources.mState, 0, eastl::vector<u32>( 2 * brickCount, 0 ) );
            }

            return;
        }

        if ( !mClipFrame ) {
            return;
        }

        const auto &frame{ *mClipFrame };
        context.UploadArray( resources.mVoxels, GetMaximaOffset(), frame.mMaxima );

        // Neighbours in the list are neighbours in the buffer.
        for ( usize first{}; first < frame.mBricks.size(); ) {
            auto last{ first + 1 };

            while ( last < frame.mBricks.size() && frame.mBricks[last] == frame.mBricks[last - 1] + 1 ) {
                ++last;
            }

            context.Upload( resources.mVoxels, mOffset + usize{ frame.mBricks[first] } * kBrickBytes,
                frame.mVoxels.data() + first * asset::kSmokeBrickVoxels, ( last - first ) * kBrickBytes );
            first = last;
        }
    }

    auto SmokeVolume::RegisterSimulation( FrameGraph &graph ) -> void {
        auto &resources{ graph.GetOrCreate<Resources>() };

        const auto field{ [this, &graph]( cstr name, const Format format ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( mBricks.x * kBrickSide )
                .SetHeight( mBricks.y * kBrickSide )
                .SetDepth( mBricks.z * kBrickSide )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( format )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        resources.mVelocity = field( "Smoke_Velocity", Format::eRGBA16_FLOAT );
        resources.mForced = field( "Smoke_ForcedVelocity", Format::eRGBA16_FLOAT );
        resources.mCurl = field( "Smoke_Curl", Format::eRGBA16_FLOAT );
        resources.mSmoke = field( "Smoke_Field", Format::eRG16_FLOAT );
        resources.mNextSmoke = field( "Smoke_NextField", Format::eRG16_FLOAT );
        resources.mPredicted = field( "Smoke_Predicted", Format::eRG16_FLOAT );
        resources.mDivergence = field( "Smoke_Divergence", Format::eR16_FLOAT );
        resources.mPressure = field( "Smoke_Pressure", Format::eR32_FLOAT );
        resources.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Smoke_Sampler" )
            .SetFilter( SamplerFilter::eLinear )
            .SetWrap( SamplerWrapMode::eClampToEdge ) );

        const auto parameters{ []( ComputeContext &context, const Resources &resources ) {
            return SmokeParameters{
                .mFrame = context.GetAddress( resources.mFrame ),
                .mSampler = context.GetSampler( resources.mSampler ),
            };
        } };

        const auto isStepping{ [this] { return mIsStepping; } };
        const auto clear{ graph.CreateCompute( "Smoke_Clear", "smoke/SmokeClear_Comp.slang" ) };

        // Everything, when a simulation begins; later only bricks that fell asleep.
        const auto registerClear{ [&]( cstr name, const bool isEverything, FGTask::WorkCondition condition ) {
            auto task{ FGTask::Compute( name, kPassGroup ) };
            task.Reads( resources.mFrame )
                .Reads( resources.mLists )
                .Writes( resources.mVoxels )
                .Writes( resources.mVelocity )
                .Writes( resources.mForced )
                .Writes( resources.mCurl )
                .Writes( resources.mSmoke )
                .Writes( resources.mNextSmoke )
                .Writes( resources.mPredicted )
                .Writes( resources.mPressure );

            if ( !isEverything ) {
                task.IndirectArguments( resources.mArguments );
            }

            graph.AddTask( task.RunsWhen( eastl::move( condition ) )
                .Executes( [this, clear, parameters, isEverything]( ComputeContext &context, Blackboard &blackboard ) {
                    const auto &resources{ blackboard.Get<Resources>() };
                    auto values{ parameters( context, resources ) };
                    values.mLists = context.GetAddress( resources.mLists );
                    values.mVoxels = context.GetAddress( resources.mVoxels );
                    values.mOutputs = { context.GetUAV( resources.mVelocity ), context.GetUAV( resources.mForced ), context.GetUAV( resources.mCurl ),
                        context.GetUAV( resources.mSmoke ), context.GetUAV( resources.mNextSmoke ), context.GetUAV( resources.mPredicted ), context.GetUAV( resources.mPressure ) };
                    values.mStage = isEverything ? 1 : 0;
                    context.Bind( clear );
                    context.SetParameters( values );

                    if ( isEverything ) {
                        context.Dispatch( mBricks.x, mBricks.y, mBricks.z );
                    }
                    else {
                        context.DispatchIndirect( resources.mArguments, kAsleepArguments );
                    }
                } ) );
        } };

        registerClear( "Smoke_Begin", true, [this] { return mIsReset; } );

        const auto activate{ graph.CreateCompute( "Smoke_Activate", "smoke/SmokeActivate_Comp.slang" ) };
        graph.AddTask( FGTask::Compute( "Smoke_Activate", kPassGroup )
            .Reads( resources.mFrame )
            .Writes( resources.mState )
            .Writes( resources.mArguments )
            .Writes( resources.mLists )
            .RunsWhen( isStepping )
            .Executes( [this, activate, parameters]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &resources{ blackboard.Get<Resources>() };
                auto values{ parameters( context, resources ) };
                values.mArguments = context.GetAddress( resources.mArguments );
                values.mLists = context.GetAddress( resources.mLists );
                values.mState = context.GetAddress( resources.mState );
                context.Bind( activate );
                context.SetParameters( values );
                context.DispatchThreads( mFrame.mBricks.w, kActivateGroup );
            } ) );

        registerClear( "Smoke_FallAsleep", false, isStepping );

        // The steps over all active bricks differ in what they read and write.
        using Fill = void ( * )( ComputeContext &, const Resources &, SmokeParameters & );
        const auto registerStep{ [&]( cstr name, cstr shader, FGTask task, const Fill fill, FGTask::WorkCondition condition ) {
            const auto step{ graph.CreateCompute( name, shader ) };
            task.Reads( resources.mFrame )
                .Reads( resources.mLists )
                .IndirectArguments( resources.mArguments );

            graph.AddTask( task.RunsWhen( eastl::move( condition ) )
                .Executes( [step, parameters, fill]( ComputeContext &context, Blackboard &blackboard ) {
                    const auto &resources{ blackboard.Get<Resources>() };
                    auto values{ parameters( context, resources ) };
                    values.mLists = context.GetAddress( resources.mLists );
                    fill( context, resources, values );
                    context.Bind( step );
                    context.SetParameters( values );
                    context.DispatchIndirect( resources.mArguments, kActiveArguments );
                } ) );
        } };

        registerStep( "Smoke_Curl", "smoke/SmokeCurl_Comp.slang", FGTask::Compute( "Smoke_Curl", kPassGroup ).Reads( resources.mVelocity ).Writes( resources.mCurl ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mVelocity = context.GetSRV( fields.mVelocity );
                values.mOutputs[0] = context.GetUAV( fields.mCurl );
            }, isStepping );

        registerStep( "Smoke_Forces", "smoke/SmokeVelocity_Comp.slang",
            FGTask::Compute( "Smoke_Forces", kPassGroup ).Reads( resources.mVelocity ).Reads( resources.mSmoke ).Reads( resources.mCurl ).Writes( resources.mForced ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mVelocity = context.GetSRV( fields.mVelocity );
                values.mSmoke = context.GetSRV( fields.mSmoke );
                values.mCurl = context.GetSRV( fields.mCurl );
                values.mOutputs[0] = context.GetUAV( fields.mForced );
            }, isStepping );

        registerStep( "Smoke_Divergence", "smoke/SmokeDivergence_Comp.slang", FGTask::Compute( "Smoke_Divergence", kPassGroup ).Reads( resources.mForced ).Writes( resources.mDivergence ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mVelocity = context.GetSRV( fields.mForced );
                values.mOutputs[0] = context.GetUAV( fields.mDivergence );
            }, isStepping );

        // The last step's pressure is a good first guess, so a few rounds are enough.
        const auto solve{ graph.CreateCompute( "Smoke_Pressure", "smoke/SmokePressure_Comp.slang" ) };
        graph.AddTask( FGTask::Compute( "Smoke_Pressure", kPassGroup )
            .Reads( resources.mFrame )
            .Reads( resources.mLists )
            .Reads( resources.mForced )
            .Reads( resources.mDivergence )
            .Writes( resources.mPressure )
            .IndirectArguments( resources.mArguments )
            .RunsWhen( isStepping )
            .Executes( [this, solve, parameters]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &resources{ blackboard.Get<Resources>() };
                auto values{ parameters( context, resources ) };
                values.mLists = context.GetAddress( resources.mLists );
                values.mVelocity = context.GetSRV( resources.mForced );
                values.mDivergence = context.GetSRV( resources.mDivergence );
                values.mPressure = context.GetUAV( resources.mPressure );
                context.Bind( solve );

                for ( u32 half{}; half < 2 * mIterations; ++half ) {
                    if ( half != 0 ) {
                        context.WaitForWrites( resources.mPressure );
                    }

                    values.mStage = half % 2;
                    context.SetParameters( values );
                    context.DispatchIndirect( resources.mArguments, kActiveArguments );
                }
            } ) );

        registerStep( "Smoke_Project", "smoke/SmokeProject_Comp.slang",
            FGTask::Compute( "Smoke_Project", kPassGroup ).Reads( resources.mForced ).Reads( resources.mPressure ).Writes( resources.mVelocity ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mVelocity = context.GetSRV( fields.mForced );
                values.mPressure = context.GetSRV( fields.mPressure );
                values.mOutputs[0] = context.GetUAV( fields.mVelocity );
            }, isStepping );

        registerStep( "Smoke_Predict", "smoke/SmokeAdvect_Comp.slang",
            FGTask::Compute( "Smoke_Predict", kPassGroup ).Reads( resources.mVelocity ).Reads( resources.mSmoke ).Writes( resources.mPredicted ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mVelocity = context.GetSRV( fields.mVelocity );
                values.mSmoke = context.GetSRV( fields.mSmoke );
                values.mOutputs[0] = context.GetUAV( fields.mPredicted );
                values.mStage = 0;
            }, isStepping );

        registerStep( "Smoke_Advect", "smoke/SmokeAdvect_Comp.slang",
            FGTask::Compute( "Smoke_Advect", kPassGroup ).Reads( resources.mVelocity ).Reads( resources.mSmoke ).Reads( resources.mPredicted ).Writes( resources.mNextSmoke ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mVelocity = context.GetSRV( fields.mVelocity );
                values.mSmoke = context.GetSRV( fields.mSmoke );
                values.mPredicted = context.GetSRV( fields.mPredicted );
                values.mOutputs[0] = context.GetUAV( fields.mNextSmoke );
                values.mStage = 1;
            }, isStepping );

        // Also when only the buffer changed: the fields are still there.
        registerStep( "Smoke_Publish", "smoke/SmokePublish_Comp.slang",
            FGTask::Compute( "Smoke_Publish", kPassGroup ).Reads( resources.mNextSmoke ).Writes( resources.mSmoke ).Writes( resources.mState ).Writes( resources.mVoxels ),
            []( ComputeContext &context, const Resources &fields, SmokeParameters &values ) {
                values.mSmoke = context.GetSRV( fields.mNextSmoke );
                values.mState = context.GetAddress( fields.mState );
                values.mVoxels = context.GetAddress( fields.mVoxels );
                values.mOutputs[0] = context.GetUAV( fields.mSmoke );
            }, [this] { return mIsStepping || mIsMoved; } );
    }

    auto SmokeVolume::RegisterShadow( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.CreateCompute( "Smoke_Shadow", "smoke/SmokeShadow_Comp.slang" ) };

        graph.AddTask( FGTask::Compute( "Smoke_Shadow", kPassGroup )
            .Writes( graph.GetData<Resources>().mVoxels )
            .RunsWhen( [this] { return mIsShadowDue; } )
            .Executes( [this, pipeline]( ComputeContext &context, Blackboard &blackboard ) {
                const bool hasSun{ glm::dot( mToSun, mToSun ) > 0.0f };
                context.Bind( pipeline );
                context.SetParameters( SmokeShadowParameters{
                    .mData = context.GetAddress( blackboard.Get<Resources>().mVoxels ),
                    .mBricks = mBricks,
                    .mVoxels = mOffset,
                    .mMaxima = GetMaximaOffset(),
                    .mShadows = GetShadowOffset(),
                    .mVoxelSize = mVoxelSize * mScale,
                    .mToSun = { hasSun ? glm::normalize( mToSun ) : float3{ 0.0f }, hasSun ? 1.0f : 0.0f },
                    .mUp = { float3{ mFrame.mUp }, 0.0f },
                } );
                context.Dispatch( mBricks.x, mBricks.y, mBricks.z );
            } ) );
    }

    // =================================================
    // The smoke of a world
    // =================================================

    static constexpr usize kSmallestBuffer{ 16 };
    static constexpr usize kBufferStep{ 4'194'304 };// bytes

    SmokeWorld::SmokeWorld( WorldRenderState & ) {
        mVoxels = eastl::make_shared<FGSharedBufferStorage>();
        mVoxels->mDescription = rhi::BufferCreateDescription{}
            .SetName( "Smoke_Voxels" )
            .SetByteSize( kSmallestBuffer )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
    }

    auto SmokeWorld::GetVoxels() const -> const eastl::shared_ptr<FGSharedBufferStorage> & {
        return mVoxels;
    }

    auto SmokeWorld::GetVisible() const -> const eastl::vector<Visible> & {
        return mVisible;
    }

    auto SmokeWorld::Find( const u64 actor ) const -> const SmokeVolume * {
        const auto *found{ eastl::find_if( mSlots.begin(), mSlots.end(), [actor]( const Slot &slot ) { return slot.mActor == actor; } ) };
        return actor != 0 && found != mSlots.end() ? found->mVolume.get() : nullptr;
    }

    auto SmokeWorld::FindSlot( const u64 actor ) -> Slot * {
        const auto find{ [this]( const u64 value ) {
            auto *found{ eastl::find_if( mSlots.begin(), mSlots.end(), [value]( const Slot &slot ) { return slot.mActor == value; } ) };
            return found != mSlots.end() ? found : nullptr;
        } };

        if ( auto *slot{ find( actor ) } ) {
            return slot;
        }

        auto *slot{ find( 0 ) };

        if ( slot ) {
            slot->mActor = actor;

            // The graph of one that is gone serves the next.
            if ( slot->mVolume ) {
                slot->mVolume->Clear();
            }
            else {
                slot->mVolume = eastl::make_unique<SmokeVolume>( mVoxels );
            }
        }

        return slot;
    }

    auto SmokeWorld::Prepare( const scene::World &world, const u64 frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame == mFrame ) {
            return;
        }

        mFrame = frame;
        Update( world );
        Arrange();

        for ( const auto &slot: mSlots ) {
            if ( slot.mBytes != 0 ) {
                slot.mVolume->Prepare( frame, mCapacity );
            }
        }
    }

    auto SmokeWorld::Execute( const u64 frame ) -> void {
        for ( const auto &slot: mSlots ) {
            if ( slot.mBytes != 0 && frame == mFrame ) {
                slot.mVolume->Execute( frame );
            }
        }
    }

    // Everything moved with the world's origin at once: nothing that is solid was that fast.
    auto SmokeWorld::Invalidate() -> void {
        mObstacles.Clear();
    }

    auto SmokeWorld::Update( const scene::World &world ) -> void {
        const auto &time{ world.GetTime() };
        // A world that wasn't updated since stands still.
        const auto delta{ time.mFrame != mWorldFrame ? time.mDelta : 0.0f };
        mWorldFrame = time.mFrame;

        const auto sun{ world.FindSunLight() };
        const auto &registry{ world.GetRegistry() };

        const auto simulated{ registry.view<scene::SmokeComponent>() };
        const bool hasSimulations{ eastl::any_of( simulated.begin(), simulated.end(), [&simulated]( const entt::entity entity ) {
            return simulated.get<scene::SmokeComponent>( entity ).mMode == scene::SmokeMode::eSimulated;
        } ) };

        if ( hasSimulations ) {
            mObstacles.Update( world, delta );
        }
        else {
            mObstacles.Clear();
        }

        bool hasTooMany{};

        for ( auto &slot: mSlots ) {
            slot.mIsUsed = false;
        }

        const auto smokes{ registry.view<scene::TagComponent, scene::TransformComponent, scene::SmokeComponent>() };

        // Those that are gone make room first.
        for ( const auto [entity, tag, transform, smoke]: smokes.each() ) {
            auto *slot{ eastl::find_if( mSlots.begin(), mSlots.end(), [&tag]( const Slot &other ) { return other.mActor == tag.GetGuid(); } ) };

            if ( tag.IsActive() && slot != mSlots.end() ) {
                slot->mIsUsed = true;
            }
        }

        for ( auto &slot: mSlots ) {
            if ( !slot.mIsUsed ) {
                slot.mActor = 0;
                slot.mBytes = 0;
            }
        }

        for ( const auto [entity, tag, transform, smoke]: smokes.each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            auto *slot{ FindSlot( tag.GetGuid() ) };

            if ( !slot ) {
                hasTooMany = true;
                continue;
            }

            const auto &pose{ transform.GetWorldTransform() };
            slot->mVolume->Update( smoke, {
                .mTransform = pose,
                .mWind = world.GetWindField().Sample( float3{ pose[3] } ),
                .mToSun = sun ? eastl::optional<float3>{ sun->mDirection } : eastl::nullopt,
                .mDelta = delta,
                .mObstacles = mObstacles.GetObstacles(),
            } );
        }

        if ( hasTooMany && !mHasTooMany ) {
            MKT_CORE_LOGGER_WARN( "More than {} actors have smoke. The rest stays empty.", kMaxSmokeVolumes );
        }

        mHasTooMany = hasTooMany;
    }

    auto SmokeWorld::FindGap( const u32 bytes ) const -> u32 {
        eastl::vector<const Slot *> placed{};

        for ( const auto &slot: mSlots ) {
            if ( slot.mBytes != 0 ) {
                placed.push_back( &slot );
            }
        }

        eastl::sort( placed.begin(), placed.end(), []( const Slot *a, const Slot *b ) { return a->mOffset < b->mOffset; } );
        u32 end{};

        for ( const auto *slot: placed ) {
            if ( slot->mOffset - end >= bytes ) {
                break;
            }

            end = slot->mOffset + slot->mBytes;
        }

        return end;
    }

    auto SmokeWorld::Arrange() -> void {
        eastl::array<bool, kMaxSmokeVolumes> isMoved{};
        usize needed{ kSmallestBuffer };
        mVisible.clear();

        for ( usize index{}; index < mSlots.size(); ++index ) {
            auto &slot{ mSlots[index] };
            const auto bytes{ slot.mActor != 0 ? slot.mVolume->GetBytes() : 0 };

            if ( bytes != slot.mBytes ) {
                slot.mBytes = 0;
                slot.mOffset = bytes != 0 ? FindGap( bytes ) : 0;
                slot.mBytes = bytes;
                isMoved[index] = true;
            }

            needed = eastl::max( needed, usize{ slot.mOffset } + slot.mBytes );
        }

        // A larger buffer is a new one: everyone writes their part again.
        const bool isNewBuffer{ needed > mCapacity };

        if ( isNewBuffer ) {
            mCapacity = ( needed + kBufferStep - 1 ) / kBufferStep * kBufferStep;
        }

        for ( usize index{}; index < mSlots.size(); ++index ) {
            const auto &slot{ mSlots[index] };

            if ( slot.mBytes != 0 ) {
                slot.mVolume->Place( slot.mOffset, isMoved[index] || isNewBuffer );
                mVisible.push_back( { .mActor = slot.mActor, .mVolume = slot.mVolume.get() } );
            }
        }
    }

}// namespace mikoto::graphics
