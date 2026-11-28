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

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/SheenModule.hh>

namespace mikoto::renderer {

    auto SheenModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( graph.Exists<SheenModuleInfo>() ) {
            return;
        }

        constexpr core::u32 dimension{ 64 };
        constexpr core::u32 groupSize{ 8 };
        auto &info{ graph.GetOrCreate<SheenModuleInfo>() };
        info.mAlbedo = graph.Create( FGTextureDescription{}
            .SetName( "Sheen_DirectionalAlbedo" )
            .SetWidth( dimension )
            .SetHeight( dimension )
            .SetFormat( rhi::Format::eRG32_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Sheen_AlbedoPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "SheenAlbedo_Comp.slang", FGStageType::eCompute ) );

        graph.RegisterPass<SheenModuleInfo>(
            "Sheen_IntegrateAlbedo",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, SheenModuleInfo &data ) {
                builder.UseResource( data.mAlbedo, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            []( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<SheenModuleInfo>() };
                struct Parameters {
                    core::u32 mOutput{};
                } parameters{
                    .mOutput = context.PushUAV( data.mAlbedo ),
                };
                context.BindPipeline( data.mPipeline );
                context.PushConstants( parameters );
                context.Dispatch( dimension / groupSize, dimension / groupSize, 1 );
            } );

        // GPU execution happens once and all consumers declare a graph read.
        // Avoid evaluating hemisphere integrals per light or every material edit.
        graph.SetExecutionPolicy( "Sheen_IntegrateAlbedo", FGExecutionPolicy::eOnce );
    }
}// namespace mikoto::renderer
