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
#include <Renderer/ForwardRenderer/Passes/SpectrumModule.hh>

namespace mikoto::renderer {

    static constexpr core::cstr kSpectrumTablePass{ "Spectrum_BuildRgbToSpectrumTable" };

    // RgbToSpectrumTable_Comp's group size: one thread per table column ( x, y ), one group layer per table.
    static constexpr core::u32 kSpectrumTableGroupSize{ 8 };

    auto SpectrumModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        if ( graph.Exists<SpectrumModuleInfo>() ) {
            return;
        }

        auto &info{ graph.GetOrCreate<SpectrumModuleInfo>() };
        info.mTable = graph.Create( FGBufferDescription{}
            .SetName( "Spectrum_RgbToSpectrumTable" )
            .SetSizeBytes( kRgbToSpectrumTableBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );
        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Spectrum_RgbToSpectrumPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "RgbToSpectrumTable_Comp.slang", FGStageType::eCompute ) );

        graph.AddTask( FGTask::Compute( kSpectrumTablePass, kPassGroup )
            .Writes( info.mTable )
            .Executes( []( ComputeContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<SpectrumModuleInfo>() };
                struct Parameters {
                    core::u64 mTable{};
                } parameters{
                    .mTable = context.GetAddress( data.mTable ),
                };
                context.Bind( data.mPipeline );
                context.SetParameters( parameters );
                context.Dispatch( kRgbToSpectrumResolution / kSpectrumTableGroupSize,
                    kRgbToSpectrumResolution / kSpectrumTableGroupSize, kRgbToSpectrumTables );
            } ) );

        // The table is constant: every consumer declares a read of the one result.
        graph.SetExecutionPolicy( kSpectrumTablePass, FGExecutionPolicy::eOnce );
    }
}// namespace mikoto::renderer
