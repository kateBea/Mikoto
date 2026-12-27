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

#include <stdexcept>

#include <EASTL/sort.h>
#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>

#include <Core/Exception.hh>

#include <Assets/Importer.hh>

#include <Material/SkyboxMaterial.hh>
#include <Material/PostProcessMaterial.hh>

#include <Animation/Utility.hh>
#include <Animation/Animator.hh>

#include <Renderer/Passes/ThumbnailPasses.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::material;
    using namespace mikoto::renderer::rhi;

    ThumbnailPasses::ThumbnailPasses( asset::ModelHandle model, core::u32 width, core::u32 height,
        core::Ref<asset::Animation> animation, core::f32 animationRatio )
        : mModel{ eastl::move( model ) },
          mWidth{ width },
          mHeight{ height } {

        if ( !mModel || !width || !height || width > 4096 || height > 4096 ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid GPU preview model or dimensions." );
        }

        bool valid{};
        core::float3 minimum{};
        core::float3 maximum{};

        // Evaluate a private pose without registering a runtime animator. Model
        // previews keep the rest pose; animation thumbnails sample a baked clip.
        animation::Animator previewAnimator{ mModel };
        if ( animation ) {
            previewAnimator.SetAnimation( animation );
            if ( previewAnimator.GetCurrentAnimation() != animation->GetResource() ) {
                MKT_THROW_RUNTIME_ERROR( "Animation thumbnail model has an incompatible skeleton." );
            }
            // Sample one deterministic pose, then fit bounds to the skinned mesh.
            // The thumbnail uses the ordinary skinning palette and frame graph.
            previewAnimator.SetAnimationTime( glm::clamp( animationRatio, 0.0f, 1.0f ) * animation->GetResource()->GetDuration() );
        }

        for ( core::usize index{}; index < mModel->GetMeshNodeCount(); ++index ) {
            const auto& mesh{ mModel->GetMeshNode( index ) };

            if ( mesh.GetCollisionIndices().empty() || mesh.IsLevel() ) {
                continue;
            }

            mMeshes.push_back( { &mesh, {}, {}, core::Ref<material::SurfaceMaterial>::New( mesh.GetProperties() ) } );

            auto& previewMesh{ mMeshes.back() };
            previewMesh.mPaletteOffset = mPalettes.size();

            const auto& joints{ previewAnimator.GetJointModelMatrices( mesh.GetSkinBinding().mRigIndex ) };
            const core::usize count{ mesh.GetSkinBinding().mJoints.size() };

            if ( count && !joints.empty() && !mesh.GetSkinningVertices().empty() ) {
                mPalettes.resize( mPalettes.size() + count );

                if ( animation::BuildSkinningPalette( mesh.GetSkinBinding(), { joints.data(), joints.size() },
                         { mPalettes.data() + previewMesh.mPaletteOffset, count } ) ) {
                    previewMesh.mJointCount = static_cast<core::u32>( count );
                }
                else {
                    mPalettes.resize( previewMesh.mPaletteOffset );
                }
            }

            core::float3 meshMinimum{};
            core::float3 meshMaximum{};
            bool meshValid{};
            const core::usize vertexCount{ previewMesh.mJointCount ? mesh.GetSkinningVertices().size() : mesh.GetCollisionVertices().size() };

            for ( core::usize vertexIndex{}; vertexIndex < vertexCount; ++vertexIndex ) {
                const core::float3 vertex{ previewMesh.mJointCount
                                               ? animation::SkinVertexPosition( mesh.GetSkinningVertices()[vertexIndex], 
                                                   { mPalettes.data() + previewMesh.mPaletteOffset, count } )
                                               : mesh.GetCollisionVertices()[vertexIndex] };

                const core::float3 point{ mesh.GetTransform() * core::float4{ vertex, 1.0f } };

                if ( !meshValid ) {
                    meshMinimum = meshMaximum = point;
                    meshValid = true;
                }
                else {
                    meshMinimum = glm::min( meshMinimum, point );
                    meshMaximum = glm::max( meshMaximum, point );
                }

                if ( !valid ) {
                    minimum = maximum = point;
                    valid = true;
                }
                else {
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }
            }

            previewMesh.mCenter = ( meshMinimum + meshMaximum ) * 0.5f;
        }

        if ( !valid || mMeshes.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Model has no renderable GPU preview geometry." );
        }

        // The smallest sphere around the middle of the box, not of its corners.
        const core::float3 middle{ ( minimum + maximum ) * 0.5f };
        core::f32 radius{};

        for ( const auto& previewMesh: mMeshes ) {
            for ( const auto& vertex: previewMesh.mMesh->GetCollisionVertices() ) {
                radius = glm::max( radius, glm::distance( middle, core::float3{ previewMesh.mMesh->GetTransform() * core::float4{ vertex, 1.0f } } ) );
            }
        }

        mSphere = core::float4{ middle, radius };

        const core::float3 extent{ maximum - minimum };
        const core::f32 scale{ 2.0f / eastl::max( eastl::max( extent.x, extent.y ), eastl::max( extent.z, 0.001f ) ) };
        const core::float3 origin{ ( minimum.x + maximum.x ) * 0.5f, minimum.y, ( minimum.z + maximum.z ) * 0.5f };

        // Normalize once at import boundaries. Orbit and lighting then work in
        // stable preview units, regardless of the source model's units or pivot.
        mNormalization = glm::translate( core::float4x4{ 1.0f }, core::float3{ 0, kPreviewStageElevation, 0 } ) *
                         glm::scale( core::float4x4{ 1.0f }, core::float3{ scale } ) *
                         glm::translate( core::float4x4{ 1.0f }, -origin );
        mNormalizedHalfExtent = extent * ( scale * 0.5f );
        mDrawData.resize( mMeshes.size() + 1 );

        if ( mPalettes.empty() ) {
            mPalettes.push_back( core::float4x4{ 1.0f } );
        }
    }

    auto ThumbnailPasses::RegisterUpload( FrameGraph& graph ) -> void {
        mOpenPbrTablesModule.RegisterPasses( graph );
        mOpenPbrTables = graph.GetData<OpenPbrTablesInfo>();

        mPaletteBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Preview.Pose" )
            .SetSizeBytes( mPalettes.size() * sizeof( core::float4x4 ) )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );
        mSceneBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Preview.Scene" )
            .SetSizeBytes( sizeof( SceneData ) )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );
        mDrawBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Preview.Draws" )
            .SetSizeBytes( mDrawData.size() * sizeof( DrawData ) )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );

        const auto geometryBuffer{ [&graph]( const core::cstr name, const core::usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) );
        } };

        auto geometry{ FGTask::Transfer( "Preview.Geometry" ) };

        for ( auto& mesh: mMeshes ) {
            const auto& data{ *mesh.mMesh->GetRenderData() };
            mesh.mVertices = geometryBuffer( "Preview.Vertices", data.GetVertexCount() * sizeof( asset::VertexDescription_Std430Alignment ) );
            mesh.mIndices = geometryBuffer( "Preview.Indices", data.GetIndices().size_bytes() );
            geometry.CopyDestination( mesh.mVertices ).CopyDestination( mesh.mIndices );
        }

        graph.AddTask( geometry.Executes( [this]( TransferContext& context, core::Blackboard& ) {
            for ( const auto& mesh: mMeshes ) {
                const auto& data{ *mesh.mMesh->GetRenderData() };
                const auto vertices{ data.GetVertices() };
                const auto indices{ data.GetIndices() };
                context.Upload( mesh.mVertices, 0, vertices.data(), vertices.size() * sizeof( vertices.front() ) );
                context.Upload( mesh.mIndices, 0, indices.data(), indices.size_bytes() );
            }
        } ) );
        graph.SetExecutionPolicy( "Preview.Geometry", FGExecutionPolicy::eOnce );

        graph.AddTask( FGTask::Transfer( "Preview.Upload" )
            .CopyDestination( mSceneBuffer )
            .CopyDestination( mDrawBuffer )
            .CopyDestination( mPaletteBuffer )
            .Executes( [this]( TransferContext& context, core::Blackboard& ) {
                Upload( context );
            } ) );
    }

    auto ThumbnailPasses::RegisterShadows( FrameGraph& graph ) -> void {
        mShadow = graph.Create( FGTextureDescription{}
            .SetName( "Preview.Shadow" )
            .SetWidth( 1024 )
            .SetHeight( 1024 )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetFormat( renderer::rhi::Format::eD32 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget |
                renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );

        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Preview.Repeat" )
            .SetMipLevels( 16.0f )
            .SetFilter( renderer::rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eRepeat ) );

        mShadowPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Preview.Shadow" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .PushShader( "ThumbnailMesh_Vert.slang", FGStageType::eVertex )
            .PushShader( "ThumbnailShadow_Frag.slang", FGStageType::ePixel ) );

        auto task{ FGTask::Raster( "Preview.Shadows" ) };

        DeclareGeometryReads( task );
        task.DepthAttachment( mShadow );

        graph.AddTask( task.Executes( [this]( RasterContext& context, core::Blackboard& ) {
            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( renderer::rhi::Rect{ 1024, 1024 } )
                .AddDepthTarget( mShadow ) );
            SetViewport( context, 1024, 1024 );

            if ( mSettings.mShadows ) {
                DrawMeshes( context, true );
            }

            context.EndRender();
        } ) );
    }

    auto ThumbnailPasses::RegisterAudioFrame( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        // Draws a the typical audio preview frame

        // Create resources

        // Parse frame and upload data
        graph.AddTask( FGTask::Transfer( "AudioFrame_Upload" )
            .Executes( []( TransferContext&, core::Blackboard& ) {
                // Nothing
            } ) );

        graph.AddTask( FGTask::Raster( "AudioFrame_Render" )
            .Executes( []( RasterContext&, core::Blackboard& ) {
                // Nothing
            } ) );
    }

    auto ThumbnailPasses::RegisterEnvironment( FrameGraph& graph ) -> void {
        mHdr = graph.Create( FGTextureDescription{}
            .SetName( "Preview.HDR" )
            .SetWidth( mWidth )
            .SetHeight( mHeight )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget |
                renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );

        auto fullscreen{ FGPipelineDescription{}
            .SetName( "Preview.Environment" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "ThumbnailEnvironment_Frag.slang", FGStageType::ePixel ) };

        mEnvironmentPipeline = graph.Create( fullscreen );

        graph.AddTask( FGTask::Raster( "Preview.Environment" )
            .Reads( mSceneBuffer )
            .Reads( mPrefilter )
            .ColorAttachment( mHdr )
            .Executes( [this]( RasterContext& context, core::Blackboard& ) {
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ static_cast<core::i32>( mWidth ), static_cast<core::i32>( mHeight ) } )
                    .AddRenderTarget( mHdr, renderer::rhi::kColorBlack ) );
                
                SetViewport( context, mWidth, mHeight );

                context.SetParameters( ParametersFor( context, 2 ) );
                context.Bind( mEnvironmentPipeline );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto ThumbnailPasses::RegisterMaterials( FrameGraph& graph ) -> void {
        mDepth = graph.Create( FGTextureDescription{}
            .SetName( "Preview.Depth" )
            .SetWidth( mWidth )
            .SetHeight( mHeight )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetFormat( renderer::rhi::Format::eD32 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget ) );

        mBloomSeed = graph.Create( FGTextureDescription{}
            .SetName( "Preview.Emission" )
            .SetWidth( mWidth )
            .SetHeight( mHeight )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );

        auto meshPipeline{ FGPipelineDescription{}
            .SetName( "Preview.Opaque" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "ThumbnailMesh_Vert.slang", FGStageType::eVertex )
            .PushShader( "ThumbnailMaterial_Frag.slang", FGStageType::ePixel ) };

        mOpaquePipeline = graph.Create( meshPipeline );
        mTransparentPipeline = graph.Create( meshPipeline
            .SetName( "Preview.Transparent" )
            .SetDepthWrite( false )
            .SetBlendEnable( true ) );

        auto task{ FGTask::Raster( "Preview.Materials" ) };

        DeclareGeometryReads( task );
        for ( const auto table: mOpenPbrTables.mTables ) {
            task.Reads( table );
        }

        task.Reads( mPrefilter )
            .Reads( mShadow )
            .DepthAttachment( mDepth )
            .ColorAttachment( mHdr )
            .ColorAttachment( mBloomSeed );

        graph.AddTask( task.Executes( [this]( RasterContext& context, core::Blackboard& ) {
            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( renderer::rhi::Rect{ static_cast<core::i32>( mWidth ), static_cast<core::i32>( mHeight ) } )
                .AddRenderTarget( mHdr, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eLoad )
                .AddRenderTarget( mBloomSeed, renderer::rhi::kColorBlack )
                .AddDepthTarget( mDepth ) );

            SetViewport( context, mWidth, mHeight );

            DrawMeshes( context, false );
                
            context.EndRender();
        } ) );
    }

    auto ThumbnailPasses::RegisterBloom( FrameGraph& graph ) -> void {
        const auto bloomTexture = [&]( const eastl::string& name, core::u32 width, core::u32 height ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( width )
                .SetHeight( height )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget |
                    renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );
        };

        for ( core::u32 level{}; level < mBloomDown.size(); ++level ) {
            const auto width{ eastl::max( 1u, mWidth >> ( level + 1 ) ) };
            const auto height{ eastl::max( 1u, mHeight >> ( level + 1 ) ) };
            mBloomDown[level] = bloomTexture( string::Format( "Preview.BloomDown{}", level ), width, height );

            if ( level < mBloomUp.size() ) {
                mBloomUp[level] = bloomTexture( string::Format( "Preview.BloomUp{}", level ), width, height );
            }
        }

        auto fullscreen{ FGPipelineDescription{}
            .SetName( "Preview.Environment" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "ThumbnailEnvironment_Frag.slang", FGStageType::ePixel ) };

        mBloomPipeline = graph.Create( fullscreen
            .SetName( "Preview.Bloom" )
            .PushShader( "ThumbnailBloom_Frag.slang", FGStageType::ePixel ) );

        const auto registerBloom = [&]( 
            const eastl::string& name, FGTextureHandle source, FGTextureHandle detail, 
                FGTextureHandle output, core::u32 level, bool upsample ) 
            {
            const auto width{ eastl::max( 1u, mWidth >> ( level + 1 ) ) };
            const auto height{ eastl::max( 1u, mHeight >> ( level + 1 ) ) };

            auto task{ FGTask::Raster( name ) };

            task.Reads( mSceneBuffer )
                .Reads( source );

            if ( upsample ) {
                task.Reads( detail );
            }

            task.ColorAttachment( output );

            graph.AddTask( task.Executes( [this, source, detail, output, level, width, height, upsample]( RasterContext& context, core::Blackboard& ) {
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ static_cast<core::i32>( width ), static_cast<core::i32>( height ) } )
                    .AddRenderTarget( output, renderer::rhi::kColorBlack ) );

                SetViewport( context, width, height );

                auto parameters{ ParametersFor( context, upsample ? 5u : 4u ) };
                parameters.mColor = context.GetSRV( source );
                parameters.mDrawIndex = level;

                if ( upsample ) {
                    parameters.mBloom = context.GetSRV( detail );
                }

                context.SetParameters( parameters );
                context.Bind( mBloomPipeline );
                context.Draw( 3 );
                context.EndRender();
            } ) );
        };

        for ( core::u32 level{}; level < mBloomDown.size(); ++level ) {
            registerBloom( string::Format( "Preview.BloomDown{}", level ),
                level == 0 ? mBloomSeed : mBloomDown[level - 1], {}, mBloomDown[level], level, false );
        }

        for ( core::i32 level{ static_cast<core::i32>( mBloomUp.size() ) - 1 }; level >= 0; --level ) {
            registerBloom( string::Format( "Preview.BloomUp{}", level ),
                level == mBloomUp.size() - 1 ? mBloomDown[level + 1] : mBloomUp[level + 1],
                mBloomDown[level], mBloomUp[level], static_cast<core::u32>( level ), true );
        }
    }

    auto ThumbnailPasses::RegisterTonemap( FrameGraph& graph ) -> void {
        mOutput = graph.Create( FGTextureDescription{}
            .SetName( "Preview.Output" )
            .SetWidth( mWidth )
            .SetHeight( mHeight )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource | 
                renderer::rhi::TextureUsageFlagsBits::CopySource ) );

        auto fullscreen{ FGPipelineDescription{}
            .SetName( "Preview.Environment" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "ThumbnailEnvironment_Frag.slang", FGStageType::ePixel ) };

        fullscreen.mColorFormats.clear();

        mTonemapPipeline = graph.Create( fullscreen
            .SetName( "Preview.Tonemap" )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "ThumbnailTonemap_Frag.slang", FGStageType::ePixel ) );

        graph.AddTask( FGTask::Raster( "Preview.Tonemap" )
            .Reads( mSceneBuffer )
            .Reads( mHdr )
            .Reads( mBloomUp[0] )
            .ColorAttachment( mOutput )
            .Executes( [this]( RasterContext& context, core::Blackboard& ) {
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ static_cast<core::i32>( mWidth ), static_cast<core::i32>( mHeight ) } )
                    .AddRenderTarget( mOutput, renderer::rhi::kColorBlack ) );
                SetViewport( context, mWidth, mHeight );
                context.SetParameters( ParametersFor( context, 3 ) );
                context.Bind( mTonemapPipeline );
                context.Draw( 3 );
                context.EndRender();
            } ) );
    }

    auto ThumbnailPasses::RegisterReadback( FrameGraph& graph ) -> void {
        mReadbackBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Preview.Readback" )
            .SetSizeBytes( core::usize{ mWidth } * mHeight * 4 )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( renderer::rhi::HeapType::eReadback ) );
        graph.AddTask( FGTask::Transfer( "Preview.Readback" )
            .CopySource( mOutput )
            .CopyDestination( mReadbackBuffer )
            .Executes( [this]( TransferContext& context, core::Blackboard& ) {
                if ( mReadback ) {
                    context.CopyTextureToBuffer( mOutput, mReadbackBuffer );
                }
            } ) );
    }

    auto ThumbnailPasses::RegisterSampledOutput( FrameGraph& graph ) -> void {
        // The ImGui consumer is outside this graph. Leave its image in sampled
        // layout after readback; the next execution starts with the graph barrier.
        // A general task: it records nothing, it only declares the transition.
        graph.AddTask( FGTask::General( "Preview.SampledOutput" )
            // Observe the readback buffer's producer so the sampled-output
            // transition follows the copy, through resource dependencies.
            .CopySource( mReadbackBuffer )
            .Reads( FGPipelineStage::ePixelShader, mOutput )
            .Executes( []( GeneralContext&, core::Blackboard& ) {
            } ) );
    }

    // Drawn at twice the size, which smooths the edges once the pictures are shrunk.
    static constexpr core::u32 kImpostorScale{ 2 };

    auto ThumbnailPasses::GetImpostorSide() const -> core::u32 {
        return mImpostor.mDescription.mGrid * mImpostor.mDescription.mViewResolution * kImpostorScale;
    }

    auto ThumbnailPasses::SetMaterials( const eastl::span<const core::Ref<material::SurfaceMaterial>> materials ) -> void {
        for ( auto& mesh: mMeshes ) {
            if ( const auto index{ mesh.mMesh->GetMeshIndex() }; index < materials.size() && materials[index] ) {
                mesh.mMaterial = materials[index];
            }
        }
    }

    auto ThumbnailPasses::RegisterImpostor( FrameGraph& graph, const asset::ImpostorDescription& description ) -> void {
        mImpostor.mDescription = description;
        const auto side{ GetImpostorSide() };

        const auto createTarget{ [&]( const core::cstr name, const rhi::Format format, const rhi::TextureUsageFlags usage ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( side )
                .SetHeight( side )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( format )
                .SetUsage( usage ) );
        } };
        const auto createReadback{ [&]( const core::cstr name ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( core::usize{ side } * side * 4 )
                .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eReadback ) );
        } };

        mImpostor.mColor = createTarget( "Impostor.Color", rhi::Format::eRGBA8_UNORM, rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopySource );
        mImpostor.mSurface = createTarget( "Impostor.Surface", rhi::Format::eRGBA8_UNORM, rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::CopySource );
        mImpostor.mDepth = createTarget( "Impostor.Depth", rhi::Format::eD32, rhi::TextureUsageFlagsBits::DepthTarget );
        mImpostor.mColorReadback = createReadback( "Impostor.ColorReadback" );
        mImpostor.mSurfaceReadback = createReadback( "Impostor.SurfaceReadback" );
        mImpostor.mFrame = graph.Create( FGBufferDescription{}
            .SetName( "Impostor.Frame" )
            .SetSizeBytes( sizeof( ImpostorBakeFrame ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Impostor.Repeat" )
            .SetMipLevels( 16.0f )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );
        mClampSampler = mSampler;
        mImpostor.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Impostor.Pictures" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( "ImpostorBake_Vert.slang", FGStageType::eVertex )
            .PushShader( "ImpostorBake_Frag.slang", FGStageType::ePixel ) );

        graph.AddTask( FGTask::Transfer( "Impostor.Upload" )
            .CopyDestination( mImpostor.mFrame )
            .Executes( [this]( TransferContext& context, core::Blackboard& ) {
                // Previews scale and move the model onto their stage; the sphere goes with it.
                const core::float3 center{ mNormalization * core::float4{ core::float3{ mSphere }, 1.0f } };

                context.UploadValue( mImpostor.mFrame, 0, ImpostorBakeFrame{
                    .mSphere = core::float4{ center, mSphere.w * glm::length( core::float3{ mNormalization[0] } ) },
                    .mGrid = mImpostor.mDescription.mGrid,
                    .mUpperHalfOnly = mImpostor.mDescription.mUpperHalfOnly ? 1u : 0u,
                } );
            } ) );

        auto task{ FGTask::Raster( "Impostor.Pictures" ) };
        DeclareGeometryReads( task );
        graph.AddTask( task
            .Reads( FGPipelineStage::eVertexShader, mImpostor.mFrame )
            .Reads( FGPipelineStage::ePixelShader, mImpostor.mFrame )
            .ColorAttachment( mImpostor.mColor )
            .ColorAttachment( mImpostor.mSurface )
            .DepthAttachment( mImpostor.mDepth )
            .Executes( [this]( RasterContext& context, core::Blackboard& ) {
                DrawImpostor( context );
            } ) );

        graph.AddTask( FGTask::Transfer( "Impostor.Readback" )
            .CopySource( mImpostor.mColor )
            .CopySource( mImpostor.mSurface )
            .CopyDestination( mImpostor.mColorReadback )
            .CopyDestination( mImpostor.mSurfaceReadback )
            .KeepAlive()
            .Executes( [this]( TransferContext& context, core::Blackboard& ) {
                context.CopyTextureToBuffer( mImpostor.mColor, mImpostor.mColorReadback );
                context.CopyTextureToBuffer( mImpostor.mSurface, mImpostor.mSurfaceReadback );
            } ) );
    }

    auto ThumbnailPasses::DrawImpostor( RasterContext& context ) -> void {
        const auto side{ static_cast<core::i32>( GetImpostorSide() ) };
        const auto picture{ static_cast<core::f32>( mImpostor.mDescription.mViewResolution * kImpostorScale ) };
        const auto grid{ static_cast<core::i32>( mImpostor.mDescription.mGrid ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ side, side } )
            .AddRenderTarget( mImpostor.mColor, rhi::kColorTransparent )
            .AddRenderTarget( mImpostor.mSurface, rhi::kColorTransparent )
            .AddDepthTarget( mImpostor.mDepth ) );
        context.Bind( mImpostor.mPipeline );

        auto parameters{ ParametersFor( context, 1 ) };
        parameters.mScene = context.GetAddress( mImpostor.mFrame );

        for ( core::i32 view{}; view < grid * grid; ++view ) {
            const auto left{ static_cast<core::f32>( view % grid ) * picture };
            const auto top{ static_cast<core::f32>( view / grid ) * picture };
            context.SetViewport( rhi::ViewportState{}
                .AddViewportAndScissorRect( rhi::Viewport{ left, left + picture, top, top + picture, 0.0f, 1.0f } ) );
            parameters.mMode = static_cast<core::u32>( view );

            for ( core::u32 index{}; index < mMeshes.size(); ++index ) {
                parameters.mDrawIndex = index;
                context.SetParameters( parameters );
                context.Draw( static_cast<core::u32>( mMeshes[index].mMesh->GetCollisionIndices().size() ) );
            }
        }

        context.EndRender();
    }

    auto ThumbnailPasses::ReadImpostor( const FGResourceManager& resources ) const -> asset::ImpostorPictures {
        const auto* color{ static_cast<const core::ubyte*>( resources.GetBufferMappedAddress( mImpostor.mColorReadback ) ) };
        const auto* surface{ static_cast<const core::ubyte*>( resources.GetBufferMappedAddress( mImpostor.mSurfaceReadback ) ) };

        if ( !color || !surface ) {
            MKT_THROW_RUNTIME_ERROR( "Impostor readback is not mapped." );
        }

        const auto bytes{ core::usize{ GetImpostorSide() } * GetImpostorSide() * 4 };
        core::f32 roughness{};

        for ( const auto& mesh: mMeshes ) {
            roughness += mesh.mMaterial->GetOpenPbr().mSpecular.mRoughness / static_cast<core::f32>( mMeshes.size() );
        }

        return asset::ImpostorPictures{
            .mDescription = mImpostor.mDescription,
            .mScale = kImpostorScale,
            .mColor = eastl::vector<core::ubyte>( color, color + bytes ),
            .mSurface = eastl::vector<core::ubyte>( surface, surface + bytes ),
            .mCenter = core::float3{ mSphere },
            .mRadius = mSphere.w,
            .mRoughness = roughness,
        };
    }

    auto ThumbnailPasses::DeclareGeometryReads( FGTask& task ) const -> void {
        task.Reads( FGPipelineStage::eVertexShader, mPaletteBuffer )
            .Reads( FGPipelineStage::eVertexShader, mSceneBuffer )
            .Reads( FGPipelineStage::ePixelShader, mSceneBuffer )
            .Reads( FGPipelineStage::eVertexShader, mDrawBuffer )
            .Reads( FGPipelineStage::ePixelShader, mDrawBuffer );

        for ( const auto& mesh: mMeshes ) {
            task.Reads( FGPipelineStage::eVertexShader, mesh.mVertices )
                .Reads( FGPipelineStage::eVertexShader, mesh.mIndices );
        }
    }

    auto ThumbnailPasses::Prepare( const ThumbnailPreviewSettings& settings, material::MaterialHandle material, bool readback ) -> void {
        // Reject an unsupported override instead of silently showing the mesh's
        // surface material. Text is routed to a glyph preview by ThumbnailRenderer.
        if ( material && !dynamic_cast<const material::SurfaceMaterial*>( material.GetPtr() ) &&
             !dynamic_cast<const material::SkyboxMaterial*>( material.GetPtr() ) &&
             !dynamic_cast<const material::PostProcessMaterial*>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "This material does not support a mesh preview." );
        }

        mSettings = settings;
        mSceneData.mPreviewOptions = { settings.mInfiniteGrid ? 1.0f : 0.0f, 0, 0, 0 };
        mOverride = eastl::move( material );
        mReadback = readback;

        const core::f32 yaw{ glm::radians( settings.mYaw ) };
        const core::f32 pitch{ glm::radians( glm::clamp( settings.mPitch, -80.0f, 80.0f ) ) };
        const core::float3 backward{ glm::sin( yaw ) * glm::cos( pitch ), glm::sin( pitch ), glm::cos( yaw ) * glm::cos( pitch ) };
        const core::f32 aspect{ static_cast<core::f32>( mWidth ) / mHeight };
        const core::f32 fieldOfView{ glm::radians( 42.0f ) };
        core::float3 target{ 0.0f, 0.9f, 0.0f };
        core::f32 distance{ glm::clamp( settings.mDistance, 2.0f, 20.0f ) };

        if ( settings.mFitMaterialSphere ) {
            // A sphere's silhouette is tangent to the view cone: sin(theta)=r/d.
            // Unlike an AABB fit, this leaves no padding at the square's sides.
            target.y = mNormalizedHalfExtent.y;
            const auto halfAngle{ glm::min( fieldOfView * 0.5f, glm::atan( glm::tan( fieldOfView * 0.5f ) * aspect ) ) };
            const auto radius{ glm::max( mNormalizedHalfExtent.x, glm::max( mNormalizedHalfExtent.y, mNormalizedHalfExtent.z ) ) };
            distance = radius / glm::sin( halfAngle ) * 1.002f;
        }
        else if ( settings.mFrameModelBounds ) {
            // Normalization places the model on the preview stage. Aim at its actual
            // center so short/wide assets do not sit at the bottom of the tile.
            target.y = mNormalizedHalfExtent.y;
            const core::float3 right{ glm::normalize( glm::cross( core::float3{ 0, 1, 0 }, backward ) ) };
            const core::float3 up{ glm::cross( backward, right ) };
            const core::f32 verticalLimit{ glm::tan( fieldOfView * 0.5f ) * 0.98f };
            const core::f32 horizontalLimit{ verticalLimit * aspect };
            distance = 0.1f;
            // Fit every bounds corner in perspective, accounting for its depth.
            // A small border keeps roof tips and wide bases away from tile edges.
            for ( core::u32 corner{}; corner < 8; ++corner ) {
                const core::float3 offset{ mNormalizedHalfExtent * core::float3{
                                                                       corner & 1u ? 1.0f : -1.0f,
                                                                       corner & 2u ? 1.0f : -1.0f,
                                                                       corner & 4u ? 1.0f : -1.0f } };
                const core::f32 depth{ glm::dot( offset, backward ) };
                distance = glm::max( distance, depth + glm::max( 0.06f,
                                                           glm::max( glm::abs( glm::dot( offset, right ) ) / horizontalLimit,
                                                               glm::abs( glm::dot( offset, up ) ) / verticalLimit ) ) );
            }
        }

        // Move the orbit and shadow target with the stage, preserving framing.
        target.y += kPreviewStageElevation;
        const core::float3 eye{ target + distance * backward };
        auto projection{ glm::perspectiveRH_ZO( fieldOfView, aspect, 0.03f, 50.0f ) };

        // The RHI already maps upward clip-space Y to top-left render targets
        // (a negative-height viewport on Vulkan). Flipping the projection again
        // reverses front faces, making single-sided previews show their interiors.
        mSceneData.mViewProjection = projection * glm::lookAtRH( eye, target, core::float3{ 0, 1, 0 } );
        mSceneData.mInverseViewProjection = glm::inverse( mSceneData.mViewProjection );
        const core::f32 azimuth{ glm::radians( settings.mLightYaw ) };
        const core::f32 elevation{ glm::radians( glm::clamp( settings.mLightElevation, 5.0f, 85.0f ) ) };
        const core::float3 light{ glm::cos( elevation ) * glm::sin( azimuth ), glm::sin( elevation ), glm::cos( elevation ) * glm::cos( azimuth ) };
        auto shadowProjection{ glm::orthoRH_ZO( -5.0f, 5.0f, -5.0f, 5.0f, 0.1f, 20.0f ) };

        // Use the same clip-space convention for the camera and shadow camera.
        mSceneData.mLightViewProjection = shadowProjection * glm::lookAtRH( target + light * 8.0f, target, core::float3{ 0, 1, 0 } );
        mSceneData.mCamera = core::float4{ eye, settings.mExposure };
        mSceneData.mLightDirection = core::float4{ light, settings.mShadows ? 1.0f : 0.0f };
        mSceneData.mLightColor = core::float4{ 1.0f, 0.96f, 0.90f, settings.mLightIntensity };
        mSceneData.mSettings = { static_cast<core::f32>( mWidth ), static_cast<core::f32>( mHeight ), settings.mEnvironmentIntensity, settings.mBackgroundBlur };

        const auto& bloom{ settings.mBloom };
        mSceneData.mBloom = { GetBloomThreshold( bloom, 1.0f ), GetBloomStrength( bloom ), bloom.mScatter, bloom.mRadius };
    }

    auto ThumbnailPasses::Upload( TransferContext& context ) -> void {
        // The stage under the model: a matte grey OpenPBR surface.
        static constexpr core::float3 kGroundColor{ 0.32f, 0.35f, 0.39f };
        static constexpr core::f32 kGroundRoughness{ 0.8f };
        // Previews of non-surface materials shade the sample mesh mid-grey.
        static constexpr core::float3 kNeutralColor{ 0.5f };

        mGraphPayload.Begin();
        for ( core::usize index{}; index < mMeshes.size(); ++index ) {
            auto& mesh{ mMeshes[index] };
            auto* physical{ dynamic_cast<material::SurfaceMaterial*>( mOverride.GetPtr() ) };
            auto& material{ physical ? *physical : *mesh.mMaterial };

            material.UpdateTextureResidency();
            material.RequestTextures();

            auto& data{ mDrawData[index] };
            data = {};
            data.mModel = mNormalization * mesh.mMesh->GetTransform();

            if ( !mesh.mJointCount ) {
                data.mModel *= mesh.mMesh->GetSkinBinding().mBindPoseTransform;
            }

            data.mNormal = glm::transpose( glm::inverse( data.mModel ) );
            data.mJointCount = mesh.mJointCount;
            data.mPalette = context.GetAddress( mPaletteBuffer ) + mesh.mPaletteOffset * sizeof( core::float4x4 );

            // A reflected instance reverses winding even though the source mesh keeps its index
            // order. Correct front-facing tests in the shaders.
            data.mMirrored = glm::determinant( core::float3x3{ data.mModel } ) < 0.0f ? 1u : 0u;

            // The same OpenPBR record the scene renderers read.
            data.mMaterial = PackMaterialInfo( material );
            PackMaterialTextures( material, data.mMaterial, [&]( material::MapType type ) -> core::i32 {
                const auto texture{ material.GetTexture( type ) };
                return texture ? static_cast<core::i32>( context.GetExternalSRV( texture ) ) : kInvalidTextureID;
            } );

            data.mMaterial.mGraph = mGraphPayload.Append( context, ( mOverride ? mOverride->GetGraph() : material.GetGraph() )->GetProgram() );
            if ( !mOverride || physical ) {
                data.mMaterial.mGraph.mConstantMask &= data.mMaterial.mGraph.mConnectedMask;
            }

            if ( mOverride && !physical ) {
                // Environment and grading previews have explicit shader modes;
                // neither should inherit textures from the sample mesh.
                auto& neutral{ data.mMaterial };
                const auto graph{ neutral.mGraph };
                neutral = {};
                neutral.mGraph = graph;
                neutral.mBaseColorWeight = { kNeutralColor, 1.0f };

                if ( const auto* sky{ dynamic_cast<const material::SkyboxMaterial*>( mOverride.GetPtr() ) } ) {
                    const bool latLong{ sky->GetType() == material::SkyboxType::eEquirectangular };
                    data.mPreview = latLong ? PreviewKind::eEquirectangular : PreviewKind::eCubeFaces;
                    data.mPreviewFactors.x = sky->GetAmbientScale();
                    constexpr material::SkyboxFace faces[]{ material::SkyboxFace::eRight, material::SkyboxFace::eLeft,
                        material::SkyboxFace::eTop, material::SkyboxFace::eBottom, material::SkyboxFace::eBack, material::SkyboxFace::eFront };

                    for ( core::u32 face{}; face < ( latLong ? 1u : 6u ); ++face ) {
                        const auto texture{ latLong ? sky->GetEquirectangular() : sky->GetFace( faces[face] ) };
                        data.mSkyFaces[face] = texture ? static_cast<core::i32>( context.GetExternalSRV( texture ) ) : kInvalidTextureID;

                        if ( texture && ( texture->GetFormat() == renderer::rhi::Format::eRGBA8_UNORM || texture->GetFormat() == renderer::rhi::Format::eBGRA8_UNORM ) ) {
                            data.mSkyUnormFaces |= 1u << face;
                        }
                    }
                }
                else if ( const auto* post{ dynamic_cast<const material::PostProcessMaterial*>( mOverride.GetPtr() ) } ) {
                    data.mPreview = PreviewKind::ePostProcess;
                    data.mPreviewTint = post->GetTintColor();
                    data.mPreviewFactors = { 0.0f, 0.0f, post->GetContrast(), post->GetSaturation() };
                }
            }

            FinishMaterialInfo( data.mMaterial );
            data.mVertices = context.GetAddress( mesh.mVertices );
            data.mIndices = context.GetAddress( mesh.mIndices );
        }

        auto& ground{ mDrawData.back() };
        ground = {};
        ground.mModel = glm::translate( core::float4x4{ 1.0f }, core::float3{ 0, kPreviewStageElevation, 0 } );
        ground.mPreview = PreviewKind::eGround;
        ground.mMaterial.mBaseColorWeight = { kGroundColor, 1.0f };
        ground.mMaterial.mSurface.y = kGroundRoughness;
        FinishMaterialInfo( ground.mMaterial );

        const auto programAddress{ mGraphPayload.Prepare( context, mDrawBuffer, mDrawData.size() * sizeof( DrawData ) ) };
        for ( auto& draw: mDrawData ) {
            if ( draw.mMaterial.mGraph.mProgram ) {
                draw.mMaterial.mGraph.mProgram += programAddress - 1;
            }
        }
        context.UploadValue( mSceneBuffer, 0, mSceneData );
        context.Upload( mDrawBuffer, 0, mDrawData.data(), mDrawData.size() * sizeof( DrawData ) );
        mGraphPayload.Upload( context, mDrawBuffer, mDrawData.size() * sizeof( DrawData ) );
        context.Upload( mPaletteBuffer, 0, mPalettes.data(), mPalettes.size() * sizeof( core::float4x4 ) );
    }

    auto ThumbnailPasses::RegisterPrefilter( FrameGraph& graph ) -> void {
        mClampSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Preview.Clamp" )
            .SetMipLevels( static_cast<core::f32>( kPrefilterMipCount - 1 ) )
            .SetFilter( renderer::rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge ) );

        // Use ForwardRenderer's cubemap area-mip shader and shared GGX convolution.
        const auto source{ graph.Create( FGTextureDescription{}
            .SetName( "Preview.EnvironmentCube" )
            .SetWidth( 1024 )
            .SetHeight( 1024 )
            .SetMipCount( 11 )
            .SetDimensions( renderer::rhi::TextureDimension::eTextureCube )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::CopyDest | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource ) ) };

        const auto scratch{ graph.Create( FGTextureDescription{}
            .SetName( "Preview.EnvironmentScratch" )
            .SetWidth( 1024 )
            .SetHeight( 1024 )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::CopySource ) ) };

        auto description{ FGPipelineDescription{}
            .SetName( "Preview.EnvironmentCube" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eRGBA32_FLOAT )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex ) };

        auto projectionDescription{ description };
        projectionDescription.PushShader( "ThumbnailEnvironmentCube_Frag.slang", FGStageType::ePixel );

        const auto projection{ graph.Create( projectionDescription ) };
        description
            .SetName( "Preview.EnvironmentMips" )
            .PushShader( "SkyboxMip_Frag.slang", FGStageType::ePixel );
        
        const auto mipPipeline{ graph.Create( description ) };
        // Render each face, then copy it in a separate pass. The graph orders
        // scratch reuse and completes each cube mip before the next one samples it.
        for ( core::u32 mip{}; mip < 11; ++mip ) {
            const core::u32 size{ 1024u >> mip };

            for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                auto task{ FGTask::Raster( string::Format( "Preview.EnvironmentMip{}_Face{}_Render", mip, face ) ) };

                if ( mip == 0 ) {
                    task.Reads( mSceneBuffer );
                }
                else {
                    task.Reads( source );
                }

                task.ColorAttachment( scratch );

                graph.AddTask( task.Executes( [this, source, scratch, projection, mipPipeline, mip, face, size]( RasterContext& context, core::Blackboard& ) {
                    context.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ static_cast<core::i32>( size ), static_cast<core::i32>( size ) } )
                        .AddRenderTarget( scratch, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear ) );
                    SetViewport( context, size, size );

                    if ( mip == 0 ) {
                        auto parameters{ ParametersFor( context, 6 ) };
                        parameters.mDrawIndex = face;
                        context.SetParameters( parameters );
                        context.Bind( projection );
                    }
                    else {
                        struct MipParameters {
                            core::u32 mCube;
                            core::u32 mSampler;
                            core::u32 mLevel;
                            core::u32 mFace;
                            core::u32 mSourceSize;
                            core::u32 mDestinationSize;
                        };
                        const MipParameters parameters{
                            .mCube = context.GetSRV( source ),
                            .mSampler = context.GetSampler( mSampler ),
                            .mLevel = mip - 1,
                            .mFace = face,
                            .mSourceSize = size * 2,
                            .mDestinationSize = size,
                        };
                        context.SetParameters( parameters );
                        context.Bind( mipPipeline );
                    }

                    context.Draw( 3 );
                    context.EndRender();
                } ) );

                graph.AddTask( FGTask::Transfer( string::Format( "Preview.EnvironmentMip{}_Face{}_Copy", mip, face ) )
                    .CopySource( scratch )
                    .CopyDestination( source )
                    .Executes( [source, scratch, mip, face, size]( TransferContext& context, core::Blackboard& ) {
                        context.CopyTexture( scratch, renderer::rhi::TextureSlice{ .mWidth = size, .mHeight = size }, source, renderer::rhi::TextureSlice{ 
                                .mWidth = size, 
                                .mHeight = size, 
                                .mMipLevel = mip, 
                                .mArrayLayer = face 
                            } );
                    } ) );
            }
        }

        mPrefilter = graph.Create( FGTextureDescription{}
            .SetName( "Preview.Prefilter" )
            .SetWidth( kPrefilterSize )
            .SetHeight( kPrefilterSize )
            .SetMipCount( kPrefilterMipCount )
            .SetDimensions( renderer::rhi::TextureDimension::eTextureCube )
            .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource ) );

        mPrefilterPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Preview.Prefilter" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .PushShader( "ThumbnailFullscreen_Vert.slang", FGStageType::eVertex )
            .PushShader( "ThumbnailPrefilter_Frag.slang", FGStageType::ePixel ) );

        graph.AddTask( FGTask::Raster( "Preview.Prefilter" )
            .Reads( mSceneBuffer )
            .Reads( source )
            .ColorAttachment( mPrefilter )
            .Executes( [this, source]( RasterContext& context, core::Blackboard& ) {
                auto parameters{ ParametersFor( context, 6 ) };
                parameters.mPrefilter = context.GetSRV( source );
                parameters.mPrefilterMipCount = kPrefilterMipCount;

                for ( core::u32 mip{}; mip < kPrefilterMipCount; ++mip ) {
                    const core::u32 size{ kPrefilterSize >> mip };
                    parameters.mColor = mip;

                    for ( core::u32 face{}; face < rhi::kMaxCubeFaces; ++face ) {
                        parameters.mDrawIndex = face;
                        context.BeginRender( RenderBeginDescription{}
                            .SetRenderArea( renderer::rhi::Rect{ static_cast<core::i32>( size ), static_cast<core::i32>( size ) } )
                            .AddRenderTarget( mPrefilter, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear, face, mip ) );

                        SetViewport( context, size, size );

                        context.SetParameters( parameters );
                        context.Bind( mPrefilterPipeline );

                        context.Draw( 3 );
                        context.EndRender();
                    }
                }
            } ) );
    }

    auto ThumbnailPasses::ParametersFor( RasterContext& context, core::u32 mode ) const -> Parameters {
        Parameters parameters{};
        parameters.mScene = context.GetAddress( mSceneBuffer );
        parameters.mSampler = context.GetSampler( mSampler );
        parameters.mClampSampler = context.GetSampler( mClampSampler );
        parameters.mMode = mode;

        // Passes over the whole picture draw no meshes.
        if ( mode == 0 || mode == 1 ) {
            parameters.mDraws = context.GetAddress( mDrawBuffer );
        }

        if ( mode == 0 || mode == 2 ) {
            parameters.mPrefilter = context.GetSRV( mPrefilter );
            parameters.mPrefilterMipCount = kPrefilterMipCount;
        }

        if ( mode == 0 ) {
            parameters.mShadow = context.GetSRV( mShadow );

            for ( core::usize table{}; table < mOpenPbrTables.mTables.size(); ++table ) {
                parameters.mOpenPbrTables[table] = context.GetSRV( mOpenPbrTables.mTables[table] );
            }

            parameters.mOpenPbrSampler = context.GetSampler( mOpenPbrTables.mSampler );
        }

        if ( mode == 3 ) {
            parameters.mColor = context.GetSRV( mHdr );
            parameters.mBloom = context.GetSRV( mBloomUp[0] );
        }

        if ( mSettings.mEnvironment ) {
            parameters.mEnvironment = static_cast<core::i32>( context.GetExternalSRV( mSettings.mEnvironment ) );
        }

        return parameters;
    }

    auto ThumbnailPasses::DrawMeshes( RasterContext& context, bool shadow ) -> void {
        auto parameters{ ParametersFor( context, shadow ? 1 : 0 ) };

        // Ground and opaque/masked geometry establish depth before transparent
        // surfaces. Transparent meshes are sorted back-to-front by mesh center.
        if ( !shadow && mSettings.mGround ) {
            parameters.mDrawIndex = static_cast<core::u32>( mMeshes.size() );
            context.SetParameters( parameters );
            context.Bind( mOpaquePipeline );
            context.Draw( 6 );
        }

        eastl::vector<core::u32> transparent{};

        for ( core::u32 index{}; index < mMeshes.size(); ++index ) {
            // Blended meshes draw after the opaque ones, but still cast ( hashed ) shadows.
            if ( !shadow && mDrawData[index].mMaterial.mAlphaMode == static_cast<core::u32>( material::AlphaMode::eBlend ) ) {
                transparent.push_back( index );
                continue;
            }

            parameters.mDrawIndex = index;
            context.SetParameters( parameters );
            context.Bind( shadow ? mShadowPipeline : mOpaquePipeline );
            context.Draw( static_cast<core::u32>( mMeshes[index].mMesh->GetCollisionIndices().size() ) );
        }

        const core::float3 eye{ mSceneData.mCamera };
        eastl::sort( transparent.begin(), transparent.end(), [&]( core::u32 left, core::u32 right ) {
            const core::float3 a{ mNormalization * core::float4{ mMeshes[left].mCenter, 1.0f } };
            const core::float3 b{ mNormalization * core::float4{ mMeshes[right].mCenter, 1.0f } };
            return glm::dot( a - eye, a - eye ) > glm::dot( b - eye, b - eye );
        } );

        for ( const core::u32 index: transparent ) {
            parameters.mDrawIndex = index;
            context.SetParameters( parameters );
            context.Bind( mTransparentPipeline );
            context.Draw( static_cast<core::u32>( mMeshes[index].mMesh->GetCollisionIndices().size() ) );
        }
    }

    auto ThumbnailPasses::SetViewport( RasterContext& context, core::u32 width, core::u32 height ) const -> void {
        context.SetViewport( renderer::rhi::ViewportState{}
            .AddViewportAndScissorRect( renderer::rhi::Viewport{ as<core::f32>( width ), as<core::f32>( height ) } ) );
    }

    auto ThumbnailPasses::GetOutput() const -> FGTextureHandle {
        return mOutput;
    }

    auto ThumbnailPasses::ReadImage( const FGResourceManager& resources ) const -> asset::ImageHandle {
        const void* bytes{ resources.GetBufferMappedAddress( mReadbackBuffer ) };

        if ( !bytes ) {
            MKT_THROW_RUNTIME_ERROR( "GPU preview readback is not mapped." );
        }

        auto image{ asset::ImageHandle::New() };
        image->mWidth = mWidth;
        image->mHeight = mHeight;
        image->mChannels = 4;
        image->mFormat = asset::ImageFormat::eRGBA8_UINT;
        image->mBufferSpan = memory::BufferSpanHandle::New( bytes, core::usize{ mWidth } * mHeight * 4 );
        return image;
    }
}// namespace mikoto::renderer
