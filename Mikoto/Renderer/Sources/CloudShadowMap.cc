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

#include <Renderer/Clouds/CloudShadowMap.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>

namespace mikoto::renderer {

    using namespace core;
    using namespace rhi;

    // A sun turning more than about 0.8 degrees redraws every cascade.
    static constexpr f32 kShadowSunCosine{ 0.9999f };
    static constexpr u32 kAllCascades{ ( 1u << kCloudShadowCascades ) - 1u };
    static constexpr u32 kImageGroupSide{ 8 };

    auto CloudsModule::PrepareShadowMap() -> void {
        bool casts{};

        for ( const auto &cloud: mClouds ) {
            casts |= ( cloud.mRecord.mFlags & kCloudCastsShadows ) != 0;
        }

        // A path-traced view without grass registers no lighting passes: nothing writes the map.
        if ( !mLightingRegistered || !mSettings.mCastSurfaceShadows || !casts ) {
            mFrame.mShadow.mEnabled = 0;
            mShadowUpdates = 0;
            mShadowReset = true;

            return;
        }

        const float3 toSun{ glm::normalize( float3{ mFrame.mSunDirection } ) };
        mShadowReset |= glm::dot( toSun, mShadowSun ) < kShadowSunCosine || mResetLighting;
        mShadowSun = toSun;

        // Keep the texture IDs written by the upload; rebuild the basis and the cascades.
        auto record{ BuildCloudShadowBasis( toSun ) };
        record.mOpticalDepth = mFrame.mShadow.mOpticalDepth;
        record.mDepth = mFrame.mShadow.mDepth;
        record.mSampler = mFrame.mShadow.mSampler;
        record.mEnabled = 1;

        const float3 camera{ mFrame.mCamera };
        u32 updates{ mShadowReset ? kAllCascades : 0u };

        for ( u32 cascade{}; cascade < kCloudShadowCascades; ++cascade ) {
            const f32 halfExtent{ GetCloudShadowHalfExtent( mSettings.mShadowMapRange, cascade ) };

            // Distance in the sun's plane only: moving along the sun changes nothing in the map.
            const float3 offset{ camera - mShadowCenters[cascade] };
            const float3 planar{ offset - toSun * glm::dot( offset, toSun ) };

            if ( mShadowReset || glm::length( planar ) > halfExtent * kCloudShadowRecentre ) {
                mShadowCenters[cascade] = SnapCloudShadowCenter( record, camera, halfExtent, mSettings.mShadowMapResolution );
                updates |= 1u << cascade;
            }

            record.mCascades[cascade] = float4{ mShadowCenters[cascade], halfExtent };
        }

        // One more cascade per frame, in turn, keeps drifting clouds' shadows current.
        updates |= 1u << mShadowCascade;
        mShadowCascade = ( mShadowCascade + 1 ) % kCloudShadowCascades;

        mFrame.mShadow = record;
        mShadowUpdates = updates;
        mShadowReset = false;
    }

    // Matches CloudsParameters in Clouds_Common.slang.
    struct CloudShadowParameters {
        SPointer mFrame{};
        SPointer mCamera{};
        u32 mOutput{};
        u32 mMetadata{};
        u32 mInput{};
        u32 mInputMetadata{};
        u32 mHistory{};
        u32 mHistoryMetadata{};
        u32 mDepth{};
        u32 mVolume{};// The cascade to write.
    };

    auto CloudsModule::RegisterShadowMap( FrameGraph &graph ) -> void {
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Clouds_ShadowMapPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "CloudsShadowMap_Comp.slang", FGStageType::eCompute ) ) };

        const auto &clouds{ graph.GetData<CloudsModuleInfo>() };
        auto task{ FGTask::Compute( "Pass_Clouds_ShadowMap" ) };

        for ( const auto handle: { clouds.mFrame, clouds.mModels, clouds.mInteractions, clouds.mHullPlanes, clouds.mPaths, clouds.mDistanceFields } ) {
            task.Reads( handle );
        }

        for ( const auto handle: { clouds.mDetailNoise, clouds.mShapeNoise, clouds.mWeatherMap } ) {
            task.Reads( handle );
        }

        for ( const auto &volume: clouds.mVolumes ) {
            task.Reads( volume.mField );
        }

        // Cascades not written this frame keep their contents.
        graph.AddTask( task.Writes( clouds.mShadowOpticalDepth )
            .Writes( clouds.mShadowDepth )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard &b ) {
                if ( mFrame.mShadow.mEnabled == 0 || mShadowUpdates == 0 ) {
                    return;
                }

                const auto &clouds{ b.Get<CloudsModuleInfo>() };
                const u32 side{ glm::max( mSettings.mShadowMapResolution, 1u ) };
                const u32 groups{ ( side + kImageGroupSide - 1 ) / kImageGroupSide };
                CloudShadowParameters parameters{
                    .mFrame = ctx.GetAddress( clouds.mFrame ),
                    .mOutput = ctx.GetUAV( clouds.mShadowOpticalDepth ),
                    .mMetadata = ctx.GetUAV( clouds.mShadowDepth ),
                };

                ctx.Bind( pipeline );

                for ( u32 cascade{}; cascade < kCloudShadowCascades; ++cascade ) {
                    if ( ( mShadowUpdates & ( 1u << cascade ) ) == 0 ) {
                        continue;
                    }

                    parameters.mVolume = cascade;
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( groups, groups, 1 );
                }
            } ) );
    }

}// namespace mikoto::renderer
