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

// Rays for the live volume of light around the camera ( AmbientLightModule, AmbientVolume_Comp ).

#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;

    static constexpr u32 kAmbientGroupSize{ 4 };

    auto RayTracingModule::SetAmbientVolumeEnabled( const bool enabled ) -> void {
        mTracePassFillsAmbientVolume = enabled;
    }

    auto RayTracingModule::RegisterAmbientVolumePass( FrameGraph &graph, const bool atmosphere ) -> void {
        FGPipelineDescription pipeline{};
        pipeline.SetName( "AmbientVolume_Pipeline" )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( "AmbientVolume_Comp.slang", FGStageType::eCompute );
        AddFeatureMacro( pipeline );
        mAmbientVolumePipeline = graph.Create( pipeline );

        const auto stage{ FGPipelineStage::eComputeShader };
        const auto &info{ graph.GetData<AmbientLightInfo>() };
        auto task{ FGTask::Compute( "AmbientLight_Trace", AmbientLightModule::kPassGroup ) };
        DeclareSceneReads( task, stage, graph, atmosphere, false );
        DeclareRadianceCacheBuffers( task, stage, false );
        task.Reads( info.mFrame );

        for ( const auto texture: info.mTextures ) {
            task.Writes( texture );
        }

        graph.AddTask( task.Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
            auto &module{ *blackboard.Get<AmbientLightInfo>().mModule };

            if ( !IsTracing() || !module.HasUpdate() ) {
                return;
            }

            constexpr u32 kGroups{ kAmbientCells / kAmbientGroupSize };
            context.Bind( mAmbientVolumePipeline );
            context.SetParameters( context.GetAddress( mFrameConstantsBuffer ) );
            context.Dispatch( kGroups, kGroups, kGroups );
            module.FinishUpdate();
        } ) );
    }
}// namespace mikoto::renderer
