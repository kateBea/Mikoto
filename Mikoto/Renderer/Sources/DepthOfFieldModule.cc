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

#include <algorithm>
#include <utility>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CameraLens.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    // base/DepthOfField.slang.
    static constexpr u32 kTileSize{ 8 };// half-resolution pixels
    static constexpr u32 kMaxKernelSamples{ 168 };
    static constexpr u32 kNeighbourSide{ 9 };
    static constexpr u32 kKernelGroupSize{ 64 };
    static constexpr u32 kGroupSize{ 8 };// both sides of an image group

    // One highlight for this many half-resolution pixels, in each layer. Any more stay in the gather.
    static constexpr u32 kPixelsPerSprite{ 16 };
    static constexpr u32 kSpriteVertices{ 6 };

    enum class DepthOfFieldLayer : u32 {
        eForeground,
        eBackground,
        eCount,
    };

    static constexpr u32 kLayerCount{ as<u32>( DepthOfFieldLayer::eCount ) };

    // Mirrors DofFrame ( base/DepthOfField.slang ).
    struct DepthOfFieldFrame {
        f32 mApertureArea{};// DepthOfFieldKernel_Comp fills it in
        u32 mWidth{};
        u32 mHeight{};
        u32 mHalfWidth{};
        u32 mHalfHeight{};
        f32 mNearPlane{};
        f32 mFarPlane{};
        f32 mFocusDistance{};
        f32 mCoCScale{};
        f32 mMaxRadius{};
        u32 mRingCount{};
        u32 mSampleCount{};
        f32 mBladeCount{};
        f32 mBladeCurvature{};
        f32 mBladeRotation{};
        u32 mSpriteCapacity{};
        u32 mVisualize{};
        f32 mExposure{};// for the shapes in the visualized picture
        eastl::array<u32, 2> mPadding{};
    };

    // Mirrors DofSprite ( base/DepthOfField.slang ).
    struct DepthOfFieldSprite {
        float4 mColor{};
        float4 mCenter{};
    };

    // Mirrors the arguments of DepthOfFieldHighlights_Comp.
    struct SpriteArguments {
        eastl::array<DrawIndirectCommand, kLayerCount> mDraws{};
        eastl::array<u32, kLayerCount> mCounters{};
    };

    static constexpr usize kFrameBytes{ sizeof( DepthOfFieldFrame ) + kMaxKernelSamples * sizeof( float2 ) + kNeighbourSide * kNeighbourSide * sizeof( f32 ) };

    static auto GetGroupCount( const u32 size, const u32 groupSize ) -> u32 {
        return ( size + groupSize - 1 ) / groupSize;
    }

    static auto GetHalf( const uint2 size ) -> uint2 {
        return ( size + 1u ) / 2u;
    }

    // Rings of the gathers. A ring r has 6 ( r + 1 ) samples, so R of them have 3 R ( R + 1 ).
    static auto GetRingCount( const DepthOfFieldQuality quality ) -> u32 {
        switch ( quality ) {
            case DepthOfFieldQuality::eOff:
                return 0;
            case DepthOfFieldQuality::eLow:
                return 3;
            case DepthOfFieldQuality::eMedium:
                return 4;
            case DepthOfFieldQuality::eHigh:
                return 5;
            case DepthOfFieldQuality::eCinematic:
                return 7;
        }

        return 0;
    }

    static auto GetSpriteCapacity( const uint2 halfSize ) -> u32 {
        return std::max( halfSize.x * halfSize.y / kPixelsPerSprite, 1u );
    }

    // Every image is written by compute; sprites and what stays sharp are also drawn onto some.
    static auto GetTargetDescription( const FrameGraph &graph, const cstr name, const uint2 size, const bool drawn = false ) -> FGTextureDescription {
        return FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.x )
            .SetHeight( size.y )
            .SetFormat( graph.GetData<GeomShadingModuleInfo>().mLightFormat )
            .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::UnorderedAccess |
                       ( drawn ? TextureUsageFlagsBits::RenderTarget : TextureUsageFlagsBits::None ) );
    }

    // Blurred layers and tiles live for one frame and alias other per-frame memory.
    static auto CreateTarget( FrameGraph &graph, const cstr name, const uint2 size, const bool drawn = false ) -> FGTextureHandle {
        return graph.CreateTransient( GetTargetDescription( graph, name, size, drawn ) );
    }

    static auto CreatePipeline( FrameGraph &graph, const FGTask &task, const cstr shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( task.GetName() )
            .SetPipelineType( PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    // Registers a pass over an image of this size that runs while the effect does. getParameters gives
    // the shader's parameter block from the context.
    template<typename GetParameters>
    static auto AddImagePass( FrameGraph &graph, const DepthOfFieldModule &module, FGTask task, const cstr shader, const uint2 size, GetParameters getParameters ) -> void {
        const auto pipeline{ CreatePipeline( graph, task, shader ) };

        graph.AddTask( task.RunsWhen( [&module] { return module.IsActive(); } )
            .Executes( [&module, pipeline, size, getParameters]( ComputeContext &ctx, Blackboard & ) {
            ctx.Bind( pipeline );
            ctx.SetParameters( getParameters( ctx ) );
            ctx.Dispatch( GetGroupCount( size.x, kGroupSize ), GetGroupCount( size.y, kGroupSize ), 1 );
        } ) );
    }

    // Everything the shaders need about the camera and this frame's settings.
    static auto GetFrame( const scene::Camera &camera, const f32 focusDistance, const DepthOfFieldQuality quality, const uint2 size ) -> DepthOfFieldFrame {
        const auto &settings{ camera.GetDepthOfFieldSettings() };
        const auto lens{ GetCameraLens( settings, focusDistance ) };
        const auto focus{ GetFocusReading( settings, focusDistance, as<f32>( size.x ) ) };
        const auto rings{ GetRingCount( quality ) };
        const auto halfSize{ GetHalf( size ) };

        return DepthOfFieldFrame{
            .mWidth = size.x,
            .mHeight = size.y,
            .mHalfWidth = halfSize.x,
            .mHalfHeight = halfSize.y,
            .mNearPlane = camera.GetNearPlane(),
            .mFarPlane = camera.GetFarPlane(),
            .mFocusDistance = lens.mFocusDistance,
            .mCoCScale = focus.mBlurAtInfinity,
            .mMaxRadius = focus.mLargestBlur,
            .mRingCount = rings,
            .mSampleCount = 3 * rings * ( rings + 1 ),
            .mBladeCount = lens.mBladeCount,
            .mBladeCurvature = lens.mBladeCurvature,
            .mBladeRotation = lens.mBladeRotation,
            // Low leaves highlights to the gather.
            .mSpriteCapacity = quality >= DepthOfFieldQuality::eMedium ? GetSpriteCapacity( halfSize ) : 0,
        };
    }

    DepthOfFieldModule::DepthOfFieldModule( const RenderResolution resolution )
        : mSize{ GetRenderDimensions( resolution ) }
        , mHalfSize{ GetHalf( mSize ) } {
    }

    auto DepthOfFieldModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto DepthOfFieldModule::SetFocusDistance( const f32 meters ) -> void {
        mFocusDistance = meters;
    }

    auto DepthOfFieldModule::SetExposure( const f32 exposure ) -> void {
        mExposure = exposure;
    }

    auto DepthOfFieldModule::SetQuality( const DepthOfFieldQuality quality, const bool visualize ) -> void {
        mQuality = quality;
        mVisualize = visualize;
    }

    auto DepthOfFieldModule::RegisterPasses( FrameGraph &graph, const bool enabled ) -> void {
        MKT_BEGIN_PROFILER();

        mResources = Resources{
            .mScene = graph.GetData<GeomShadingModuleInfo>().mColorImage,
            // The prepass depth has one sample per pixel, also when lighting is multisampled.
            .mDepth = graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget,
        };

        if ( !enabled ) {
            graph.GetOrCreate<DepthOfFieldModuleInfo>() = DepthOfFieldModuleInfo{ .mColor = mResources.mScene };
            return;
        }

        CreateResources( graph );
        RegisterFrame( graph );
        RegisterSource( graph );
        RegisterTiles( graph );
        RegisterLayers( graph );
        RegisterSprites( graph );
        RegisterRecombine( graph );

        graph.GetOrCreate<DepthOfFieldModuleInfo>() = DepthOfFieldModuleInfo{ .mColor = mResources.mResult };
    }

    auto DepthOfFieldModule::IsActive() const -> bool {
        if ( !mCamera || mCamera->IsOrthographic() || mQuality == DepthOfFieldQuality::eOff ) {
            return false;
        }

        const auto &settings{ mCamera->GetDepthOfFieldSettings() };

        return settings.mEnabled && settings.mMaxBlurPercent > 0.0f;
    }

    auto DepthOfFieldModule::GetReading() const -> FocusReading {
        if ( !mCamera ) {
            return {};
        }

        auto reading{ GetFocusReading( mCamera->GetDepthOfFieldSettings(), mFocusDistance, as<f32>( mSize.x ) ) };
        reading.mIsActive = IsActive();
        return reading;
    }

    auto DepthOfFieldModule::CreateResources( FrameGraph &graph ) -> void {
        auto &resources{ mResources };

        resources.mFrame = graph.Create( FGBufferDescription{}
            .SetName( "DepthOfField_Frame" )
            .SetSizeBytes( kFrameBytes )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) );
        resources.mArguments = graph.Create( FGBufferDescription{}
            .SetName( "DepthOfField_SpriteArguments" )
            .SetSizeBytes( sizeof( SpriteArguments ) )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::IndirectDraw ) );
        resources.mSprites = graph.Create( FGBufferDescription{}
            .SetName( "DepthOfField_Sprites" )
            .SetSizeBytes( usize{ kLayerCount } * GetSpriteCapacity( mHalfSize ) * sizeof( DepthOfFieldSprite ) )
            .SetUsage( BufferUsageFlagsBits::Structured ) );

        resources.mHalf = CreateTarget( graph, "DepthOfField_Half", mHalfSize );
        resources.mTiles = CreateTarget( graph, "DepthOfField_Tiles", ( mHalfSize + kTileSize - 1u ) / kTileSize );
        resources.mForeground = CreateTarget( graph, "DepthOfField_Foreground", mHalfSize, true );
        resources.mBackground = CreateTarget( graph, "DepthOfField_Background", mHalfSize, true );
        resources.mOcclusion = CreateTarget( graph, "DepthOfField_Occlusion", mHalfSize );
        resources.mHoleFill = CreateTarget( graph, "DepthOfField_HoleFill", mHalfSize );

        // Later effects and presentation read the result, and blended surfaces can be drawn over it.
        resources.mResult = graph.Create( GetTargetDescription( graph, "DepthOfField_Color", mSize, true ) );
    }

    // This frame's lens and settings, the kernel derived from them, and empty sprite lists.
    auto DepthOfFieldModule::RegisterFrame( FrameGraph &graph ) -> void {
        graph.AddTask( FGTask::Transfer( "DepthOfField_Upload", kPassGroup )
            .CopyDestination( mResources.mFrame )
            .CopyDestination( mResources.mArguments )
            .Executes( [this]( TransferContext &ctx, Blackboard &blackboard ) {
                // Recombine reads the size also when it only copies.
                DepthOfFieldFrame frame{ .mWidth = mSize.x, .mHeight = mSize.y };

                if ( IsActive() ) {
                    frame = GetFrame( *mCamera, mFocusDistance, mQuality, mSize );
                    frame.mVisualize = mVisualize ? 1 : 0;
                    frame.mExposure = mExposure;
                }

                SpriteArguments arguments{};
                arguments.mDraws.fill( DrawIndirectCommand{ .mVertexCount = kSpriteVertices } );

                ctx.UploadValue( mResources.mFrame, 0, frame );
                ctx.UploadValue( mResources.mArguments, 0, arguments );
                blackboard.Get<DepthOfFieldModuleInfo>().mVisualized = frame.mVisualize != 0;
            } ) );

        auto kernel{ FGTask::Compute( "DepthOfField_Kernel", kPassGroup ) };
        const auto pipeline{ CreatePipeline( graph, kernel, "DepthOfFieldKernel_Comp.slang" ) };

        graph.AddTask( kernel.ReadsWrites( mResources.mFrame )
            .RunsWhen( [this] { return IsActive(); } )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard & ) {
                struct Parameters {
                    SPointer mFrame{};
                };

                // A lane writes two samples or one neighbour.
                constexpr u32 kLanes{ std::max( kMaxKernelSamples / 2, kNeighbourSide * kNeighbourSide ) };

                ctx.Bind( pipeline );
                ctx.SetParameters( Parameters{ .mFrame = ctx.GetAddress( mResources.mFrame ) } );
                ctx.Dispatch( GetGroupCount( kLanes, kKernelGroupSize ), 1, 1 );
            } ) );
    }

    // What the gathers read: half-resolution colour and blur, less the highlights, and its mips.
    auto DepthOfFieldModule::RegisterSource( FrameGraph &graph ) -> void {
        auto &resources{ mResources };

        struct SetupParameters {
            SPointer mFrame{};
            u32 mColor{};
            u32 mDepth{};
            u32 mOutput{};
            u32 mPadding{};
        };

        AddImagePass( graph, *this, FGTask::Compute( "DepthOfField_Setup", kPassGroup )
            .Reads( resources.mFrame )
            .Reads( resources.mScene )
            .Reads( resources.mDepth )
            .Writes( resources.mHalf ),
            "DepthOfFieldSetup_Comp.slang", mHalfSize, [this]( ComputeContext &ctx ) {
                return SetupParameters{
                    .mFrame = ctx.GetAddress( mResources.mFrame ),
                    .mColor = ctx.GetSRV( mResources.mScene ),
                    .mDepth = ctx.GetSRV( mResources.mDepth ),
                    .mOutput = ctx.GetUAV( mResources.mHalf ),
                };
            } );

        struct HighlightParameters {
            SPointer mFrame{};
            SPointer mArguments{};
            SPointer mSprites{};
            u32 mColor{};
            u32 mDepth{};
            u32 mInput{};
            u32 mOutput{};
        };

        resources.mSource[0] = CreateTarget( graph, "DepthOfField_Source0", mHalfSize );

        AddImagePass( graph, *this, FGTask::Compute( "DepthOfField_Highlights", kPassGroup )
            .Reads( resources.mFrame )
            .Reads( resources.mScene )
            .Reads( resources.mDepth )
            .Reads( resources.mHalf )
            .ReadsWrites( resources.mArguments )
            .Writes( resources.mSprites )
            .Writes( resources.mSource[0] ),
            "DepthOfFieldHighlights_Comp.slang", mHalfSize, [this]( ComputeContext &ctx ) {
                return HighlightParameters{
                    .mFrame = ctx.GetAddress( mResources.mFrame ),
                    .mArguments = ctx.GetAddress( mResources.mArguments ),
                    .mSprites = ctx.GetAddress( mResources.mSprites ),
                    .mColor = ctx.GetSRV( mResources.mScene ),
                    .mDepth = ctx.GetSRV( mResources.mDepth ),
                    .mInput = ctx.GetSRV( mResources.mHalf ),
                    .mOutput = ctx.GetUAV( mResources.mSource[0] ),
                };
            } );

        struct ReduceParameters {
            u32 mInput{};
            u32 mOutput{};
            u32 mWidth{};
            u32 mHeight{};
        };

        auto size{ mHalfSize };

        for ( u32 level{ 1 }; level < kSourceLevels; ++level ) {
            size = GetHalf( size );
            resources.mSource[level] = CreateTarget( graph, string::Format( "DepthOfField_Source{}", level ).c_str(), size );

            AddImagePass( graph, *this, FGTask::Compute( string::Format( "DepthOfField_Reduce{}", level ), kPassGroup )
                .Reads( resources.mSource[level - 1] )
                .Writes( resources.mSource[level] ),
                "DepthOfFieldReduce_Comp.slang", size, [this, level, size]( ComputeContext &ctx ) {
                    return ReduceParameters{
                        .mInput = ctx.GetSRV( mResources.mSource[level - 1] ),
                        .mOutput = ctx.GetUAV( mResources.mSource[level] ),
                        .mWidth = size.x,
                        .mHeight = size.y,
                    };
                } );
        }
    }

    // The blur each tile holds, then what reaches it from other tiles, then how uniform that is.
    auto DepthOfFieldModule::RegisterTiles( FrameGraph &graph ) -> void {
        const auto tiles{ ( mHalfSize + kTileSize - 1u ) / kTileSize };
        const auto own{ CreateTarget( graph, "DepthOfField_OwnTiles", tiles ) };
        const auto reach{ CreateTarget( graph, "DepthOfField_TileReach", tiles ) };

        struct TileParameters {
            u32 mInput{};
            u32 mOutput{};
        };

        AddImagePass( graph, *this, FGTask::Compute( "DepthOfField_Tiles", kPassGroup )
            .Reads( mResources.mHalf )
            .Writes( own ),
            "DepthOfFieldTiles_Comp.slang", mHalfSize, [this, own]( ComputeContext &ctx ) {
                return TileParameters{
                    .mInput = ctx.GetSRV( mResources.mHalf ),
                    .mOutput = ctx.GetUAV( own ),
                };
            } );

        struct ReachParameters {
            SPointer mFrame{};
            u32 mInput{};
            u32 mOutput{};
        };

        AddImagePass( graph, *this, FGTask::Compute( "DepthOfField_TileReach", kPassGroup )
            .Reads( mResources.mFrame )
            .Reads( own )
            .Writes( reach ),
            "DepthOfFieldTileReach_Comp.slang", tiles, [this, own, reach]( ComputeContext &ctx ) {
                return ReachParameters{
                    .mFrame = ctx.GetAddress( mResources.mFrame ),
                    .mInput = ctx.GetSRV( own ),
                    .mOutput = ctx.GetUAV( reach ),
                };
            } );

        struct BoundParameters {
            SPointer mFrame{};
            u32 mTiles{};
            u32 mReach{};
            u32 mOutput{};
            u32 mPadding{};
        };

        AddImagePass( graph, *this, FGTask::Compute( "DepthOfField_TileBounds", kPassGroup )
            .Reads( mResources.mFrame )
            .Reads( own )
            .Reads( reach )
            .Writes( mResources.mTiles ),
            "DepthOfFieldTileBounds_Comp.slang", tiles, [this, own, reach]( ComputeContext &ctx ) {
                return BoundParameters{
                    .mFrame = ctx.GetAddress( mResources.mFrame ),
                    .mTiles = ctx.GetSRV( own ),
                    .mReach = ctx.GetSRV( reach ),
                    .mOutput = ctx.GetUAV( mResources.mTiles ),
                };
            } );
    }

    // Foreground, background and the fill behind the foreground's edges, each at half resolution.
    auto DepthOfFieldModule::RegisterLayers( FrameGraph &graph ) -> void {
        const auto &resources{ mResources };
        const auto gatheredForeground{ CreateTarget( graph, "DepthOfField_GatheredForeground", mHalfSize ) };
        const auto gatheredBackground{ CreateTarget( graph, "DepthOfField_GatheredBackground", mHalfSize ) };

        const auto getSource{ [this]( ComputeContext &ctx ) {
            eastl::array<u32, kSourceLevels> source{};

            for ( u32 level{}; level < kSourceLevels; ++level ) {
                source[level] = ctx.GetSRV( mResources.mSource[level] );
            }

            return source;
        } };

        const auto addSource{ [this]( FGTask &task ) {
            for ( const auto level: mResources.mSource ) {
                task.Reads( level );
            }
        } };

        struct ForegroundParameters {
            eastl::array<u32, kSourceLevels> mSource{};
            SPointer mFrame{};
            u32 mTiles{};
            u32 mOutput{};
        };

        auto foreground{ FGTask::Compute( "DepthOfField_GatherForeground", kPassGroup ) };
        addSource( foreground );
        foreground.Reads( resources.mFrame )
            .Reads( resources.mTiles )
            .Writes( gatheredForeground );

        AddImagePass( graph, *this, foreground, "DepthOfFieldGatherForeground_Comp.slang", mHalfSize, [this, getSource, gatheredForeground]( ComputeContext &ctx ) {
            return ForegroundParameters{
                .mSource = getSource( ctx ),
                .mFrame = ctx.GetAddress( mResources.mFrame ),
                .mTiles = ctx.GetSRV( mResources.mTiles ),
                .mOutput = ctx.GetUAV( gatheredForeground ),
            };
        } );

        struct BackgroundParameters {
            eastl::array<u32, kSourceLevels> mSource{};
            SPointer mFrame{};
            u32 mTiles{};
            u32 mOutput{};
            u32 mOcclusion{};
            u32 mPadding{};
        };

        auto background{ FGTask::Compute( "DepthOfField_GatherBackground", kPassGroup ) };
        addSource( background );
        background.Reads( resources.mFrame )
            .Reads( resources.mTiles )
            .Writes( gatheredBackground )
            .Writes( resources.mOcclusion );

        AddImagePass( graph, *this, background, "DepthOfFieldGatherBackground_Comp.slang", mHalfSize, [this, getSource, gatheredBackground]( ComputeContext &ctx ) {
            return BackgroundParameters{
                .mSource = getSource( ctx ),
                .mFrame = ctx.GetAddress( mResources.mFrame ),
                .mTiles = ctx.GetSRV( mResources.mTiles ),
                .mOutput = ctx.GetUAV( gatheredBackground ),
                .mOcclusion = ctx.GetUAV( mResources.mOcclusion ),
            };
        } );

        struct PostfilterParameters {
            u32 mInput{};
            u32 mOutput{};
            u32 mWidth{};
            u32 mHeight{};
        };

        const auto addPostfilter{ [&]( const cstr name, const FGTextureHandle input, const FGTextureHandle output ) {
            AddImagePass( graph, *this, FGTask::Compute( name, kPassGroup )
                .Reads( input )
                .Writes( output ),
                "DepthOfFieldPostfilter_Comp.slang", mHalfSize, [size = mHalfSize, input, output]( ComputeContext &ctx ) {
                    return PostfilterParameters{
                        .mInput = ctx.GetSRV( input ),
                        .mOutput = ctx.GetUAV( output ),
                        .mWidth = size.x,
                        .mHeight = size.y,
                    };
                } );
        } };

        addPostfilter( "DepthOfField_PostfilterForeground", gatheredForeground, resources.mForeground );
        addPostfilter( "DepthOfField_PostfilterBackground", gatheredBackground, resources.mBackground );

        struct HoleFillParameters {
            SPointer mFrame{};
            u32 mSource{};
            u32 mTiles{};
            u32 mForeground{};
            u32 mOutput{};
        };

        AddImagePass( graph, *this, FGTask::Compute( "DepthOfField_HoleFill", kPassGroup )
            .Reads( resources.mFrame )
            .Reads( resources.mSource[0] )
            .Reads( resources.mTiles )
            .Reads( resources.mForeground )
            .Writes( resources.mHoleFill ),
            "DepthOfFieldHoleFill_Comp.slang", mHalfSize, [this]( ComputeContext &ctx ) {
                return HoleFillParameters{
                    .mFrame = ctx.GetAddress( mResources.mFrame ),
                    .mSource = ctx.GetSRV( mResources.mSource[0] ),
                    .mTiles = ctx.GetSRV( mResources.mTiles ),
                    .mForeground = ctx.GetSRV( mResources.mForeground ),
                    .mOutput = ctx.GetUAV( mResources.mHoleFill ),
                };
            } );
    }

    // Adds the highlights to the filtered layers, each as a disk of the aperture's shape.
    auto DepthOfFieldModule::RegisterSprites( FrameGraph &graph ) -> void {
        const auto add{ BlendState{}
            .SetSrcColorFactor( BlendFactor::eOne )
            .SetDstColorFactor( BlendFactor::eOne )
            .SetSrcAlphaFactor( BlendFactor::eOne )
            .SetDstAlphaFactor( BlendFactor::eOne ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "DepthOfField_SpritePipeline" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetAlphaBlendState( add )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "DepthOfFieldSprite_Vert.slang", FGStageType::eVertex )
            .PushShader( "DepthOfFieldSprite_Frag.slang", FGStageType::ePixel ) ) };

        const auto addLayer{ [&]( const cstr name, const DepthOfFieldLayer layer, const FGTextureHandle target ) {
            graph.AddTask( FGTask::Raster( name, kPassGroup )
                .Reads( FGPipelineStage::eVertexShader, mResources.mFrame )
                .Reads( FGPipelineStage::eVertexShader, mResources.mSprites )
                .Reads( mResources.mFrame )
                .Reads( mResources.mOcclusion )
                .IndirectArguments( mResources.mArguments )
                .ColorAttachment( target )
                .RunsWhen( [this] { return IsActive(); } )
                .Executes( [this, pipeline, layer, target]( RasterContext &ctx, Blackboard & ) {
                    struct Parameters {
                        SPointer mFrame{};
                        SPointer mSprites{};
                        u32 mLayer{};
                        u32 mOcclusion{};
                    };

                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( Rect{ as<i32>( mHalfSize.x ), as<i32>( mHalfSize.y ) } )
                        .AddRenderTarget( target, Color{}, LoadOp::eLoad ) );
                    ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ as<f32>( mHalfSize.x ), as<f32>( mHalfSize.y ) } ) );
                    ctx.Bind( pipeline );
                    ctx.SetParameters( Parameters{
                        .mFrame = ctx.GetAddress( mResources.mFrame ),
                        .mSprites = ctx.GetAddress( mResources.mSprites ),
                        .mLayer = std::to_underlying( layer ),
                        .mOcclusion = ctx.GetSRV( mResources.mOcclusion ),
                    } );
                    ctx.DrawIndirect( DrawIndirectState{}
                        .SetBuffer( mResources.mArguments )
                        .SetFirstDraw( std::to_underlying( layer ) )
                        .SetDrawCount( 1 ) );
                    ctx.EndRender();
                } ) );
        } };

        addLayer( "DepthOfField_ForegroundSprites", DepthOfFieldLayer::eForeground, mResources.mForeground );
        addLayer( "DepthOfField_BackgroundSprites", DepthOfFieldLayer::eBackground, mResources.mBackground );
    }

    // Puts the scene and the layers together, or copies the scene while the camera blurs nothing.
    auto DepthOfFieldModule::RegisterRecombine( FrameGraph &graph ) -> void {
        auto task{ FGTask::Compute( "DepthOfField_Recombine", kPassGroup ) };
        const auto pipeline{ CreatePipeline( graph, task, "DepthOfFieldRecombine_Comp.slang" ) };

        for ( const auto image: { mResources.mScene, mResources.mDepth, mResources.mHalf, mResources.mTiles, mResources.mForeground, mResources.mBackground, mResources.mHoleFill } ) {
            task.Reads( image );
        }

        graph.AddTask( task.Reads( mResources.mFrame )
            .Writes( mResources.mResult )
            .Executes( [this, pipeline]( ComputeContext &ctx, Blackboard & ) {
                struct Parameters {
                    SPointer mFrame{};
                    u32 mColor{};
                    u32 mDepth{};
                    u32 mHalf{};
                    u32 mTiles{};
                    u32 mForeground{};
                    u32 mBackground{};
                    u32 mHoleFill{};
                    u32 mOutput{};
                    u32 mEnabled{};
                    u32 mPadding{};
                };

                ctx.Bind( pipeline );
                ctx.SetParameters( Parameters{
                    .mFrame = ctx.GetAddress( mResources.mFrame ),
                    .mColor = ctx.GetSRV( mResources.mScene ),
                    .mDepth = ctx.GetSRV( mResources.mDepth ),
                    .mHalf = ctx.GetSRV( mResources.mHalf ),
                    .mTiles = ctx.GetSRV( mResources.mTiles ),
                    .mForeground = ctx.GetSRV( mResources.mForeground ),
                    .mBackground = ctx.GetSRV( mResources.mBackground ),
                    .mHoleFill = ctx.GetSRV( mResources.mHoleFill ),
                    .mOutput = ctx.GetUAV( mResources.mResult ),
                    .mEnabled = IsActive() ? 1u : 0u,
                } );
                ctx.Dispatch( GetGroupCount( mSize.x, kGroupSize ), GetGroupCount( mSize.y, kGroupSize ), 1 );
            } ) );
    }

}// namespace mikoto::renderer
