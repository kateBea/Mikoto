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

#include <Scene/Component.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityTextModule.hh>

namespace mikoto::renderer {

    auto CompatibilityTextModule::Register( FrameGraph &graph, const CompatibilityTargets & ) -> void {
        MKT_BEGIN_PROFILER();

        mWorldPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.WorldText", kCompatibilitySceneFormat )
                .SetDepthTest( true )
                .SetDepthFormat( kCompatibilityDepthFormat ) );
        mScreenPipelines = FixedCanvasStream::CreatePipelines( graph,
            FixedCanvasStream::DescribePipeline( "Compatibility.ScreenText", kCompatibilityOutputFormat ) );
        mStream.Register( graph, "Compatibility.Text", kPassGroup );
    }

    auto CompatibilityTextModule::RegisterScreenText( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void {
        auto task{ FGTask::Raster( kScreenPass, kPassGroup ) };
        DeclareReads( task );

        graph.AddTask( task
            .Reads( targets.mFallback )
            .ColorAttachment( display )
            .Executes( [this, &targets, display]( RasterContext &context ) {
                ContinueCompatibilityTarget( context, display, {}, targets.mSize );
                mStream.Draw( context, MakeCompatibilityCanvasDraw( targets, mScreen, mScreenPipelines ) );
                context.EndRender();
            } ) );
    }

    auto CompatibilityTextModule::DeclareReads( FGTask &task ) const -> void {
        mStream.DeclareReads( task );
    }

    auto CompatibilityTextModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, rhi::Extent2D size ) -> void {
        MKT_BEGIN_PROFILER();

        mStream.Begin();
        mTexts.Gather( world );

        for ( const auto &item: mTexts.GetTexts() ) {
            const auto viewProjection{ item.mText->IsWorldText() ? SceneTexts::GetViewProjection( item, camera ) : eastl::nullopt };

            if ( viewProjection ) {
                mStream.AddText( mTexts.PlaceInWorld( item, *viewProjection, mStream.GetFreeCount() ) );
            }
        }

        mWorld = mStream.TakePart();
        AddScreenTexts( camera, size );
        mScreen = mStream.TakePart();
        mStream.Prepare( graph );
        SetPassEnabled( graph, kScreenPass, mScreen.mBatchCount != 0 );
    }

    auto CompatibilityTextModule::AddScreenTexts( const scene::Camera *camera, rhi::Extent2D size ) -> void {
        const auto projection{ SceneTexts::GetScreenProjection( camera, { size.mWidth, size.mHeight } ) };

        // Cards first, so one never covers another text.
        for ( const bool isCard: { true, false } ) {
            for ( const auto &item: mTexts.GetTexts() ) {
                if ( item.mText->IsWorldText() || ( isCard && !SceneTexts::HasCard( item ) ) ) {
                    continue;
                }

                const auto text{ mTexts.PlaceOnScreen( item, projection, mStream.GetFreeCount() ) };

                if ( text.mLayout->mGlyphs.empty() ) {
                    continue;
                }

                if ( isCard ) {
                    mStream.AddQuad( SceneTexts::MakeCard( item, text ), {} );
                }
                else {
                    mStream.AddText( text );
                }
            }
        }
    }

    auto CompatibilityTextModule::DrawWorldText( RasterContext &context, const CompatibilityTargets &targets ) const -> void {
        auto draw{ MakeCompatibilityCanvasDraw( targets, mWorld, mWorldPipelines ) };
        draw.mIsEncoded = false;
        mStream.Draw( context, draw );
    }
}// namespace mikoto::renderer
