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

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/ForwardRenderer/Passes/GameUiTableBinder.hh>

namespace mikoto::renderer {

    using namespace core;

    // Mirrored by GameUiParameters in base/GameUi_Helpers.slang.
    struct GameUiDrawParameters {
        SPointer mVertices{};
        SPointer mIndices{};
        SPointer mDraws{};
        SPointer mGradients{};
        u32 mDraw{};
        u32 mSampler{};
        u32 mClipMask{};
        u32 mPadding{};
    };

    auto GameUiTableBinder::CreateBuffers( FrameGraph &graph ) -> void {
        CreateGeometryBuffers( graph, rhi::BufferUsageFlagsBits::Structured, rhi::BufferUsageFlagsBits::Structured );

        const auto create{ [&graph]( const eastl::string_view name, const usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetHeapType( rhi::HeapType::eDeviceLocal )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        } };

        mDraws = create( "GameUi_Draws", kMaxDraws * sizeof( GameUiDrawRecord ) );
        mGradients = create( "GameUi_Gradients", kMaxGradients * sizeof( ui::UiGradient ) );
        mFilters = create( "GameUi_Filters", kMaxFilters * sizeof( ui::UiFilter ) );
    }

    auto GameUiTableBinder::DeclareUpload( FGTask &task ) const -> void {
        task.CopyDestination( mVertices )
            .CopyDestination( mIndices )
            .CopyDestination( mDraws )
            .CopyDestination( mGradients )
            .CopyDestination( mFilters );
    }

    auto GameUiTableBinder::DeclareReads( FGTask &task ) const -> void {
        task.Reads( FGPipelineStage::eVertexShader, mVertices )
            .Reads( FGPipelineStage::eVertexShader, mIndices )
            .Reads( mDraws )
            .Reads( mGradients )
            .Reads( mFilters );
    }

    auto GameUiTableBinder::Describe( FGPipelineDescription &description, const ShaderKind kind ) const -> void {
        const bool isFilter{ kind == ShaderKind::eFilter };
        const auto *pixel{ isFilter ? "GameUiFilter_Frag.slang" : kind == ShaderKind::eClipShape ? "GameUi_ClipMask_Frag.slang" : "GameUi_Frag.slang" };
        description.PushShader( isFilter ? "GameUiFilter_Vert.slang" : "GameUi_Vert.slang", FGStageType::eVertex ).PushShader( pixel, FGStageType::ePixel );
    }

    auto GameUiTableBinder::Upload( TransferContext &context, const GameUiFrame &frame ) -> void {
        mFrame = &frame;
        UploadGeometry( context, frame );

        eastl::vector<u32> descriptors{};
        descriptors.reserve( frame.mTextures.size() );

        for ( const auto &texture: frame.mTextures ) {
            descriptors.push_back( context.GetExternalSRV( texture ) );
        }

        mRecords = frame.mRecords;

        for ( auto &record: mRecords ) {
            record.mTexture = record.mTexture == GameUiDrawRecord::kNone ? GameUiDrawRecord::kNone : descriptors[record.mTexture];
        }

        context.UploadArray( mDraws, 0, mRecords );
        context.UploadArray( mGradients, 0, frame.mGradients );
        context.UploadArray( mFilters, 0, frame.mFilters );
    }

    auto GameUiTableBinder::DrawTriangles( RasterContext &context, const GameUiPipeline pipeline, const u32 record, const FGTextureHandle clipMask ) -> void {
        context.Bind( GetPipeline( pipeline ) );
        context.SetParameters( GameUiDrawParameters{
            .mVertices = context.GetAddress( mVertices ),
            .mIndices = context.GetAddress( mIndices ),
            .mDraws = context.GetAddress( mDraws ),
            .mGradients = context.GetAddress( mGradients ),
            .mDraw = record,
            .mSampler = context.GetSampler( mSampler ),
            .mClipMask = clipMask.mHandle ? context.GetSRV( clipMask ) : 0u,
        } );
        context.Draw( mFrame->mRecords[record].mIndexCount );
    }

    auto GameUiTableBinder::DrawFilter( RasterContext &context, const GameUiPipeline pipeline, GameUiFilterParameters parameters, const FGTextureHandle source,
        const FGTextureHandle second ) -> void {
        parameters.mFilters = context.GetAddress( mFilters );
        parameters.mSource = context.GetSRV( source );
        parameters.mSecond = second.mHandle ? context.GetSRV( second ) : 0u;
        parameters.mSampler = context.GetSampler( mSampler );

        context.Bind( GetPipeline( pipeline ) );
        context.SetParameters( parameters );
        context.Draw( kGameUiFilterVertices );
    }
}// namespace mikoto::renderer
