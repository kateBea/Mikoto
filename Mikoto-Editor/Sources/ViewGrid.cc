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

#include <EASTL/array.h>
#include <EASTL/unique_ptr.h>

#include <Application/EditorPaths.hh>
#include <Application/ViewGrid.hh>

#include <Core/Profiler.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Rhi/Utility.hh>

#include <Scene/World.hh>

namespace mikoto::editor {

    using namespace mikoto::graphics;

    // =================================================
    // Drawing
    // =================================================

    static constexpr core::cstr kPassGroup{ "Debug views" };

    // Of the lines around ten cells, in widths of the others.
    static constexpr core::f32 kMajorLineWidth{ 1.3f };

    MKT_NODISCARD static auto GetShaderFile( const core::cstr name ) -> filesystem::Path {
        return filesystem::Path{ GetEditorPaths().mShaders / name }.ToAbsolute();
    }

    /** The grid in one view. */
    class GridFeature final : public IViewFeature {
    public:
        explicit GridFeature( eastl::shared_ptr<const ViewGrid::State> state, rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void override;
        auto PrepareWorldGraph() -> void override;
        auto PrepareFrame( FrameGraph &graph ) -> void override;
        auto RegisterPasses( FrameGraph &graph, ViewFeatureStage stage, core::u32 transparencyStage ) -> void override;

        MKT_NODISCARD auto GetSurfacePasses() const -> eastl::span<const core::cstr> override;

    private:
        auto Draw( RasterContext &context, const core::Blackboard &blackboard ) const -> void;

    private:
        eastl::shared_ptr<const ViewGrid::State> mState{};
        rhi::RenderResolution mResolution{};

        // This frame's.
        ViewGrid::State mShown{};
        core::float3 mOrigin{};

        FGPipelineHandle mPipeline{};
    };

    GridFeature::GridFeature( eastl::shared_ptr<const ViewGrid::State> state, const rhi::RenderResolution resolution )
        : mState{ eastl::move( state ) }, mResolution{ resolution } {
    }

    auto GridFeature::Prepare( const ViewFrame &frame ) -> void {
        mShown = *mState;
        mOrigin = frame.mWorld ? core::float3{ frame.mWorld->GetOrigin() } : core::float3{ 0.0f };
    }

    auto GridFeature::PrepareWorldGraph() -> void {
    }

    auto GridFeature::PrepareFrame( FrameGraph & ) -> void {
    }

    auto GridFeature::GetSurfacePasses() const -> eastl::span<const core::cstr> {
        return {};
    }

    auto GridFeature::RegisterPasses( FrameGraph &graph, const ViewFeatureStage stage, core::u32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( stage != ViewFeatureStage::eAfterToneMapping ) {
            return;
        }

        mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "ViewGrid_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetPolygonMode( rhi::PolygonMode::eFill )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( GetShaderFile( "ViewGrid_Vert.slang" ), FGStageType::eVertex )
            .PushShader( GetShaderFile( "ViewGrid_Frag.slang" ), FGStageType::ePixel ) );

        graph.AddTask( FGTask::Raster( "ViewGrid", kPassGroup )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mTonemapColor )
            .RunsWhen( [this] { return mShown.mIsShown; } )
            .Executes( [this]( RasterContext &context, core::Blackboard &blackboard ) {
                Draw( context, blackboard );
            } ) );
    }

    auto GridFeature::Draw( RasterContext &context, const core::Blackboard &blackboard ) const -> void {
        // Matches GridDrawParams in base/InfiniteGrid_Helpers.slang.
        struct DrawParams {
            core::u32 mCameraBufferID{};
            eastl::array<core::u32, 3> mOriginBits{};// the world's origin as float bits
            core::float4 mMinorColor{ 0.45f, 0.45f, 0.45f, 0.35f };
            core::float4 mMajorColor{ 0.55f, 0.55f, 0.55f, 0.55f };
            core::float4 mXAxisColor{ 0.9f, 0.12f, 0.10f, 1.0f };
            core::float4 mZAxisColor{ 0.12f, 0.35f, 0.95f, 1.0f };
            core::float4 mWidths{};
            core::float4 mYAxisColor{ 0.12f, 0.8f, 0.22f, 1.0f };
            core::float4 mGrid{};// cell size, opacity, whether it is the vertical axis, on X and Y instead of X and Z
        };

        const auto &look{ mShown.mLook };
        const bool isFront{ mShown.mPlane == GridPlane::eFront };
        DrawParams params{ .mCameraBufferID = context.GetSRV( blackboard.Get<CameraModuleInfo>().mCameraData ) };

        params.mWidths = { look.mLineWidth, look.mLineWidth * kMajorLineWidth, look.mAxisWidth, look.mAxisWidth };
        params.mGrid = { look.mCellSize, look.mOpacity, 0.0f, isFront ? 1.0f : 0.0f };
        params.mXAxisColor.a = look.mShowXAxis ? 1.0f : 0.0f;

        // The line that runs up the picture is the Y axis there.
        if ( isFront ) {
            params.mZAxisColor = params.mYAxisColor;
        }

        params.mZAxisColor.a = look.mShowZAxis ? 1.0f : 0.0f;

        // Everything is drawn relative to the world's origin, but the lines belong to absolute places, so the
        // shader needs the origin. A multiple of World::kOriginGrid, it is exact in float.
        for ( core::i32 axis{}; axis < 3; ++axis ) {
            params.mOriginBits[axis] = std::bit_cast<core::u32>( mOrigin[axis] );
        }

        const auto [width, height]{ rhi::InferDimensions( mResolution ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
            .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad )
            .AddRenderTarget( blackboard.Get<GeomShadingModuleInfo>().mTonemapColor, rhi::Color{}, rhi::LoadOp::eLoad ) );
        context.SetViewport( rhi::ViewportState{}
            .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( width ), core::as<core::f32>( height ) ) ) );
        context.SetParameters( params );
        context.Bind( mPipeline );
        context.Draw( 3 );

        // The vertical axis has a depth of its own, so it takes a draw of its own.
        if ( look.mShowYAxis && !isFront ) {
            params.mGrid.z = 1.0f;
            context.SetParameters( params );
            context.Draw( 3 );
        }

        context.EndRender();
    }

    // =================================================
    // The grid
    // =================================================

    auto GridLook::Sanitize() -> void {
        mCellSize = glm::clamp( mCellSize, 0.01f, 10000.0f );
        mOpacity = glm::clamp( mOpacity, 0.0f, 1.0f );
        mLineWidth = glm::clamp( mLineWidth, 0.5f, 4.0f );
        mAxisWidth = glm::clamp( mAxisWidth, 0.5f, 8.0f );
    }

    ViewGrid::ViewGrid()
        : mState{ eastl::make_shared<State>() } {
    }

    auto ViewGrid::SetShown( const bool isShown ) -> void {
        mState->mIsShown = isShown;
    }

    auto ViewGrid::SetPlane( const GridPlane plane ) -> void {
        mState->mPlane = plane;
    }

    auto ViewGrid::SetLook( const GridLook &look ) -> void {
        mState->mLook = look;
        mState->mLook.Sanitize();
    }

    auto ViewGrid::MakeFeature() const -> ViewFeatureFactory {
        return [state = mState]( const rhi::RenderResolution resolution ) -> eastl::unique_ptr<IViewFeature> {
            return eastl::make_unique<GridFeature>( state, resolution );
        };
    }
}// namespace mikoto::editor
