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

#include <bit>

#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Assets/AssetTexture.hh>

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TextureRequestModule.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr u32 kClusterWords{ kVirtualMaxWorldGroups / 32 };

    // The power of two of the largest size.
    static constexpr u32 kLargestPower{ std::countr_zero( asset::Texture::kWholeSize ) };

    // Threads per group of TextureRequestTake_Comp and, along each side, of TextureRequest_Comp.
    static constexpr u32 kTakeGroupSize{ 64 };
    static constexpr u32 kRequestGroupSize{ 8 };

    // One pixel of a block this wide and high asks per frame, another one each time ( TextureRequest_Helpers ).
    static constexpr u32 kPixelBlock{ 4 };

    // The visibility buffer holds only what is solid; glass gets what suits most of it.
    static constexpr u32 kTransparentSize{ 1024 };

    auto TextureRequests::CreateResources( FrameGraph &graph, const eastl::string_view name, eastl::string_view group, const bool hasClusters ) -> void {
        mName.assign( name.data(), name.size() );
        mPassGroup.assign( group.data(), group.size() );
        mCount = kMaximumMaterials + ( hasClusters ? kClusterWords : 0u );
        const auto bytes{ usize{ mCount } * sizeof( u32 ) };
        mIsFirst = true;

        mRequests = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_TextureRequests", mName ) )
            .SetSizeBytes( bytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mTaken = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_TextureRequestsTaken", mName ) )
            .SetSizeBytes( bytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mReadback = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_TextureRequestsReadback", mName ) )
            .SetSizeBytes( bytes )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );
        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( string::Format( "{}_TextureRequestTakePipeline", mName ) )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TextureRequestTake_Comp.slang", FGStageType::eCompute ) );
    }

    auto TextureRequests::RegisterReadback( FrameGraph &graph ) -> void {
        graph.AddTask( FGTask::Compute( string::Format( "{}_TakeTextureRequests", mName ), mPassGroup )
            .Writes( mRequests )
            .Writes( mTaken )
            .Executes( [this]( ComputeContext &context, Blackboard & ) {
                // Matches Parameters in TextureRequestTake_Comp.slang.
                struct Parameters {
                    u64 mRequests{};
                    u64 mTaken{};
                    u32 mCount{};
                };

                context.Bind( mPipeline );
                context.SetParameters( Parameters{
                    .mRequests = context.GetAddress( mRequests ),
                    .mTaken = context.GetAddress( mTaken ),
                    .mCount = mCount,
                } );
                context.Dispatch( ( mCount + kTakeGroupSize - 1 ) / kTakeGroupSize, 1, 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( string::Format( "{}_CopyTextureRequests", mName ), mPassGroup )
            .CopySource( mTaken )
            .CopyDestination( mReadback )
            .KeepAlive()
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                context.CopyBuffer( mTaken, mReadback );
            } ) );

        graph.RegisterReadback( [this]( Blackboard &, const FGResourceManager &manager ) {
            const auto *steps{ static_cast<const u32 *>( manager.GetBufferMappedAddress( mReadback ) ) };

            if ( !steps ) {
                return;
            }

            if ( mIsFirst ) {
                mIsFirst = false;
                return;
            }

            mSteps.assign( steps, steps + kMaximumMaterials );
            mClusterGroups.assign( steps + kMaximumMaterials, steps + mCount );
        }, true );
    }

    auto TextureRequests::GetBuffer() const -> FGBufferHandle {
        return mRequests;
    }

    auto TextureRequests::GetSize( const u32 material ) const -> u32 {
        if ( material >= kMaximumMaterials ) {
            return asset::Texture::kWholeSize;
        }

        // Shaders write the size's power of two plus one.
        const auto step{ material < mSteps.size() ? mSteps[material] : 0u };
        return step == 0 ? 0u : 1u << eastl::min( step - 1, kLargestPower );
    }

    auto TextureRequests::GetClusterGroups() const -> eastl::span<const u32> {
        return mClusterGroups;
    }

    auto TextureRequestModule::SetWorld( const GeometryWorld *world ) -> void {
        mWorld = world;
    }

    auto TextureRequestModule::RegisterPasses( FrameGraph &graph, const uint2 size ) -> void {
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        mIsMeasured = prepass.mVisibilityBufferEnabled;

        if ( !mIsMeasured ) {
            return;
        }

        mRequests.CreateResources( graph, "View", kPassGroup );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "TextureRequest_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "TextureRequest_Comp.slang", FGStageType::eCompute ) ) };

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        auto task{ FGTask::Compute( "TextureRequest", kPassGroup ) };

        task.Reads( prepass.mVisibilityTarget )
            .Reads( prepass.mPrepassDepthTarget )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( scene.mIndexBuffer )
            .Writes( mRequests.GetBuffer() );
        UseGeometryScene( task, scene, FGPipelineStage::eComputeShader );

        graph.AddTask( task.Executes( [this, pipeline, size]( ComputeContext &context, Blackboard &blackboard ) {
            const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
            const auto &scene{ blackboard.Get<GeometrySceneInfo>() };

            // Matches Parameters in TextureRequest_Comp.slang.
            struct Parameters {
                u64 mScene{};
                u64 mCamera{};
                u64 mMaterials{};
                u64 mRequests{};
                u32 mVisibility{};
                u32 mDepth{};
                u32 mFrame{};
            };

            context.Bind( pipeline );
            context.SetParameters( Parameters{
                .mScene = context.GetAddress( scene.mSceneBuffer ),
                .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                .mRequests = context.GetAddress( mRequests.GetBuffer() ),
                .mVisibility = context.GetSRV( prepass.mVisibilityTarget ),
                .mDepth = context.GetSRV( prepass.mPrepassDepthTarget ),
                .mFrame = mFrame,
            } );

            constexpr u32 kGroupPixels{ kPixelBlock * kRequestGroupSize };
            context.Dispatch( ( size.x + kGroupPixels - 1 ) / kGroupPixels, ( size.y + kGroupPixels - 1 ) / kGroupPixels, 1 );
        } ) );

        mRequests.RegisterReadback( graph );
    }

    auto TextureRequestModule::Update() -> void {
        MKT_BEGIN_PROFILER();
        ++mFrame;

        if ( !mWorld ) {
            return;
        }

        for ( u32 slot{}; slot < mWorld->mMaterials.size(); ++slot ) {
            const auto &state{ mWorld->mMaterials[slot] };

            if ( !state.mSource || !state.mSurface ) {
                continue;
            }

            auto size{ mIsMeasured ? mRequests.GetSize( slot ) : asset::Texture::kWholeSize };

            if ( state.mClass == static_cast<u32>( GeometryClass::eBlend ) ) {
                size = eastl::max( size, kTransparentSize );
            }
            else if ( state.mDisplacement ) {
                size = asset::Texture::kWholeSize;
            }

            if ( size > 0 ) {
                const_cast<material::SurfaceMaterial *>( state.mSurface )->RequestTextures( size );
            }
        }
    }
}
