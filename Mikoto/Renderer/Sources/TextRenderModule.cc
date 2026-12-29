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

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/TextRenderModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterSimulationModule.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr const char *kGraphMacro{ "MKT_CANVAS_MATERIAL_GRAPH" };
    static constexpr const char *kInSceneMacro{ "MKT_CANVAS_IN_SCENE" };

    TextRenderModule::TextRenderModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto TextRenderModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto TextRenderModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto TextRenderModule::SetFilmShift( const float4x4 &shift ) -> void {
        mFilmShift = shift;
    }

    auto TextRenderModule::RegisterUpload( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.CreateBuffers( graph, "Text" );
        mRecordBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Text_Records" )
            .SetElementsSize( kMaxGraphTexts, sizeof( CanvasTextRecord ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        mWorldPipeline = graph.Create( CanvasStream::DescribePipeline( "Text_World", graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .AddMacro( kGraphMacro )
            .AddMacro( kInSceneMacro )
            .SetDepthTest( true )
            .SetDepthFormat( rhi::Format::eD32 ) );

        auto upload{ FGTask::Transfer( "Text_Upload", kPassGroup ) };
        mStream.DeclareUpload( upload );
        graph.AddTask( upload
            .CopyDestination( mRecordBuffer )
            .Executes( [this]( TransferContext &context, Blackboard & ) {
                Upload( context );
            } ) );
    }

    // How many quads it makes, and where, is only known once it is laid out ( Upload ).
    auto TextRenderModule::HasText() const -> bool {
        return mScene && mScene->HasAny<scene::TextComponent>();
    }

    auto TextRenderModule::RegisterWorldText( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        auto render{ FGTask::Raster( "Text_World", kPassGroup ) };
        mStream.DeclareReads( render );
        ReadAirLight( render, graph ).Reads( graph.GetData<CameraModuleInfo>().mCameraData );
        graph.AddTask( render
            .Reads( FGPipelineStage::eVertexShader, mRecordBuffer )
            .Reads( FGPipelineStage::ePixelShader, mRecordBuffer )
            .ColorAttachment( color )
            .DepthAttachment( depth, FGResourceAccess::eRead )
            .RunsWhen( [this] { return HasText(); } )
            .Executes( [this, color, depth]( RasterContext &context, Blackboard &blackboard ) {
                DrawWorldText( context, blackboard, color, depth );
            } ) );
    }

    auto TextRenderModule::RegisterTextBehindWater( FrameGraph &graph, const WaterSimulationModule &water ) -> void {
        MKT_BEGIN_PROFILER();

        const auto color{ graph.GetData<WaterSimulationModuleInfo>().mSceneColor };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        auto render{ FGTask::Raster( "Text_BehindWater", kPassGroup ) };
        mStream.DeclareReads( render );
        ReadAirLight( render, graph ).Reads( graph.GetData<CameraModuleInfo>().mCameraData );
        graph.AddTask( render
            .Reads( FGPipelineStage::eVertexShader, mRecordBuffer )
            .Reads( FGPipelineStage::ePixelShader, mRecordBuffer )
            .ColorAttachment( color )
            .DepthAttachment( depth, FGResourceAccess::eRead )
            .RunsWhen( [this, &water] { return HasText() && water.HasWater(); } )
            .Executes( [this, &water, color, depth]( RasterContext &context, Blackboard &blackboard ) {
                // From above, reflections would take the text for a part of what is behind it, since it has no depth.
                if ( !water.GetPlanes().empty() && water.IsCameraUnderwater() ) {
                    DrawWorldText( context, blackboard, color, depth );
                }
            } ) );
    }

    auto TextRenderModule::DrawWorldText( RasterContext &context, Blackboard &blackboard, FGTextureHandle color, FGTextureHandle depth ) const -> void {
        if ( mWorldQuads == 0 ) {
            return;
        }

        const auto [width, height]{ InferDimensions( mResolution ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
            .AddRenderTarget( color, rhi::kColorBlack, rhi::LoadOp::eLoad )
            .AddDepthTarget( depth, rhi::LoadOp::eLoad ) );
        Draw( context, mWorldPipeline, blackboard.Get<GeomShadingModuleInfo>().mDefaultSampler, 0, mWorldQuads, false,
            context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ) );
        context.EndRender();
    }

    auto TextRenderModule::RegisterScreenText( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        const auto pipeline{ graph.Create( CanvasStream::DescribePipeline( "Text_Screen", rhi::Format::eBGRA8_UNORM ).AddMacro( kGraphMacro ) ) };
        const auto color{ graph.GetData<PresentationPassData>().mColorImage };

        auto render{ FGTask::Raster( "Text_Screen", kPassGroup ) };
        mStream.DeclareReads( render );
        graph.AddTask( render
            .Reads( FGPipelineStage::eVertexShader, mRecordBuffer )
            .Reads( FGPipelineStage::ePixelShader, mRecordBuffer )
            .ColorAttachment( color )
            .RunsWhen( [this] { return HasText(); } )
            .Executes( [this, pipeline, color]( RasterContext &context, Blackboard &blackboard ) {
                const auto count{ mStream.GetCount() - mWorldQuads };

                if ( count == 0 ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
                    .AddRenderTarget( color, rhi::kColorBlack, rhi::LoadOp::eLoad ) );
                Draw( context, pipeline, blackboard.Get<GeomShadingModuleInfo>().mDefaultSampler, mWorldQuads, count, true );
                context.EndRender();
            } ) );
    }

    auto TextRenderModule::Draw( RasterContext &context, FGPipelineHandle pipeline, FGSamplerHandle sampler, u32 first, u32 count, bool isEncoded, u64 camera ) const -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };

        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( width ), static_cast<f32>( height ) ) ) );
        mStream.Draw( context, CanvasDraw{
            .mPipeline = pipeline,
            .mSampler = sampler,
            .mFirst = first,
            .mCount = count,
            .mTargetSize = { width, height },
            .mIsEncoded = isEncoded,
            .mTexts = context.GetAddress( mRecordBuffer ),
            .mCamera = camera,
        } );
    }

    auto TextRenderModule::Upload( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mStream.Begin();
        mGraphPayload.Begin();
        mRecords.clear();
        mTexts.Gather( mScene );

        for ( const auto &item: mTexts.GetTexts() ) {
            if ( item.mText->IsWorldText() ) {
                AddWorldText( context, item );
            }
        }

        mWorldQuads = mStream.GetCount();
        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto projection{ SceneTexts::GetScreenProjection( mCamera, { width, height } ) };

        // Cards first, so one never covers another text.
        for ( const bool isCard: { true, false } ) {
            for ( const auto &item: mTexts.GetTexts() ) {
                if ( !item.mText->IsWorldText() ) {
                    AddScreenText( context, item, projection, isCard );
                }
            }
        }

        // The graphs' programs follow the records in one buffer; their address is known only once it has its size.
        const auto recordBytes{ mRecords.size() * sizeof( CanvasTextRecord ) };
        const auto programs{ mGraphPayload.Prepare( context, mRecordBuffer, recordBytes ) };

        for ( auto &record: mRecords ) {
            if ( record.mGraph.mProgram != 0 ) {
                record.mGraph.mProgram += programs - 1;
            }
        }

        mGraphPayload.Upload( context, mRecordBuffer, recordBytes );

        if ( !mRecords.empty() ) {
            context.UploadArray( mRecordBuffer, 0, mRecords );
        }

        mStream.Upload( context );

        if ( mStream.IsTruncated() && !mHasReportedCapacity ) {
            MKT_CORE_LOGGER_WARN( "The scene's text needs more than {} quads; the rest is left out.", kMaxQuads );
        }

        mHasReportedCapacity = mStream.IsTruncated();
    }

    auto TextRenderModule::AddRecord( TransferContext &context, const scene::TextComponent &text, const float4x4 &clipToWorld ) -> u32 {
        const auto material{ text.GetMaterial() };

        if ( !material || mRecords.size() >= kMaxGraphTexts ) {
            return 0;
        }

        const auto graph{ mGraphPayload.Append( context, material->GetGraph()->GetProgram() ) };

        // Without a program every output is a constant, which GetRenderColor has already.
        if ( graph.mProgram == 0 && graph.mConstantMask == 0 && graph.mConnectedMask == 0 ) {
            return 0;
        }

        mRecords.push_back( { .mClipToWorld = clipToWorld, .mGraph = graph } );
        return static_cast<u32>( mRecords.size() );
    }

    auto TextRenderModule::AddWorldText( TransferContext &context, const SceneText &item ) -> void {
        const auto steady{ SceneTexts::GetViewProjection( item, mCamera ) };

        if ( !steady ) {
            return;
        }

        const auto viewProjection{ mFilmShift * *steady };
        auto text{ mTexts.PlaceInWorld( item, viewProjection, mStream.GetFreeCount() ) };
        text.mRecord = AddRecord( context, *item.mText, glm::inverse( viewProjection ) );
        mStream.AddText( context, text );
    }

    auto TextRenderModule::AddScreenText( TransferContext &context, const SceneText &item, const float4x4 &projection, bool isCard ) -> void {
        if ( isCard && !SceneTexts::HasCard( item ) ) {
            return;
        }

        auto text{ mTexts.PlaceOnScreen( item, projection, mStream.GetFreeCount() ) };

        if ( text.mLayout->mGlyphs.empty() ) {
            return;
        }

        if ( isCard ) {
            ( void )mStream.Add( SceneTexts::MakeCard( item, text ) );
            return;
        }

        text.mRecord = AddRecord( context, *item.mText, glm::inverse( projection ) );
        mStream.AddText( context, text );
    }
}// namespace mikoto::renderer
