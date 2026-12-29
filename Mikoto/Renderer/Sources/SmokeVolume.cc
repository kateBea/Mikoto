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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/LightUnits.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/Smoke/SmokeVolume.hh>

#include <Scene/Components/SmokeComponent.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;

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

        const auto pipeline{ [&graph]( cstr name, cstr shader ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( PipelineType::eCompute )
                .PushShader( shader, FGStageType::eCompute ) );
        } };

        const auto isStepping{ [this] { return mIsStepping; } };
        const auto clear{ pipeline( "Smoke_Clear", "smoke/SmokeClear_Comp.slang" ) };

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

        const auto activate{ pipeline( "Smoke_Activate", "smoke/SmokeActivate_Comp.slang" ) };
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
                context.Dispatch( ( mFrame.mBricks.w + kActivateGroup - 1 ) / kActivateGroup, 1, 1 );
            } ) );

        registerClear( "Smoke_FallAsleep", false, isStepping );

        // The steps over all active bricks differ in what they read and write.
        using Fill = void ( * )( ComputeContext &, const Resources &, SmokeParameters & );
        const auto registerStep{ [&]( cstr name, cstr shader, FGTask task, const Fill fill, FGTask::WorkCondition condition ) {
            const auto step{ pipeline( name, shader ) };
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
        const auto solve{ pipeline( "Smoke_Pressure", "smoke/SmokePressure_Comp.slang" ) };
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
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Smoke_Shadow" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "smoke/SmokeShadow_Comp.slang", FGStageType::eCompute ) ) };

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
}// namespace mikoto::renderer
