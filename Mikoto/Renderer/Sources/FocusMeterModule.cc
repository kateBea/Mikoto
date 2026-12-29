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

#include <Renderer/ForwardRenderer/Passes/FocusMeterModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    // FocusMeter_Comp writes this where the point is on the sky.
    static constexpr f32 kNoDistance{ 0.0f };

    auto FocusMeterModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto FocusMeterModule::IsActive() const -> bool {
        if ( !mCamera || mCamera->IsOrthographic() ) {
            return false;
        }

        const auto &settings{ mCamera->GetDepthOfFieldSettings() };
        return settings.mEnabled && settings.mFocus.mMode == scene::CameraFocusMode::eScreen;
    }

    auto FocusMeterModule::RegisterPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<FocusMeterModuleInfo>() };

        info.mDistance = graph.Create( FGBufferDescription{}
            .SetName( "FocusMeter_Distance" )
            .SetSizeBytes( sizeof( f32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        info.mReadback = graph.Create( FGBufferDescription{}
            .SetName( "FocusMeter_Readback" )
            .SetSizeBytes( sizeof( f32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "FocusMeter_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "FocusMeter_Comp.slang", FGStageType::eCompute ) ) };

        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        graph.AddTask( FGTask::Compute( "FocusMeter", kPassGroup )
            .Reads( depth )
            .Writes( info.mDistance )
            .RunsWhen( [this] { return IsActive(); } )
            .Executes( [this, pipeline, depth]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &focus{ mCamera->GetDepthOfFieldSettings().mFocus };

                // Matches Parameters in FocusMeter_Comp.slang.
                struct Parameters {
                    u64 mOutput{};
                    float2 mPoint{};
                    f32 mRadius{};
                    f32 mNearPlane{};
                    f32 mFarPlane{};
                    u32 mDepth{};
                };

                context.Bind( pipeline );
                context.SetParameters( Parameters{
                    .mOutput = context.GetAddress( blackboard.Get<FocusMeterModuleInfo>().mDistance ),
                    .mPoint = focus.mScreenPoint,
                    .mRadius = focus.mScreenRadius,
                    .mNearPlane = mCamera->GetNearPlane(),
                    .mFarPlane = mCamera->GetFarPlane(),
                    .mDepth = context.GetSRV( depth ),
                } );
                context.Dispatch( 1, 1, 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( "FocusMeter_Copy", kPassGroup )
            .CopySource( info.mDistance )
            .CopyDestination( info.mReadback )
            .KeepAlive()
            .RunsWhen( [this] { return IsActive(); } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &meter{ blackboard.Get<FocusMeterModuleInfo>() };
                context.CopyBuffer( meter.mDistance, meter.mReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResourceManager &manager ) {
            auto &meter{ blackboard.Get<FocusMeterModuleInfo>() };
            const auto *distance{ static_cast<const f32 *>( manager.GetBufferMappedAddress( meter.mReadback ) ) };
            meter.mMeasured.reset();

            if ( distance && IsActive() && *distance > kNoDistance ) {
                meter.mMeasured = *distance;
            }
        }, true );
    }

    auto FocusMeterModule::GetDistance( const FrameGraph &graph ) const -> eastl::optional<f32> {
        const auto *info{ graph.TryGetData<FocusMeterModuleInfo>() };
        return info && IsActive() ? info->mMeasured : eastl::nullopt;
    }
}
