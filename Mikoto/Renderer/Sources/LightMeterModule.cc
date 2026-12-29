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

#include <EASTL/algorithm.h>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/LightUnits.hh>
#include <Renderer/ForwardRenderer/Passes/LightMeterModule.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // Matches LightMeter_Comp.slang.
    static constexpr u32 kGroupSize{ 8 };
    static constexpr u32 kPixelStride{ 4 };
    static constexpr u32 kInvalidImage{ ~u32{} };

    /** What the shader writes. */
    struct MeterResult {
        f32 mNits{};
        f32 mLux{};
        eastl::array<u32, kLightMeterBins> mHistogram{};
    };

    static constexpr f32 kPointRadius{ 0.006f };

    auto LightMeterModule::SetPoint( const eastl::optional<float2> point ) -> void {
        mPoint = point;
    }

    auto LightMeterModule::SetExposure( const f32 exposure ) -> void {
        mExposure = exposure;
    }

    auto LightMeterModule::RegisterPasses( FrameGraph &graph, const uint2 &size, const FGTextureHandle picture, const FGTextureHandle baseColor ) -> void {
        auto &info{ graph.GetOrCreate<LightMeterModuleInfo>() };

        info.mCounts = graph.Create( FGBufferDescription{}
            .SetName( "LightMeter_Counts" )
            .SetSizeBytes( sizeof( MeterResult ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        info.mReadback = graph.Create( FGBufferDescription{}
            .SetName( "LightMeter_Readback" )
            .SetSizeBytes( sizeof( MeterResult ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "LightMeter_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "LightMeter_Comp.slang", FGStageType::eCompute ) ) };

        // The point's pass clears the counts, so it comes first.
        static constexpr cstr kStages[]{ "LightMeter_Point", "LightMeter_Histogram" };

        for ( u32 stage{}; stage < std::size( kStages ); ++stage ) {
            auto task{ FGTask::Compute( kStages[stage], kPassGroup ) };
            task.Reads( picture ).Writes( info.mCounts );

            if ( baseColor.mHandle ) {
                task.Reads( baseColor );
            }

            graph.AddTask( task
                .RunsWhen( [this] { return mPoint.has_value(); } )
                .Executes( [this, stage, pipeline, size, picture, baseColor]( ComputeContext &context, Blackboard &blackboard ) {
                    struct Parameters {
                        u64 mOutput{};
                        float2 mPoint{};
                        f32 mRadius{};
                        f32 mToNits{};
                        u32 mSource{};
                        u32 mBaseColor{};
                        u32 mStage{};
                    };

                    context.Bind( pipeline );
                    context.SetParameters( Parameters{
                        .mOutput = context.GetAddress( blackboard.Get<LightMeterModuleInfo>().mCounts ),
                        .mPoint = *mPoint,
                        .mRadius = kPointRadius,
                        .mToNits = 1.0f / kPhotometricScale,
                        .mSource = context.GetSRV( picture ),
                        .mBaseColor = baseColor.mHandle ? context.GetSRV( baseColor ) : kInvalidImage,
                        .mStage = stage,
                    } );

                    if ( stage == 0 ) {
                        context.Dispatch( 1, 1, 1 );
                        return;
                    }

                    static constexpr u32 kGroupPixels{ kGroupSize * kPixelStride };
                    const auto groups{ ( size + kGroupPixels - 1u ) / kGroupPixels };
                    context.Dispatch( groups.x, groups.y, 1 );
                } ) );
        }

        graph.AddTask( FGTask::Transfer( "LightMeter_Copy", kPassGroup )
            .CopySource( info.mCounts )
            .CopyDestination( info.mReadback )
            .KeepAlive()
            .RunsWhen( [this] { return mPoint.has_value(); } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &meter{ blackboard.Get<LightMeterModuleInfo>() };
                context.CopyBuffer( meter.mCounts, meter.mReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResourceManager &manager ) {
            auto &meter{ blackboard.Get<LightMeterModuleInfo>() };
            const auto *result{ static_cast<const MeterResult *>( manager.GetBufferMappedAddress( meter.mReadback ) ) };
            meter.mReading.reset();

            if ( result && mPoint ) {
                meter.mReading = LightMeterReading{
                    .mNits = result->mNits,
                    .mLux = result->mLux,
                    .mExposure = mExposure,
                    .mHistogram = result->mHistogram,
                };
            }
        }, true );
    }

    auto LightMeterModule::GetReading( const FrameGraph &graph ) const -> eastl::optional<LightMeterReading> {
        const auto *info{ graph.TryGetData<LightMeterModuleInfo>() };
        return info && mPoint ? info->mReading : eastl::nullopt;
    }
}
