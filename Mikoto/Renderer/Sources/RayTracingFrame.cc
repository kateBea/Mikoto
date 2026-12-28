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

// Per-frame ray tracing state: view constants, frame/denoiser/reconstruction
// uploads, previous-pose history and the bindless resource table.

#include <cmath>
#include <cstring>
#include <exception>
#include <limits>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>

#include <Memory/HeapAllocator.hh>

#include <Logging/Logger.hh>

#include <Material/Bssrdf.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CameraLens.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>


#include <Scene/Camera.hh>
#include <Scene/World.hh>
#include <Scene/Wind.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;
    using namespace scene;

    // How far the exposure moves before path tracing starts over for unlit surfaces.
    static constexpr f32 kUnlitToleranceStops{ 0.1f };

    auto RayTracingModule::AppendSceneBytes( eastl::vector<ubyte> &data, const void *source, usize size ) -> void {
        if ( size == 0 ) {
            return;
        }

        const auto offset{ data.size() };
        data.resize( offset + size );
        std::memcpy( data.data() + offset, source, size );
    }

    auto RayTracingModule::IsOcclusionActive() const -> bool {
        return mTracePassTracesOcclusion && ( ( !mTracePassUsesPathTracing && mConfiguration.mAmbientOcclusionEnabled ) || mAmbientOcclusionDebugEnabled );
    }

    auto RayTracingModule::PrepareGeometryUpload( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        // Reuse device-local storage; graph read/write barriers protect earlier ray consumers.
        // Only packed shapes are uploaded here: arena meshes are already on the GPU.
        const auto upload{ [&]( FGBufferHandle handle, const auto &values ) {
            const usize bytes{ values.size() * sizeof( values[0] ) };

            if ( bytes == 0 ) {
                return;
            }

            context.EnsureBufferCapacity( handle, bytes );
            mGeometryUploads.Upload( handle, 0, values.data(), bytes );
        } };

        upload( mAttributeBuffer, mSharedRay->mPackedScene.mAttributes );
        upload( mIndexBuffer, mSharedRay->mPackedScene.mIndices );

        // Deformed regions follow the packed layout. New storage starts empty, so every
        // region is written again, its previous rows included.
        constexpr usize kMinimumDeformedBytes{ 64 };
        const usize deformedBytes{ eastl::max<usize>( usize{ mSharedRay->mPackedScene.mDeformedFloat4s } * sizeof( float4 ), kMinimumDeformedBytes ) };

        if ( context.EnsureBufferCapacity( mDeformedBuffer, deformedBytes ) ) {
            mSharedRay->mDeformedValid = false;
            mSharedRay->mSurfacesValid = false;
        }
    }

    auto RayTracingModule::PrepareSceneUpload( TransferContext &context ) -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        const auto &scene{ mSharedRay->mPackedScene };
        eastl::vector<u32> textures{};
        textures.reserve( scene.mTextures.size() );

        for ( const auto &texture: scene.mTextures ) {
            textures.push_back( context.GetExternalSRV( texture ) );
        }

        // Graphs load textures of their own, which may arrive in any frame.
        if ( !mSceneUpload.mIsPending && scene.mGraphPrograms.empty() && mSceneUpload.mGeometryRevision == mSharedRay->mGeometryRevision &&
             mSceneUpload.mAddress == context.GetAddress( mSceneDataBuffer ) && mSceneUpload.mTextures == textures ) {
            return;
        }

        auto data{ ResolveSceneTextures( textures ) };
        mGraphParameterBytes = data.size();
        mGraphPayload.Begin();
        eastl::vector<material::MaterialGraphBinding> bindings{};
        for ( const auto& graph: mSharedRay->mPackedScene.mGraphPrograms ) {
            auto binding{ mGraphPayload.Append( context, graph ) };
            // Unconnected surface constants already live in the native factors.
            binding.mConstantMask &= binding.mConnectedMask;
            bindings.push_back( binding );
        }
        const auto address{ mGraphPayload.Prepare( context, mSceneDataBuffer, data.size() ) };
        for ( auto& binding: bindings ) {
            if ( binding.mProgram != 0 ) {
                binding.mProgram += address - 1;
            }
        }
        SceneHeader header{};
        std::memcpy( &header, data.data(), sizeof( header ) );
        for ( u32 index{}; index < header.mMaterialCount; ++index ) {
            const auto offset{ sizeof( header ) + index * sizeof( Material ) + offsetof( Material, mGraph ) };
            material::MaterialGraphBinding token{};
            std::memcpy( &token, data.data() + offset, sizeof( token ) );
            if ( token.mProgram != 0 ) {
                const auto& binding{ bindings.at( token.mProgram - 1 ) };
                std::memcpy( data.data() + offset, &binding, sizeof( binding ) );
            }
        }
        if ( mGraphPayload.HasChanges() ) {
            ResetAccumulation();
        }

        mFrameUploads.Upload( mSceneDataBuffer, 0, data.data(), data.size() );
        mSceneUpload = SceneUpload{
            .mGeometryRevision = mSharedRay->mGeometryRevision,
            .mAddress = context.GetAddress( mSceneDataBuffer ),
            .mTextures = eastl::move( textures ),
            .mIsPending = true,
        };
    }

    auto RayTracingModule::PrepareFrameUpload( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER();

        PrepareSceneUpload( context );
        mFrameUploads.UploadValue( mViewEffectsBuffer, 0, mViewEffects );
        PrepareDenoiserUpload( context );
        PrepareRestirUpload( context );
        PrepareRadianceCacheUpload( context );
        PreparePathGuidingUpload( context );
        BindFrameResources( context );
        mFrameUploads.UploadValue( mFrameConstantsBuffer, 0, mFrameConstants );
    }

    auto RayTracingModule::CapturePositionHistory( PositionHistory &history ) -> void {
        if ( history.mGeometryRevision == mGeometryRevision ) {
            return;
        }

        // Camera movement never repacks the scene. Avoid gathering millions of
        // unchanged positions just to update the previous camera matrix.
        //
        // Layout (read by GetPreviousHitPosition in PathTracing_Common.slang):
        //   [ object-to-world rows, 3 float4 per instance ][ object-space position per packed vertex ]
        // Previous world position = previous rows * previous local position. Arena
        // shapes never deform, so their current positions are also the previous ones.
        const auto &scene{ mSharedRay->mPackedScene };
        const usize rows{ scene.mInstances.size() * 3 };

        history.mPositions.resize( rows + scene.mPackedVertexCount );

        for ( usize instance{}; instance < scene.mInstances.size(); ++instance ) {
            for ( usize row{}; row < 3; ++row ) {
                history.mPositions[instance * 3 + row] = scene.mInstances[instance].mObjectToWorld[row];
            }
        }

        usize slot{ rows };

        for ( const auto &shape: scene.mPackedShapes ) {
            for ( u32 vertex{}; vertex < shape.mVertexCount; ++vertex ) {
                float3 position{};
                std::memcpy( &position, scene.mAttributes.data() + shape.mPositionOffset + usize{ vertex } * kPositionStreamStride, sizeof( position ) );
                history.mPositions[slot++] = float4{ position, 0.0f };
            }
        }
        history.mGeometryRevision = mGeometryRevision;
        history.mTopologyRevision = mTopologyRevision;
        history.mUploadPending = true;
    }

    auto RayTracingModule::PreparePositionHistoryUpload( TransferContext &context, FGBufferHandle buffer, PositionHistory &history ) -> void {
        // Replaced/reordered geometry has no valid previous vertex correspondence,
        // even when its vertex count is unchanged. Start it at its current pose.
        // A different record count means instances started or stopped sharing a
        // shape: positions no longer correspond, so restart at the current pose.
        const auto &scene{ mSharedRay->mPackedScene };
        const bool sameLayout{ history.mPositions.size() == scene.mInstances.size() * 3 + scene.mPackedVertexCount };

        if ( history.mGeometryRevision == 0 || history.mTopologyRevision != mTopologyRevision || !sameLayout ) {
            history.mGeometryRevision = 0;
            CapturePositionHistory( history );
        }

        const auto bytes{ history.mPositions.size() * sizeof( core::float4 ) };
        const bool replaced{ context.EnsureBufferCapacity( buffer, bytes ) };
        history.mUploadPending |= replaced;
        if ( history.mUploadPending ) {
            // Upload once per captured pose (or fresh storage), not once per view
            // update. Transfer and ray-read dependencies remain owned by the graph.
            mFrameUploads.Upload( buffer, 0, history.mPositions.data(), bytes );
        }
    }

    auto RayTracingModule::PrepareDenoiserUpload( TransferContext &context ) -> void {
        if ( !mTracePassWritesFrame ) {
            return;
        }

        // After a cut nothing has moved: the last pose is this one.
        if ( !mHasLastFrame ) {
            CapturePositionHistory( mPreviousPositions );
        }

        PreparePositionHistoryUpload( context, mPreviousPositionsBuffer, mPreviousPositions );

        const auto getImage{ [&context]( const FGTextureHandle texture ) {
            return texture.mHandle ? context.GetUAV( texture ) : 0u;
        } };

        mDenoiserData.mSignalImages = { getImage( mSignals.mColor ), getImage( mSignals.mDiffuse ), getImage( mSignals.mSpecular ), getImage( mSignals.mBase ) };
        mDenoiserData.mGuideImages = { getImage( mGuides.mDiffuseAlbedo ), getImage( mGuides.mSpecularAlbedo ), getImage( mGuides.mNormalRoughness ), getImage( mGuides.mDepth ) };
        mDenoiserData.mMotionImages = { getImage( mGuides.mMotion ), getImage( mGuides.mSpecularHitDistance ), getImage( mLightChange ), 0u };
        mDenoiserData.mPreviousPositions = context.GetAddress( mPreviousPositionsBuffer );
        mDenoiserData.mSize = GetFrameDimensions();
        mDenoiserData.mFrameIndex = mTraceFrameIndex;

        // The matrices stay without jitter, so motion describes motion and not where in the pixel rays go.
        mDenoiserData.mPreviousViewProjection = mHasLastFrame ? mLastViewProjection : mDenoiserData.mViewProjection;
        mDenoiserData.mPreviousViewDepth = mHasLastFrame ? mLastViewDepth : mDenoiserData.mViewDepth;
        mDenoiserData.mJitter = float4{ mTracePassUsesPathTracing ? GetFilmJitter() : float2{}, mHasLastFrame ? 1.0f : 0.0f, 0.0f };
        mDenoiserData.mOptions = uint4{ mDenoiserSettings.mFollowsClearSurfaces ? 1u : 0u, GetSparsePattern(), 0u, 0u };
        mDenoiserData.mLightProbes = mTracePassFindsLightChange ? context.GetAddress( mLightProbes ) : 0;
        mDenoiserData.mHasLightProbes = mHasLightProbes && mHasLastFrame ? 1u : 0u;
        mFrameUploads.UploadValue( mDenoiserDataBuffer, 0, mDenoiserData );
    }

    auto RayTracingModule::ResolveSceneTextures( const eastl::span<const u32> textures ) const -> eastl::vector<ubyte> {
        auto data{ mSharedRay->mPackedScene.mSceneData };
        SceneHeader header{};
        std::memcpy( &header, data.data(), sizeof( header ) );

        const auto resolve{ [&]( i32 index ) -> i32 {
            return index < 0 ? kInvalidTextureIndex : as<i32>( textures[as<usize>( index )] );
        } };

        header.mEnvironmentIndex = resolve( header.mEnvironmentIndex );

        // The CPU header stores the first face slot. Raygen expects a byte offset.
        if ( header.mHasFaces ) {
            const auto firstFace{ header.mFaceOffset };
            header.mFaceOffset = as<u32>( data.size() );

            for ( usize face{}; face < mEnvironmentFaces.size(); ++face ) {
                const auto descriptor{ textures[firstFace + face] };
                AppendSceneBytes( data, &descriptor, sizeof( descriptor ) );
            }
        }

        std::memcpy( data.data(), &header, sizeof( header ) );

        for ( u32 index{}; index < header.mMaterialCount; ++index ) {
            Material material{};
            const usize offset{ sizeof( header ) + index * sizeof( Material ) };
            std::memcpy( &material, data.data() + offset, sizeof( material ) );

            VisitMaterialTextures( material, [&]( material::MapType, i32 &texture ) {
                texture = resolve( texture );
            } );

            std::memcpy( data.data() + offset, &material, sizeof( material ) );
        }

        return data;
    }

    auto RayTracingModule::BindFrameResources( TransferContext &context ) -> void {
        // Scene arrays use buffer addresses. Textures, samplers and the TLAS use descriptor indices.
        mFrameConstants.mDenoiser = mTracePassWritesFrame ? context.GetAddress( mDenoiserDataBuffer ) : 0;
        mFrameConstants.mAttributes = context.GetAddress( mAttributeBuffer );
        mFrameConstants.mIndices = context.GetAddress( mIndexBuffer );
        mFrameConstants.mArenaAttributes = context.GetAddress( mArenaAttributeBuffer );
        mFrameConstants.mArenaIndices = context.GetAddress( mArenaIndexBuffer );
        mFrameConstants.mDeformed = context.GetAddress( mDeformedBuffer );
        mFrameConstants.mData = context.GetAddress( mSceneDataBuffer );
        mFrameConstants.mViewEffects = context.GetAddress( mViewEffectsBuffer );

        mFrameConstants.mOutput = context.GetUAV( mRadianceOutput );
        mFrameConstants.mAuxiliary = context.GetUAV( mAccumulatedLightingOutput );
        mFrameConstants.mHistory = mLightingHistory.mHandle ? context.GetSRV( mLightingHistory ) : 0;
        mFrameConstants.mOcclusionOutput = context.GetUAV( mOcclusionOutput );
        mFrameConstants.mOcclusionHistory = context.GetSRV( mOcclusionHistory );
        mFrameConstants.mOcclusion = glm::uvec4{ IsOcclusionActive(),
            mConfiguration.mAoSamplesPerFrame, mAccumulatedOcclusionSamples, mConfiguration.mUseCosineWeightedAoSampling };
        mFrameConstants.mOcclusionMaxDistance = mConfiguration.mAoMaxDistance > 0.0f ? mConfiguration.mAoMaxDistance : 1e30f;
        mFrameConstants.mLightTree = mSharedRay->mPackedScene.mLightTree;
        mFrameConstants.mMaterialSampler = context.GetSampler( mMaterialSampler );
        mFrameConstants.mAtmosphereSampler = context.GetSampler( mAtmosphereSampler );
        mFrameConstants.mScene = context.GetRayScene( mSceneAccelerationStructure );
        mFrameConstants.mClusterDetail = mGeometry ? core::float4{ mGeometry->GetAllowedError() * mGeometry->GetClusterErrorScale(), 0.0f, 0.0f } : core::float4{};
        for ( usize table{}; table < mOpenPbrTables.mTables.size(); ++table ) {
            mFrameConstants.mOpenPbrTables[table] = context.GetSRV( mOpenPbrTables.mTables[table] );
        }
        mFrameConstants.mOpenPbrSampler = context.GetSampler( mOpenPbrTables.mSampler );

        for ( usize index{}; index < mAtmosphereTextures.size(); ++index ) {
            const auto &texture{ mAtmosphereTextures[index] };
            mFrameConstants.mAtmosphereTextures[index] = texture
                                                             ? context.GetExternalSRV( texture )
                                                             : 0;
        }

        mFrameConstants.mFrame = glm::uvec4{
            mTraceFrameIndex,
            mTracePassUsesPathTracing ? mActivePathSamples : mConfiguration.mRayGiSamplesPerFrame,
            mTracePassUsesPathTracing ? mConfiguration.mPathMaxBounces : mConfiguration.mRayGiMaxBounces,
            mTracePassUsesPathTracing ? 1u : 0u
        };
        // Spectral transport is a path-tracing mode; hybrid lighting stays RGB.
        mFrameConstants.mSpectral = mTracePassUsesPathTracing && mConfiguration.mSpectralRenderingEnabled ? 1u : 0u;
        mFrameConstants.mDispatchSize = mDimensions;
        mFrameConstants.mRasterDistances = mRasterDistances.mHandle ? context.GetSRV( mRasterDistances ) : 0;
        mFrameConstants.mUpscaleGuides = mTracePassUsesHalfResolution
                                             ? core::uint2{ context.GetUAV( mUpscaleAlbedos ), context.GetUAV( mUpscaleNormals ) }
                                             : core::uint2{};
        mFrameConstants.mIndirectScale = mTracePassUsesHalfResolution ? kIndirectScale : 1u;
        mFrameConstants.mAovImages = mTracePassUsesAovs
                                         ? glm::uvec4{ context.GetUAV( mAovs.mAlbedoDepth ), context.GetUAV( mAovs.mNormal ), context.GetUAV( mAovs.mSpecular ), 1u }
                                         : glm::uvec4{};

        // Offline polish ( PathTracing_Pixel.slang ): path tracing only, and adaptive sampling only while
        // the image accumulates ( a denoiser restarts every frame ).
        const bool progressive{ mTracePassUsesPathTracing && !mTracePassWritesFrame };
        const bool adaptive{ progressive && mTracePassUsesAdaptiveSampling && mConfiguration.mAdaptiveSamplingEnabled };
        mFrameConstants.mSampling = glm::vec4{
            mTracePassUsesPathTracing && mConfiguration.mFireflyClamp == PathFireflyClamp::eUser ? LuminanceToShader( mConfiguration.mFireflyClampNits ) : 0.0f,
            mTracePassUsesPathTracing && mConfiguration.mFireflyClamp == PathFireflyClamp::eAuto ? kAutoFireflyClampRatio : 0.0f,
            adaptive ? mConfiguration.mAdaptiveSamplingThreshold : 0.0f,
            mTracePassUsesPathTracing && !mConfiguration.mCausticsEnabled ? kCausticsOffRoughness : 0.0f,
        };
        mFrameConstants.mSamplingImages = glm::uvec4{ adaptive ? context.GetUAV( mSampleStatistics ) : 0u, progressive ? mFadedSamples : 0u, 0u, 0u };
        mFrameConstants.mShadowCatcher = glm::vec4{ mTracePassUsesPathTracing && mConfiguration.mShadowCatcherEnabled ? 1.0f : 0.0f,
            mConfiguration.mShadowCatcherHeight, 0.0f, 0.0f };
        mFrameConstants.mOptions = glm::uvec4{ mTracePassWritesFrame ? 0u : mAccumulatedRadianceSamples, TracesDirectLight( mConfiguration ) && !SamplesLamps() ? mConfiguration.mShadowSamplesPerFrame : 0u,
            ( mConfiguration.mReflectionsEnabled ? kHybridReflectionsOption : 0u ) |
                ( mConfiguration.TracesIndirectLight() ? kHybridGiOption : 0u ) |
                ( mHybridShadowHistoryValid ? kHybridShadowHistoryOption : 0u ) |
                ( mSunShadowPipeline.mHandle != 0 ? kHybridWithoutSunsOption : 0u ),
            mTracePassUsesPathTracing ? mConfiguration.mPathMaxSamples : mConfiguration.mReflectionMaxBounces };
    }

    auto RayTracingModule::PrepareView( const scene::Camera &camera, f32 environmentScale ) -> void {
        if ( mConfiguration.mPathTracingEnabled && mAccumulatedRadianceSamples > mConfiguration.mPathMaxSamples ) {
            mAccumulatedRadianceSamples = 0;
        }

        const auto inverse{ glm::inverse( camera.GetViewProjection() ) };

        // Motion blur: camera samples spread between the shutter's opening and this pose.
        const bool blurred{ mConfiguration.mPathTracingEnabled && mHasShutter };
        mFrameConstants.mShutterInverseViewProjection = blurred ? glm::inverse( mShutterViewProjection ) : inverse;
        mFrameConstants.mShutter = core::float4{ mShutterPosition, blurred ? 1.0f : 0.0f };

        // PBRT's perspective camera samples a finite aperture and aims at a focus plane.
        // https://pbr-book.org/4ed/Cameras_and_Film/Projective_Camera_Models
        // Denoisers with a memory follow sharp surfaces: their pictures are blurred after ( DepthOfFieldModule ).
        // The shader tells a pinhole by its radius; hybrid lighting reads the forward axis without a lens too.
        const auto pose{ glm::inverse( camera.GetViewMatrix() ) };
        const auto forward{ float4{ -glm::normalize( float3{ pose[2] } ), 0.0f } };
        mViewEffects.mLens = { .mForward = forward };

        if ( const auto &settings{ camera.GetDepthOfFieldSettings() };
             mConfiguration.mPathTracingEnabled && settings.mEnabled && !camera.IsOrthographic() && !mDenoiserSettings.HasMemory() ) {
            const auto lens{ GetCameraLens( settings, mFocusDistance ) };
            mViewEffects.mLens = {
                .mRight = float4{ glm::normalize( float3{ pose[0] } ), lens.mApertureRadius },
                .mUp = float4{ glm::normalize( float3{ pose[1] } ), lens.mFocusDistance },
                .mForward = forward,
                .mAperture = float4{ lens.mBladeCount, lens.mBladeCurvature, lens.mBladeRotation, 0.0f },
            };
        }

        // Path tracing averages frames: what follows the exposure keeps its light until the exposure is visibly another one.
        const f32 unlitLight{ 1.0f / mExposure };
        const bool averages{ mConfiguration.mPathTracingEnabled && mGeometry && mGeometry->FollowsExposure() };

        if ( !averages || std::abs( std::log2( unlitLight / mFrameConstants.mUnlitLight ) ) > kUnlitToleranceStops ) {
            mFrameConstants.mUnlitLight = unlitLight;
        }

        // Camera, lens and transport changes invalidate the radiance averaged into this view.
        u64 viewHash{ kRevisionHashSeed };
        Hash( viewHash, inverse );
        Hash( viewHash, mConfiguration.mPathMaxBounces );
        Hash( viewHash, mConfiguration.mPathTracingEnabled );
        Hash( viewHash, mConfiguration.mSpectralRenderingEnabled );
        Hash( viewHash, mConfiguration.mShadowsEnabled );
        Hash( viewHash, SamplesLamps() );
        Hash( viewHash, mConfiguration.mReflectionsEnabled );
        Hash( viewHash, mConfiguration.TracesIndirectLight() );
        Hash( viewHash, mConfiguration.mShadowSamplesPerFrame );
        Hash( viewHash, mConfiguration.mReflectionMaxBounces );
        Hash( viewHash, mConfiguration.mRayGiSamplesPerFrame );
        Hash( viewHash, mConfiguration.mRayGiMaxBounces );
        Hash( viewHash, environmentScale );
        Hash( viewHash, core::float3{ mViewEffects.mBackground } );
        Hash( viewHash, mViewEffects.mLens );
        Hash( viewHash, mFrameConstants.mShutterInverseViewProjection );
        Hash( viewHash, mFrameConstants.mShutter );

        if ( averages ) {
            Hash( viewHash, mFrameConstants.mUnlitLight );
        }

        // A denoiser with a memory gathers samples over frames: while the view moves, one per pixel is enough.
        const bool temporalDenoising{ mDenoiserSettings.HasMemory() };
        const bool moving{ viewHash != mAccumulationViewHash };

        if ( mConfiguration.mPathSampleBudget == PathSampleBudget::eFixed ) {
            mActivePathSamples = temporalDenoising && mDenoiserSettings.mAdaptiveSampling && moving ? 1u : mConfiguration.mPathSamplesPerFrame;
        }
        else if ( moving ) {
            // An automatic budget keeps a moving view responsive and climbs again once it holds still.
            mBudgetPathSamples = 1;
            mActivePathSamples = 1;
        }
        else {
            // Scaled by the frame time the budget leaves, once per new measurement: down at once, up by at
            // most kBudgetMaxGrowth a step, since the GPU's timing arrives a few frames late.
            static constexpr f64 kBudgetMaxGrowth{ 2.0 };

            if ( mMeasuredSubmission != mBudgetSubmission && mMeasuredFrameMilliseconds > 0.0 ) {
                mBudgetSubmission = mMeasuredSubmission;
                const auto current{ static_cast<f64>( mBudgetPathSamples ) };
                const auto scaled{ current * GetPathFrameBudget( mConfiguration.mPathSampleBudget ) / mMeasuredFrameMilliseconds };
                mBudgetPathSamples = glm::clamp( static_cast<u32>( std::floor( glm::min( scaled, current * kBudgetMaxGrowth ) ) ), 1u,
                    RayTracingConfiguration::kMaxPathSamplesPerFrame );
            }

            mActivePathSamples = mBudgetPathSamples;
        }

        if ( viewHash != mAccumulationViewHash ) {
            ResetAccumulation();
            mAccumulationViewHash = viewHash;
        }

        // The film's shift doesn't move the view: what was gathered stays.
        mFrameConstants.mInverseViewProjection = inverse * glm::inverse( mFilmShift );
        mFrameConstants.mCamera = core::float4{ camera.GetPosition(), camera.GetProjectionType() == scene::ProjectionType::eOrthographic ? 1.0f : 0.0f };

        // The view looks down its negative z axis.
        const auto viewRows{ glm::transpose( camera.GetViewMatrix() ) };
        mDenoiserData.mViewProjection = camera.GetViewProjection();
        mDenoiserData.mViewDepth = -viewRows[2];

        mIsPictureFinished = mTracePassUsesPathTracing && mTracePassWritesFrame && !mDenoiserSettings.HasMemory() &&
                             mStillPathSamples >= mConfiguration.mPathMaxSamples;

        mViewEffects.mBackground.w = environmentScale;

        mViewEffects.mControl.z = camera.GetNearPlane();
        mViewEffects.mControl.w = camera.GetFarPlane();
    }

}// namespace mikoto::renderer
