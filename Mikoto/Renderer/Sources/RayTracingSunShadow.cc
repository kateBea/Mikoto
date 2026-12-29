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


// Rays to the suns, for what of them every pixel sees ( SunShadowModule, SunShadowRays_Comp ).

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/ForwardRenderer/Passes/SunShadowModule.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kSunShadowGroupSize{ 8 };

    // Raster views always have the tables of the air.
    static constexpr bool kHasAtmosphere{ true };

    auto RayTracingModule::GetShadowSamples() const -> u32 {
        return glm::max( mConfiguration.mShadowSamplesPerFrame, 1u );
    }

    auto RayTracingModule::RegisterSunShadowPass( FrameGraph &graph, const SunShadowInfo &info, const uint2 size, eastl::function<bool()> condition ) -> void {
        mSunShadowFrame = info.mRayFrame;
        FGPipelineDescription pipeline{};
        pipeline.SetName( "SunShadow_RaysPipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "SunShadowRays_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mSunShadowPipeline = graph.Create( pipeline );

        auto task{ FGTask::Compute( "SunShadow_Rays", SunShadowModule::kPassGroup ) };
        DeclareSceneReads( task, FGPipelineStage::eComputeShader, graph, kHasAtmosphere, false );
        task.Reads( info.mRayFrame )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .Reads( graph.GetData<PrepassModuleInfo>().mGBufferDistanceTarget );

        for ( const auto &sun: info.mSuns ) {
            task.Writes( sun.mVisibility );
        }

        graph.AddTask( task.RunsWhen( eastl::move( condition ) )
            .Executes( [this, size]( ComputeContext &context, Blackboard & ) {
                if ( !IsTracing() ) {
                    return;
                }

                context.Bind( mSunShadowPipeline );
                context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
                context.Dispatch( ( size.x + kSunShadowGroupSize - 1 ) / kSunShadowGroupSize, ( size.y + kSunShadowGroupSize - 1 ) / kSunShadowGroupSize, 1 );
            } ) );
    }
}// namespace mikoto::renderer
