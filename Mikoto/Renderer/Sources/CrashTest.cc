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

#include <atomic>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/ViewFeature.hh>
#include <Renderer/Passes/CrashTest.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr cstr kPassName{ "CrashTest" };

    static std::atomic<CrashTest> gRequestedTest{ CrashTest::eNone };

    struct CrashTestInfo {
        FGPipelineHandle mPipeline{};
        FGBufferHandle mFlag{};
    };

    class CrashTestFeature final : public IViewFeature {
    public:
        auto PrepareFrame( FrameGraph& graph ) -> void override {
            const bool requested{ gRequestedTest.load() != CrashTest::eNone };

            if ( !requested || mEnabled || !graph.IsPassPresent( kPassName ) ) {
                return;
            }

            graph.EnablePass( kPassName );
            mEnabled = true;
        }

        auto RegisterPasses( FrameGraph& graph, ViewFeatureStage stage, u32 ) -> void override {
            MKT_BEGIN_PROFILER();

            if ( stage != ViewFeatureStage::eSimulation ) {
                return;
            }

            auto& info{ graph.GetOrCreate<CrashTestInfo>() };

            info.mPipeline = graph.Create( FGPipelineDescription{}
                .SetName( "CrashTest_Pipeline" )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( "CrashTest_Comp.slang", FGStageType::eCompute ) );

            info.mFlag = graph.Create( FGBufferDescription{}
                .SetName( "CrashTest_Flag" )
                .SetSizeBytes( sizeof( u32 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );

            graph.AddTask( FGTask::Compute( kPassName )
                .Writes( info.mFlag )
                .KeepAlive()
                .Executes( []( ComputeContext& context, Blackboard& blackboard ) {
                    const auto& data{ blackboard.Get<CrashTestInfo>() };

                    // Mirrors CrashTest_Comp.slang's Parameters.
                    struct Parameters {
                        u64 mFlag{};
                        u32 mTest{};
                        u32 mPadding{};
                    };

                    context.Bind( data.mPipeline );
                    context.SetParameters( Parameters{ .mFlag = context.GetAddress( data.mFlag ), .mTest = static_cast<u32>( gRequestedTest.load() ) } );
                    context.Dispatch( 1, 1, 1 );
                } ) );

            graph.DisablePass( kPassName );
            mEnabled = false;
        }

    private:
        bool mEnabled{};
    };

    auto RequestCrashTest( CrashTest test ) -> void {
        MKT_CORE_LOGGER_WARN( "GPU crash test {} requested: the device will be lost.", static_cast<u32>( test ) );
        gRequestedTest = test;
    }

    auto RegisterCrashTests() -> void {
        ViewFeatureRegistry::Register( kPassName, []( rhi::RenderResolution ) -> eastl::unique_ptr<IViewFeature> {
            return eastl::make_unique<CrashTestFeature>();
        } );
    }
}// namespace mikoto::renderer
