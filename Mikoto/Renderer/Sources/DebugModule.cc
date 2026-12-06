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

#include <array>
#include <cmath>

#include <EASTL/utility.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/optional.h>
#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/LocalizationService.hh>
#include <Core/SystemStats.hh>
#include <Core/TimeService.hh>

#include <Assets/Utility.hh>
#include <Assets/FontFactory.hh>

#include <Text/TextLayout.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/AssetRegistryService.hh>

#include <Animation/Animator.hh>
#include <Animation/Skeleton.hh>
#include <Animation/AnimationSystem.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/DebugModule.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/Scene.hh>
#include <Scene/Component.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::asset;
    using namespace mikoto::renderer::rhi;

    // ozz sample: InitPostureRendering's bone mesh and BoneShader's parent/child frame.
    // https://github.com/guillaumeblanc/ozz-animation/blob/master/samples/framework/internal/renderer_impl.cc#L267
    // https://github.com/guillaumeblanc/ozz-animation/blob/master/samples/framework/internal/shader.cc#L518
    static auto BuildBoneMesh() -> std::array<float4, 24> {
        const std::array<float4, 6> positions{
            float4{ 1, 0, 0, 1 }, float4{ .2f, .1f, .1f, 1 },
            float4{ .2f, .1f, -.1f, 1 }, float4{ .2f, -.1f, -.1f, 1 },
            float4{ .2f, -.1f, .1f, 1 }, float4{ 0, 0, 0, 1 }
        };
        constexpr std::array<u32, 24> indices{ 0, 2, 1, 5, 1, 2, 0, 3, 2, 5, 2, 3,
            0, 4, 3, 5, 3, 4, 0, 1, 4, 5, 4, 1 };
        std::array<float4, 24> vertices{};

        for ( usize index{}; index < indices.size(); ++index ) {
            vertices[index] = positions[indices[index]];
        }

        return vertices;
    }

    static auto BuildArmatureBone( const float4x4& parent, const float4x4& child,
        const float4x4& world, const float4& color, ArmatureBone& bone ) -> bool {
        const float3 direction{ child[3] - parent[3] };
        const f32 length{ glm::length( direction ) };

        if ( length <= 1e-7f ) {
            return false;
        }

        // Use the less parallel parent axis, as ozz does, to avoid a collapsed bone frame.
        const float3 binormal{ glm::abs( glm::dot( float3{ parent[2] }, direction ) ) <
                glm::abs( glm::dot( float3{ parent[0] }, direction ) ) ? parent[2] : parent[0] };
        const auto side{ glm::cross( binormal, direction ) };

        if ( glm::dot( side, side ) <= 1e-14f ) {
            return false;
        }

        const auto y{ length * glm::normalize( side ) };
        const auto z{ length * glm::normalize( glm::cross( direction, y ) ) };
        bone = { world * float4{ direction, 0 }, world * float4{ y, 0 },
            world * float4{ z, 0 }, world * float4{ float3{ parent[3] }, 1 }, color };
        return true;
    }

    DebugModule::DebugModule( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto DebugModule::SetMultisampling( rhi::Multisampling multisampling ) -> void {
    }

    auto DebugModule::SetGeometryManager( GeometryCullModule& geometry ) -> void {
        mGeometry = &geometry;
    }

    auto DebugModule::SetOverdrawDebugViewEnabled( bool enabled ) -> void {
        mOverdrawDebugViewEnabled = enabled;
    }

    auto DebugModule::RegisterOverdrawDebugView( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<OverdrawDebugViewData>() };
        const auto dimensions{ rhi::InferDimensions( mResolution ) };
        info.mCountImage = graph.Create( FGTextureDescription{}
            .SetName( "Overdraw_Count" )
            .SetWidth( dimensions.first )
            .SetHeight( dimensions.second )
            .SetFormat( rhi::Format::eR32_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        info.mColorImage = graph.Create( FGTextureDescription{}
            .SetName( "Overdraw_Heatmap" )
            .SetWidth( dimensions.first )
            .SetHeight( dimensions.second )
            .SetFormat( rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        // Add one per surviving fragment instead of accumulating opacity. R32F
        // keeps useful layer counts exact; no contended per-pixel atomics are needed.
        const rhi::BlendState additive{
            .mEnabled = true,
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mColorOperation = rhi::BlendOperation::eAdd,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
            .mAlphaOperation = rhi::BlendOperation::eAdd,
        };

        info.mCountPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Overdraw_Count_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetAlphaBlendState( additive )
            .AddColorFormat( rhi::Format::eR32_FLOAT )
            .PushShader( "ZPass_Vert.slang", FGStageType::eVertex )
            .PushShader( "Overdraw_Frag.slang", FGStageType::ePixel ) );

        info.mResolvePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Overdraw_Resolve_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "OverdrawResolve_Frag.slang", FGStageType::ePixel ) );

        graph.RegisterPass(
            "Overdraw_Count",
            FGPassType::eGraphics,
            []( FGNodeBuilder &builder, core::Blackboard &b ) {
                const auto &geometry{ b.Get<GeometryCullModuleInfo>() };
                builder.UseResource( b.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                for ( auto buffer: { geometry.mGeometryBuffer, geometry.mAttributeBuffer,
                          geometry.mSkinningBuffer, geometry.mSkinningCacheBuffer } ) {
                    builder.UseResource( buffer, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                }

                builder.UseResource( geometry.mMaterialsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mIndexBuffer, FGPipelineStage::eIndexBuffer, FGResourceAccess::eRead );

                if ( geometry.mIndirectCountBuffer.mHandle ) {
                    builder.UseResource( geometry.mCompactedIndirectBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
                    builder.UseResource( geometry.mIndirectCountBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
                }
                else {
                    builder.UseResource( geometry.mIndirectBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
                }
                builder.UseResource( b.Get<OverdrawDebugViewData>().mCountImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                if ( !mOverdrawDebugViewEnabled || !mGeometry ) {
                    return;
                }

                const auto &data{ b.Get<OverdrawDebugViewData>() };
                const auto &geometry{ b.Get<GeometryCullModuleInfo>() };

                // Matches ZPass_Vert and Overdraw_Frag. Deformation, winding and
                // UV handling remain consistent with ordinary mesh rendering.
                struct Parameters {
                    core::u64 mGeometry{};
                    core::u64 mSkinning{};
                    core::u64 mAttributes{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mSampler{};
                } parameters{
                    .mGeometry = ctx.GetDeviceBufferAddress( geometry.mGeometryBuffer ),
                    .mSkinning = ctx.GetDeviceBufferAddress( geometry.mSkinningBuffer ),
                    .mAttributes = ctx.GetDeviceBufferAddress( geometry.mAttributeBuffer ),
                    .mCamera = ctx.GetDeviceBufferAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = ctx.GetDeviceBufferAddress( geometry.mMaterialsBuffer ),
                    .mSampler = ctx.PushSampler( geometry.mMaterialSampler ),
                };

                const auto dimensions{ rhi::InferDimensions( mResolution ) };
                
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( data.mCountImage, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );
                ctx.SetViewportState( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );
                
                ctx.BindPipeline( data.mCountPipeline );
                ctx.PushConstants( parameters );
                
                ctx.DrawIndexedIndirect( DrawIndexedIndirectState{}
                    .SetIndexBuffer( geometry.mIndexBuffer )
                    .SetBuffer( geometry.mIndirectCountBuffer.mHandle ? geometry.mCompactedIndirectBuffer : geometry.mIndirectBuffer )
                    .SetCountBuffer( geometry.mIndirectCountBuffer )
                    .SetCountOffset( kGeometryAllCount * sizeof( core::u32 ) )
                    .SetDrawCount( geometry.mDrawCount ) );
                
                ctx.EndRender();
            } );

        graph.RegisterPass<OverdrawDebugViewData>(
            "Overdraw_Resolve",
            FGPassType::eGraphics,
            []( FGNodeBuilder &builder, OverdrawDebugViewData &data ) {
                builder.UseResource( data.mCountImage, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( data.mColorImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this]( CommandContext &ctx, core::Blackboard &b ) {
                if ( !mOverdrawDebugViewEnabled || !mGeometry ) {
                    return;
                }

                const auto &data{ b.Get<OverdrawDebugViewData>() };
                struct Parameters {
                    core::u32 mCounts{};
                } parameters{
                    .mCounts = ctx.PushSRV( data.mCountImage ),
                };
                const auto dimensions{ rhi::InferDimensions( mResolution ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( data.mColorImage, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );

                ctx.SetViewportState( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                ctx.BindPipeline( data.mResolvePipeline );
                
                ctx.PushConstants( parameters );
                ctx.Draw( 3 );
                
                ctx.EndRender();
            } );
    }

    auto DebugModule::SetMeshletDebugViewEnabled( bool enabled, bool useMeshShader ) -> void {
        mMeshletDebugViewEnabled = enabled;
        mUseMeshShaderDebugView = useMeshShader;
    }

    auto DebugModule::RegisterMeshletDebugView( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<MeshletDebugViewData>() };

        // Selecting/leaving this diagnostic rebuilds the graph. Normal rendering
        // keeps neither these attachments nor the two diagnostic pipelines alive.
        if ( !mMeshletDebugViewEnabled ) {
            return;
        }

        const auto dimensions{ rhi::InferDimensions( mResolution ) };
        info.mColorImage = graph.Create( FGTextureDescription{}
            .SetName( "Meshlets_Color" )
            .SetWidth( dimensions.first )
            .SetHeight( dimensions.second )
            .SetFormat( rhi::Format::eRGBA8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        info.mDepthImage = graph.Create( FGTextureDescription{}
            .SetName( "Meshlets_Depth" )
            .SetWidth( dimensions.first )
            .SetHeight( dimensions.second )
            .SetFormat( rhi::Format::eD32 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget ) );

        auto pipeline{ FGPipelineDescription{}
            .SetName( "Meshlets_Indexed_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( "MeshletDebug_Vert.slang", FGStageType::eVertex )
            .PushShader( "MeshletDebug_Frag.slang", FGStageType::ePixel ) };
        info.mIndexedPipeline = graph.Create( pipeline );
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const bool meshShadersAvailable{ device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) &&
            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::MeshShaders ) };

        const bool useHardwareMesh{ meshShadersAvailable && mUseMeshShaderDebugView };
        MeshletCullingMode cullingMode{ MeshletCullingMode::eCompute };
        if ( const auto *registry{ core::CVarRegistry::GetPtr() } ) {
            const auto mode{ registry->GetValue<eastl::string>( "meshlet_culling", eastl::string{ "compute" } ) };
            if ( mode == "off" ) {
                cullingMode = MeshletCullingMode::eDisabled;
            }
            else if ( mode == "task" && device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::TaskShaders ) &&
                      device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::TaskShaders ) ) {
                cullingMode = MeshletCullingMode::eTask;
            }
        }
        if ( useHardwareMesh && mGeometry ) {
            mGeometry->RegisterMeshletCullPass( graph, cullingMode );
        }

        if ( useHardwareMesh ) {
            pipeline.mShaders.erase( FGStageType::eVertex );
            pipeline.SetName( "Meshlets_MeshShader_Pipeline" );
            pipeline.PushShader( cullingMode == MeshletCullingMode::eTask ? "MeshletDebug_TaskMesh.slang" : "MeshletDebug_Mesh.slang", FGStageType::eMesh );
            if ( cullingMode == MeshletCullingMode::eTask ) {
                pipeline.PushShader( "MeshletCull_Task.slang", FGStageType::eTask );
            }
            info.mMeshPipeline = graph.Create( pipeline );
        }

        graph.RegisterPass(
            "Meshlets_Debug",
            FGPassType::eGraphics,
            [useHardwareMesh, cullingMode]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &geometry{ blackboard.Get<GeometryCullModuleInfo>() };
                const auto &data{ blackboard.Get<MeshletDebugViewData>() };
                const auto declareGeometry{ [&]( FGPipelineStage stage ) {
                    for ( auto buffer: { geometry.mGeometryBuffer, geometry.mAttributeBuffer,
                              geometry.mSkinningBuffer, geometry.mSkinningCacheBuffer } ) {
                        builder.UseResource( buffer, stage, FGResourceAccess::eRead );
                    }

                    builder.UseResource( blackboard.Get<CameraModuleInfo>().mCameraData, stage, FGResourceAccess::eRead );
                } };
                declareGeometry( FGPipelineStage::eVertexShader );

                if ( useHardwareMesh ) {
                    declareGeometry( FGPipelineStage::eMeshShader );
                    builder.UseResource( geometry.mMeshletBuffer, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
                    builder.UseResource( geometry.mIndirectBuffer, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
                    if ( cullingMode == MeshletCullingMode::eCompute ) {
                        builder.UseResource( geometry.mVisibleMeshlets, FGPipelineStage::eMeshShader, FGResourceAccess::eRead );
                        builder.UseResource( geometry.mVisibleMeshlets, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
                    }
                    else if ( cullingMode == MeshletCullingMode::eTask ) {
                        declareGeometry( FGPipelineStage::eTaskShader );
                        for ( auto buffer: { geometry.mMeshletBuffer, geometry.mIndirectBuffer, geometry.mMeshletCullFrame } ) {
                            builder.UseResource( buffer, FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
                        }
                        if ( geometry.mOcclusionFrameBuffer.mHandle ) {
                            builder.UseResource( geometry.mOcclusionFrameBuffer, FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
                            for ( core::u32 level{}; level < geometry.mHiZLevelCount; ++level ) {
                                builder.UseResource( geometry.mHiZLevels[level], FGPipelineStage::eTaskShader, FGResourceAccess::eRead );
                            }
                        }
                    }
                }

                builder.UseResource( geometry.mMeshletBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mMaterialsBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( geometry.mIndirectBuffer, FGPipelineStage::eIndirectArgument, FGResourceAccess::eRead );
                builder.UseResource( geometry.mIndexBuffer, FGPipelineStage::eIndexBuffer, FGResourceAccess::eRead );
                builder.UseResource( data.mColorImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                builder.UseResource( data.mDepthImage, FGPipelineStage::eDepthTarget, FGResourceAccess::eWrite );
            },
            [this, useHardwareMesh]( CommandContext &context, core::Blackboard &blackboard ) {
                if ( !mMeshletDebugViewEnabled || !mGeometry ) {
                    return;
                }

                const auto &data{ blackboard.Get<MeshletDebugViewData>() };
                const auto &geometry{ blackboard.Get<GeometryCullModuleInfo>() };
                const bool useMeshShader{ useHardwareMesh };
                // Shared with MeshletDebug_Helpers.slang; arena-relative metadata
                // is resolved against the current storage after any growth/repack.
                MeshletDrawParameters parameters{
                    .mGeometry = context.GetDeviceBufferAddress( geometry.mGeometryBuffer ),
                    .mSkinning = context.GetDeviceBufferAddress( geometry.mSkinningBuffer ),
                    .mAttributes = context.GetDeviceBufferAddress( geometry.mAttributeBuffer ),
                    .mCamera = context.GetDeviceBufferAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = context.GetDeviceBufferAddress( geometry.mMaterialsBuffer ),
                    .mDrawCommands = context.GetDeviceBufferAddress( geometry.mIndirectBuffer ),
                    .mSampler = context.PushSampler( geometry.mMaterialSampler ),
                };

                const auto dimensions{ rhi::InferDimensions( mResolution ) };
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( data.mColorImage, rhi::Color{ 0.02f, 0.02f, 0.025f, 1.0f }, rhi::LoadOp::eClear )
                    .AddDepthTarget( data.mDepthImage, rhi::LoadOp::eClear ) );
                context.SetViewportState( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );
                context.BindPipeline( useMeshShader ? data.mMeshPipeline : data.mIndexedPipeline );

                if ( useMeshShader ) {
                    constexpr core::u32 taskGroupSize{ 32 };
                    for ( const auto &batch: geometry.mMeshletCullBatches ) {
                        context.PushConstants( batch.mParameters );
                        if ( batch.mParameters.mCullMode == core::as<core::u32>( MeshletCullingMode::eCompute ) ) {
                            context.DispatchMeshIndirect( geometry.mVisibleMeshlets, batch.mStreamOffset );
                        }
                        else if ( batch.mParameters.mCullMode == core::as<core::u32>( MeshletCullingMode::eTask ) ) {
                            context.DispatchMesh( ( batch.mParameters.mJobCount + taskGroupSize - 1 ) / taskGroupSize, 1, 1 );
                        }
                        else {
                            context.DispatchMesh( batch.mParameters.mJobCount, 1, 1 );
                        }
                    }
                    context.EndRender();
                    return;
                }

                const auto meshletArena{ context.GetDeviceBufferAddress( geometry.mMeshletBuffer ) };

                for ( const auto &draw: mGeometry->GetMeshletDebugDraws() ) {
                    const auto meshBase{ meshletArena + draw.mMeshletOffset };
                    parameters.mMeshlets = meshBase + draw.mMeshlets.mDescriptions;
                    parameters.mMeshletVertices = meshBase + draw.mMeshlets.mVertices;
                    parameters.mMeshletTriangles = meshBase + draw.mMeshlets.mTriangles;
                    parameters.mTriangleMeshletIds = meshBase + draw.mMeshlets.mTriangleMeshletIds;
                    parameters.mDrawIndex = draw.mDrawIndex;
                    parameters.mFirstInstance = draw.mFirstInstance;
                    parameters.mColorSeed = draw.mColorSeed;

                    context.PushConstants( parameters );
                    context.DrawIndexedIndirect( DrawIndexedIndirectState{}
                        .SetIndexBuffer( geometry.mIndexBuffer )
                        .SetBuffer( geometry.mIndirectBuffer )
                        .SetFirstDraw( draw.mDrawIndex )
                        .SetDrawCount( 1 ) );
                }

                context.EndRender();
            } );
    }

    auto DebugModule::SetScene( const scene::Scene* scene ) -> void {
        if ( mScene != scene ) {
            mArmatureModels.clear();
            mArmatureBones.clear();
        }

        mScene = scene;
    }

    auto DebugModule::SetArmatureMode( ArmatureDebugMode mode ) -> void {
        if ( mArmatureMode == mode ) {
            return;
        }

        mArmatureMode = mode;

        if ( mode == ArmatureDebugMode::eDisabled ) {
            mArmatureModels.clear();
            mArmatureBones.clear();
        }
    }

    MKT_NODISCARD static auto GetDeformBoneParents( eastl::span<const core::i16> parents,
        eastl::span<const core::u8> deformJoints ) -> eastl::vector<core::i32> {
        eastl::vector<core::i32> boneParents( parents.size(), -1 );

        for ( core::usize joint{}; joint < parents.size(); ++joint ) {
            if ( !deformJoints[joint] ) {
                continue;
            }

            core::i32 ancestor{ parents[joint] };

            while ( ancestor >= 0 && !deformJoints[ancestor] ) {
                ancestor = parents[ancestor];
            }

            if ( ancestor < 0 ) {
                continue;
            }

            // Preserve intermediate joints between deforming bones. Scene/unit
            // ancestors above the deforming root remain in pose evaluation only.
            for ( auto child{ core::as<core::i32>( joint ) }; child != ancestor; child = parents[child] ) {
                boneParents[child] = parents[child];
            }
        }

        return boneParents;
    }

    auto DebugModule::GetArmatureBoneParents( const asset::ModelHandle &model ) -> const eastl::vector<eastl::vector<core::i32>> & {
        const auto [entry, inserted]{ mArmatureModels.try_emplace( model.GetPtr() ) };
        auto &cached{ entry->second };
        cached.mUsedThisFrame = true;

        if ( !inserted ) {
            return cached.mBoneParents;
        }

        cached.mModel = model;
        cached.mBoneParents.resize( model->GetRigs().size() );
        eastl::vector<eastl::vector<core::u8>> deformJoints( model->GetRigs().size() );

        for ( core::u32 rig{}; rig < deformJoints.size(); ++rig ) {
            const auto *skeleton{ model->GetSkeleton( rig ) };
            const auto *ozz{ skeleton ? skeleton->GetOzzSkeleton() : nullptr };

            if ( ozz ) {
                deformJoints[rig].resize( ozz->num_joints() );
            }
        }

        // Ozz also evaluates imported mesh nodes and control roots. Draw the
        // hierarchy connecting joints that actually influence the skin, excluding
        // synthetic rigid-attachment bindings. The palette index must first map
        // through this mesh's binding into its rig-local Ozz joint index.
        // https://github.khronos.org/glTF-Tutorials/gltfTutorial/gltfTutorial_020_Skins.html#the-skinning-joints-and-weights
        // This vertex scan is debug-only, once per immutable model and view cache.
        constexpr core::u32 influencesPerVector{ 4 };
        constexpr core::u32 influenceCount{ influencesPerVector * 2 };

        for ( core::usize meshIndex{}; meshIndex < model->GetMeshNodeCount(); ++meshIndex ) {
            const auto &mesh{ model->GetMeshNode( meshIndex ) };
            const auto &binding{ mesh.GetSkinBinding() };

            if ( binding.mIsRigidAttachment || binding.mRigIndex >= deformJoints.size() ) {
                continue;
            }

            auto &used{ deformJoints[binding.mRigIndex] };

            for ( const auto &vertex: mesh.GetSkinningVertices() ) {
                for ( core::u32 influence{}; influence < influenceCount; ++influence ) {
                    const auto component{ influence % influencesPerVector };
                    const auto paletteJoint{ influence < influencesPerVector ? vertex.mJoints0[component] : vertex.mJoints1[component] };
                    const auto weight{ influence < influencesPerVector ? vertex.mWeights0[component] : vertex.mWeights1[component] };

                    if ( weight <= 0.0f || paletteJoint >= binding.mJoints.size() ) {
                        continue;
                    }

                    const auto joint{ binding.mJoints[paletteJoint].mSkeletonJoint };

                    if ( joint < used.size() ) {
                        used[joint] = 1;
                    }
                }
            }
        }

        for ( core::u32 rig{}; rig < deformJoints.size(); ++rig ) {
            const auto *skeleton{ model->GetSkeleton( rig ) };
            const auto *ozz{ skeleton ? skeleton->GetOzzSkeleton() : nullptr };

            if ( ozz ) {
                const auto parents{ ozz->joint_parents() };
                cached.mBoneParents[rig] = GetDeformBoneParents( { parents.data(), parents.size() }, deformJoints[rig] );
            }
        }

        return cached.mBoneParents;
    }

    auto DebugModule::GatherArmatures() -> void {
        mArmatureBones.clear();
        auto* animations{ animation::AnimationSystem::GetPtr() };

        if ( !mScene || !animations || mArmatureMode == ArmatureDebugMode::eDisabled ) {
            return;
        }

        for ( auto &[model, cached]: mArmatureModels ) {
            cached.mUsedThisFrame = false;
        }

        // Draw each animator's rigs once. Submeshes already share these model-space poses.
        for ( const auto [entity, tag, transform, component]:
            mScene->GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::AnimatorComponent>().each() ) {
            const auto* animator{ animations->GetAnimator( component.GetAnimatorID() ) };

            if ( !tag.IsActive() || !animator || !animator->GetModel() ) {
                continue;
            }

            if ( mArmatureBones.size() == kMaxArmatureBones ) {
                break;
            }

            const auto model{ animator->GetModel() };
            const auto &rigParents{ GetArmatureBoneParents( model ) };
            const float4 color{ 0.78f, 0.86f, 0.94f, 1 };

            for ( u32 rig{}; rig < model->GetRigs().size(); ++rig ) {
                if ( mArmatureBones.size() == kMaxArmatureBones ) {
                    break;
                }

                const auto &parents{ rigParents[rig] };
                const auto& pose{ animator->GetJointModelMatrices( rig ) };

                for ( usize joint{}; joint < parents.size() && joint < pose.size(); ++joint ) {
                    const auto parent{ parents[joint] };

                    if ( parent < 0 || static_cast<usize>( parent ) >= pose.size() ) {
                        continue;
                    }

                    ArmatureBone bone{};

                    if ( BuildArmatureBone( pose[parent], pose[joint], transform.GetWorldTransform(), color, bone ) ) {
                        if ( mArmatureBones.size() == kMaxArmatureBones ) {
                            break;
                        }

                        mArmatureBones.push_back( bone );
                    }
                }
            }
        }

        for ( auto entry{ mArmatureModels.begin() }; entry != mArmatureModels.end(); ) {
            if ( !entry->second.mUsedThisFrame ) {
                entry = mArmatureModels.erase( entry );
            }
            else {
                ++entry;
            }
        }
    }

    auto DebugModule::RegisterArmaturePass( FrameGraph& graph ) -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };
        const auto vertices{ graph.Create( FGBufferDescription{}
            .SetName( "Armature_BoneMesh" )
            .SetSizeBytes( 24 * sizeof( float4 ) )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) ) };

        const auto bones{ graph.Create( FGBufferDescription{}
            .SetName( "Armature_Instances" )
            .SetSizeBytes( kMaxArmatureBones * sizeof( ArmatureBone ) )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopyDest ) ) };

        // A private depth buffer keeps bones in front of the model while preserving their own depth order.
        const auto depth{ graph.Create( FGTextureDescription{}
            .SetName( "Armature_Depth" )
            .SetWidth( width )
            .SetHeight( height )
            .SetFormat( Format::eD32 )
            .SetUsage( TextureUsageFlagsBits::DepthTarget ) ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Armature_Pipeline" )
            .SetPipelineType( PipelineType::eGraphics )
            .SetTopology( PrimitiveTopology::eTriangleList )
            .SetCullMode( CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .SetDepthFormat( Format::eD32 )
            .AddColorFormat( Format::eBGRA8_UNORM )
            .PushShader( "Armature_Vert.slang", FGStageType::eVertex )
            .PushShader( "Armature_Frag.slang", FGStageType::ePixel ) ) };

        graph.RegisterPass(
            "Armature_Upload",
            FGPassType::eTransfer,
            [vertices, bones]( FGNodeBuilder& builder, core::Blackboard& ) {
                builder.UseResource( vertices, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                builder.UseResource( bones, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this, vertices, bones]( CommandContext& ctx, core::Blackboard& ) {
                GatherArmatures();

                if ( !mArmatureBones.empty() ) {
                    const auto mesh{ BuildBoneMesh() };
                    ctx.Copy( vertices, 0, mesh.data(), sizeof( mesh ) );
                    ctx.Copy( bones, 0, mArmatureBones.data(), mArmatureBones.size() * sizeof( ArmatureBone ) );
                }
            } );

        graph.RegisterPass(
            "Armature_Render",
            FGPassType::eGraphics,
            [vertices, bones, depth]( FGNodeBuilder& builder, core::Blackboard& b ) {
                builder.UseResource( vertices, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( bones, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( depth, FGPipelineStage::eDepthTarget, FGResourceAccess::eWrite );
                builder.UseResource( b.Get<PresentationPassData>().mColorImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this, vertices, bones, depth, pipeline]( CommandContext& ctx, core::Blackboard& b ) {
                if ( mArmatureBones.empty() ) {
                    return;
                }

                struct Parameters {
                    SPointer mVertices{};
                    SPointer mBones{};
                    SPointer mCamera{};
                } params{
                    .mVertices = ctx.GetDeviceBufferAddress( vertices ),
                    .mBones = ctx.GetDeviceBufferAddress( bones ),
                    .mCamera = ctx.GetDeviceBufferAddress( b.Get<CameraModuleInfo>().mCameraData ),
                };

                const auto [width, height]{ InferDimensions( mResolution ) };

                ctx.PushConstants( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, Color{}, LoadOp::eLoad )
                    .AddDepthTarget( depth, LoadOp::eClear ) );
                ctx.SetViewportState( ViewportState{}.AddViewportAndScissorRect( Viewport{ as<f32>( width ), as<f32>( height ) } ) );
                ctx.BindPipeline( pipeline );
                ctx.Draw( 24, as<u32>( mArmatureBones.size() ) );
                ctx.EndRender();
            } );
    }

    auto DebugModule::RegisterTrianglePass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Create the resources
        TrianglePassData &passData{ graph.GetOrCreate<TrianglePassData>() };

        auto colorImage{ FGTextureDescription{}
            .SetName( "TrianglePass_ColorImage01" )
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eBGRA8_UNORM ) };
        passData.mColorTarget = graph.Create( colorImage );

        auto depthImage{ FGTextureDescription{}
            .SetName( "TrianglePass_DepthImage01" )
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget )
            .SetFormat( renderer::rhi::Format::eD32 ) };
        passData.mDepthTarget = graph.Create( depthImage );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "TrianglePass_Pipeline01" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eBGRA8_UNORM )
            .PushShader( "HelloTriangleFG_Vert.slang", FGStageType::eVertex )
            .PushShader( "HelloTriangleFG_Frag.slang", FGStageType::ePixel ) };
        passData.mPipeline = graph.Create( pipelineBuilder );

        graph.RegisterPass<TrianglePassData>(
            "SimpleTriangle",
            FGPassType::eGraphics,
            []( FGNodeBuilder &b, TrianglePassData &data ) {
                b.UseResource( data.mColorTarget, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                b.UseResource( data.mDepthTarget, FGPipelineStage::eDepthTarget, FGResourceAccess::eWrite );
            },
            []( CommandContext &ctx, core::Blackboard &b ) -> void {
                const auto &data{ b.Get<TrianglePassData>() };
                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ 1920, 1080 } )
                    .AddDepthTarget( data.mDepthTarget )
                    .AddRenderTarget( data.mColorTarget, renderer::rhi::kColorGreen, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                ctx.SetViewportState( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( 1920, 1080 ) ) );

                ctx.BindPipeline( data.mPipeline );
                ctx.Draw( 3 );

                ctx.EndRender();
            } );
    }

    auto DebugModule::RegisterTexturePass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Create the resources
        auto &info{ graph.GetOrCreate<TexturePassData>() };

        auto colorImage{ FGTextureDescription{}
            .SetName( "TexturePass_ColorImage01" )
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource | 
                renderer::rhi::TextureUsageFlagsBits::CopySource )
            .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) };
        info.mColorTarget = graph.Create( colorImage );

        auto depthImage{ FGTextureDescription{}
            .SetName( "TexturePass_DepthImage01" )
            .SetWidth( core::as<core::i32>( 1920 ) )
            .SetHeight( core::as<core::i32>( 1080 ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::DepthTarget )
            .SetFormat( renderer::rhi::Format::eD32 ) };
        info.mDepthTarget = graph.Create( depthImage );

        auto samplerDes{ FGSamplerDescription{}
            .SetName( "TexturePass_Sampler01" )
            .SetFilter( rhi::SamplerFilter::eNearest )
            .SetWrap( renderer::rhi::SamplerWrapMode::eRepeat )
            .SetBorderColor( renderer::rhi::kColorWhite ) };

        info.mSampler = graph.Create( samplerDes );

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "TexturePass_Pipeline01" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleStrip )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "HelloTexture_Vert.slang", FGStageType::eVertex )
            .PushShader( "HelloTexture_Frag.slang", FGStageType::ePixel ) };

        info.mPipeline = graph.Create( pipelineBuilder );
        info.mImportedTexture = graph.ImportTexture( "Resources/Textures/diffuse.jpg" );

        const auto &formatInfo{ rhi::GetFormatInfo( renderer::rhi::Format::eRGBA8_UNORM ) };
        auto bufferDesc{ FGBufferDescription{}
            .SetName( "TexturePass_Pipeline01_ReadbackBuffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | 
                renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 1920 * 1080 * formatInfo.mBytesPerBlock )
            .SetHeapType( renderer::rhi::HeapType::eReadback ) };
        info.mReadBackBuffer = graph.Create( bufferDesc );

        graph.RegisterPass<TexturePassData>(
            "SimpleTexture",
            FGPassType::eGraphics,
            []( FGNodeBuilder &b, TexturePassData &data ) {
                b.UseResource( data.mColorTarget, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                b.UseResource( data.mDepthTarget, FGPipelineStage::eDepthTarget, FGResourceAccess::eWrite );
                b.UseResource( data.mImportedTexture, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
            },
            []( CommandContext &ctx, core::Blackboard &blackboard ) -> void {
                const auto &data{ blackboard.Get<TexturePassData>() };
                struct DrawParams {
                    core::u32 mTextureIndex{};
                    core::u32 mSamplerIndex{};
                } params{
                    .mTextureIndex = ctx.PushSRV( data.mImportedTexture ),
                    .mSamplerIndex = ctx.PushSampler( data.mSampler ),
                };

                ctx.PushConstants( params );

                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ 1920, 1080 } )
                    .AddDepthTarget( data.mDepthTarget )
                    .AddRenderTarget( data.mColorTarget, renderer::rhi::kColorCyan, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                ctx.SetViewportState( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( 1920, 1080 ) ) );

                ctx.BindPipeline( data.mPipeline );
                ctx.Draw( 4 );

                ctx.EndRender();
            } );

        // Maybe change this to compute
        graph.RegisterPass(
            "SimpleTexture_Readback",
            FGPassType::eTransfer,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &texturePassData{ blackboard.Get<TexturePassData>() };

                builder.UseResource( texturePassData.mReadBackBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                builder.UseResource( texturePassData.mColorTarget, FGPipelineStage::eCopy, FGResourceAccess::eRead );
            },
            []( CommandContext &ctx, core::Blackboard &b ) {
                const auto &texturePassData{ b.Get<TexturePassData>() };

                // Try doing this with a compute shader instead
                // This takes a lot, in Nsight Graphics this shows 0.32ms
                ctx.Copy( texturePassData.mReadBackBuffer, texturePassData.mColorTarget );
            } );

        graph.RegisterReadback(
            []( core::Blackboard &blackboard, const FGResourceManager &manager ) {
                const auto &formatInfo{ rhi::GetFormatInfo( renderer::rhi::Format::eRGBA8_UNORM ) };
                const auto &data{ blackboard.Get<TexturePassData>() };

                core::usize totalBytes{ 1920u * 1080u * formatInfo.mBytesPerBlock };

                eastl::vector<core::u32> blob{};
                blob.resize( totalBytes / sizeof( core::u32 ) );

                if ( const void *mappedAddress{ manager.GetBufferMappedAddress( data.mReadBackBuffer ) } ) {
                    std::memcpy( blob.data(), mappedAddress, totalBytes );
                }

                // TODO: auto image{ asset::Image::FromPixels( blob.data(), 1920, 1080, asset::ImageFormat::eRGBA8_UINT ) };
                // image->WriteToFile( "Resources/image.png" );
                asset::WriteImage( "Resources/image.png", blob.data(), 1920, 1080, asset::ImageFormat::eRGBA8_UINT );
            }, false );
    }

    auto DebugModule::SetInfoOverlayEnabled( bool enabled ) -> void {
        mInfoOverlayEnabled = enabled;
    }

    auto DebugModule::GatherInfoOverlay( CommandContext& ctx, FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        mInfoQuads.clear();

        if ( !mInfoOverlayEnabled ) {
            return;
        }

        if ( mInfoFont.IsEmpty() ) {
            mInfoFont = asset::AssetRegistryService::Get()->LoadAsset<Font>(
                filesystem::Path{ "Resources/Fonts/Fira_Sans,Rajdhani/Rajdhani/Rajdhani-Medium.ttf" } );
        }

        if ( mInfoFont.IsEmpty() ) {
            return;
        }

        const auto statistics{ graph.GetStatistics() };
        const auto& commandsStatistics{ statistics.mCommands };

        const auto frameTime{ core::TimeService::GetPtr()->GetTimeStep( core::TimeUnit::eMilliseconds ) };
        const auto fps{ frameTime > 0.0 ? 1000.0 / frameTime : 0.0 };

        const auto cpu{ core::SystemStats::GetPtr()->GetCpuName() };
        const auto budget{ core::TimeService::GetPtr()->GetFrameBudget() };

        // Capture scene work before this overlay's upload and draw add their own commands.
        const auto contents{ string::Format(
            fmt::runtime( MKT_LOC( "renderer_info_overlay" ).c_str() ),
            statistics.mGraphicsDeviceName, cpu, fps, frameTime, budget, 1000.0 / budget,
            statistics.mExecutedPassCount, statistics.mPassCount,
            statistics.mPipelineCount, commandsStatistics.mPipelineBindCount,
            commandsStatistics.mDrawCallCount, commandsStatistics.mIndirectDrawCallCount,
            commandsStatistics.mDispatchCallCount, commandsStatistics.mRayDispatchCallCount,
            commandsStatistics.mBarriers.mImageCount, commandsStatistics.mBarriers.mBufferCount,
            commandsStatistics.mBarriers.mMemoryCount, commandsStatistics.mBarriers.mCallCount ) };

        eastl::vector<core::u32> codepoints{};
        text::ForEachUtf8CodePoint( contents, [&]( core::u32 point ) {
            codepoints.push_back( point );
        } );

        asset::FontFactory::Get()->EnsureGlyphs( *mInfoFont, { codepoints.data(), codepoints.size() } );

        const auto [width, height]{ InferDimensions( mResolution ) };

        // Keep the overlay's apparent size when the render target is scaled
        // into the viewport, using its 1080p layout as the reference.
        const auto overlayScale{ core::as<core::f32>( height ) / 1080.0f };
        const auto layout{ text::LayoutText( *mInfoFont,
            std::span<const core::u32>{ codepoints.data(), codepoints.size() },
            { 18.0f * overlayScale, 0, 1.15f, text::Alignment::eLeft, true }, ( kMaxInfoOverlayQuads - 1 ) / 2 ) };

        const auto projection{ text::ScreenTextProjection( width, height ) };
        const core::float2 padding{ core::float2{ 12.0f, 10.0f } * overlayScale };
        
        const auto panelSize{ layout.mMaximum - layout.mMinimum + padding * 2.0f };

        const core::float2 panelOrigin{
            eastl::max( 8.0f * overlayScale, static_cast<float>( width ) - panelSize.x - 12.0f * overlayScale ),
            eastl::max( 8.0f * overlayScale, static_cast<float>( height ) - panelSize.y - 12.0f * overlayScale )
        };
        const auto textOrigin{ panelOrigin + padding - layout.mMinimum };

        const auto appendQuad{ [&]( core::float2 position, core::float2 size, core::float4 color ) -> CanvasQuad& {
            auto& quad{ mInfoQuads.emplace_back() };
            quad.mPositions[0] = projection * core::float4{ position, 0, 1 };
            quad.mPositions[1] = projection * core::float4{ position + core::float2{ size.x, 0 }, 0, 1 };
            quad.mPositions[2] = projection * core::float4{ position + size, 0, 1 };
            quad.mPositions[3] = projection * core::float4{ position + core::float2{ 0, size.y }, 0, 1 };
            quad.mSize = size;
            quad.mColor = color;
            return quad;
        } };

        appendQuad( panelOrigin, panelSize, { 0.035f, 0.035f, 0.04f, 0.08f } ).mRounding = 4.0f * overlayScale;

        ankerl::unordered_dense::map<const rhi::ITexture*, core::u32> atlasDescriptors{};

        for ( const auto& glyphQuad: layout.mGlyphs ) {
            const auto& glyph{ mInfoFont->GetGlyph( glyphQuad.mCodepoint ) };
            const auto atlas{ mInfoFont->GetAtlas( glyph.mAtlasPage ) };

            if ( atlas.IsEmpty() ) {
                continue;
            }

            const auto [descriptor, inserted]{ atlasDescriptors.try_emplace( atlas.GetPtr(), 0 ) };

            if ( inserted ) {
                descriptor->second = ctx.UseImportedTexture( ctx.ImportSampledTexture( atlas ) );
            }

            const auto bounds{ glyph.mAtlasBounds };
            
            auto& quad{ appendQuad( textOrigin + glyphQuad.mPosition, glyphQuad.mSize, { 0.015f, 0.015f, 0.02f, 0.95f } ) };
            quad.mUV = { bounds.x / atlas->GetWidth(), bounds.w / atlas->GetHeight(),
                bounds.z / atlas->GetWidth(), bounds.y / atlas->GetHeight() };

            quad.mTexture = descriptor->second;
            quad.mStroke = 0.65f * overlayScale;
            quad.mDistanceRange = mInfoFont->GetDistanceRange();
            quad.mKind = glyph.mImageType == GlyphImageType::eColor ? 3 : 2;
        }

        // Draw every outline first so neighbouring glyphs cannot cover the light foreground.
        const auto outlineEnd{ mInfoQuads.size() };

        for ( core::usize index{ 1 }; index < outlineEnd; ++index ) {
            auto quad{ mInfoQuads[index] };
            quad.mColor = { 0.92f, 0.92f, 0.92f, 1.0f };
            quad.mStroke = 0.0f;
            mInfoQuads.push_back( quad );
        }

        ctx.Copy( mInfoBuffer, 0, mInfoQuads.data(), mInfoQuads.size() * sizeof( CanvasQuad ) );
    }

    auto DebugModule::RegisterInfoOverlayPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        mInfoBuffer = graph.Create( FGBufferDescription{}
            .SetName( "DebugInfoOverlay_Quads" )
            .SetElementsSize( kMaxInfoOverlayQuads, sizeof( CanvasQuad ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        const auto sampler{ graph.Create( FGSamplerDescription{}
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) ) };

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "DebugInfoOverlay" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "Canvas_Vert.slang", FGStageType::eVertex )
            .PushShader( "Canvas_Frag.slang", FGStageType::ePixel ) ) };

        // The upload must follow independent compute/debug branches as well as final-image writers.
        eastl::vector<eastl::string> precedingPasses{};

        for ( const auto& [name, pass]: graph.GetNodeControl().mNodes ) {
            precedingPasses.push_back( name );
        }

        graph.RegisterPass(
            "DebugInfoOverlay_Upload",
            FGPassType::eTransfer,
            [this]( FGNodeBuilder& builder, core::Blackboard& ) {
                builder.UseResource( mInfoBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this, &graph]( CommandContext& ctx, core::Blackboard& ) {
                GatherInfoOverlay( ctx, graph );
            } );

        auto& upload{ graph.GetNodeControl().mNodes.at( "DebugInfoOverlay_Upload" ) };

        for ( const auto& name: precedingPasses ) {
            upload.mDependsOn.insert( name );
        }

        graph.RegisterPass(
            "DebugOverlayPass",
            FGPassType::eGraphics,
            [this]( FGNodeBuilder& builder, core::Blackboard& b ) {
                builder.UseResource( mInfoBuffer, FGPipelineStage::eVertexShader, FGResourceAccess::eRead );
                builder.UseResource( mInfoBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( b.Get<PresentationPassData>().mColorImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this, sampler, pipeline]( CommandContext& ctx, core::Blackboard& b ) {
                if ( !mInfoOverlayEnabled || mInfoQuads.empty() ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewportState( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );

                struct DrawParameters {
                    SPointer mQuads{};
                    core::u32 mSampler{};
                    core::u32 mOffset{};
                } parameters{
                    .mQuads = ctx.GetDeviceBufferAddress( mInfoBuffer ),
                    .mSampler = ctx.PushSampler( sampler )
                };

                ctx.BindPipeline( pipeline );
                ctx.PushConstants( parameters );
                ctx.Draw( 6, core::as<core::u32>( mInfoQuads.size() ) );
                ctx.EndRender();
            } );
    }
    auto DebugModule::RegisterSimpleComputePass( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        struct SimpleCompute {
            FGBufferHandle mComputeBuffer{};
            FGBufferHandle mReadbackBuffer{};

            FGPipelineHandle mPipeline{};

            core::u32 mLocalSize{ 64 };
            core::u32 mNumbersCount{ 30 };
            core::u32 mGroupCount{ ( mNumbersCount + mLocalSize - 1 ) / mLocalSize };
        };

        struct MyStruct {
            core::i32 x{};
            core::i32 y{};
            core::i32 prime{};
            core::i32 _pad{};
        };

        // Create the resources
        auto &simpleCompute{ graph.GetOrCreate<SimpleCompute>() };

        // GPU buffer (written by compute shader)
        auto gpuBufferDesc{ FGBufferDescription{}
            .SetName( "SimpleCompute_ComputeBuffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | renderer::rhi::BufferUsageFlagsBits::CopySource )
            .SetElementsSize( simpleCompute.mNumbersCount, MKT_SIZEOF( MyStruct ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        simpleCompute.mComputeBuffer = graph.Create( gpuBufferDesc );

        // Readback buffer (CPU visible, copy destination)
        auto readbackDesc{ FGBufferDescription{}
            .SetName( "SimpleCompute_ReadBackBuffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetElementsSize( simpleCompute.mNumbersCount, MKT_SIZEOF( MyStruct ) )
            .SetHeapType( renderer::rhi::HeapType::eReadback ) };
        simpleCompute.mReadbackBuffer = graph.Create( readbackDesc );

        // Pipeline
        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "SimpleCompute_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eCompute )
            .PushShader( "BasicCompute_Comp.slang", FGStageType::eCompute ) };
        simpleCompute.mPipeline = graph.Create( pipelineBuilder );

        graph.RegisterPass<SimpleCompute>(
            "SimpleCompute",
            FGPassType::eCompute,
            []( FGNodeBuilder &b, SimpleCompute &data ) {
                b.UseResource( data.mComputeBuffer, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            []( CommandContext &ctx, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<SimpleCompute>() };
                struct ComputeParams {
                    SPointer mBufferIndex{};
                    SArraySize mBufferSize{};
                } params{
                    .mBufferIndex = ctx.GetDeviceBufferAddress( data.mComputeBuffer ),
                    .mBufferSize = data.mNumbersCount,
                };

                ctx.PushConstants( params );
                ctx.BindPipeline( data.mPipeline );

                ctx.Dispatch( data.mGroupCount, 1, 1 );
            } );

        graph.RegisterPass<SimpleCompute>(
            "SimpleCompute_Readback",
            FGPassType::eTransfer,
            []( FGNodeBuilder &b, SimpleCompute &data ) {
                b.UseResource( data.mReadbackBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                b.UseResource( data.mComputeBuffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
            },
            []( CommandContext &ctx, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<SimpleCompute>() };
                ctx.Copy( data.mReadbackBuffer, data.mComputeBuffer );
            } );

        graph.SetExecutionPolicy( "SimpleCompute_Readback", FGExecutionPolicy::eOnce );

        graph.RegisterReadback(
            []( core::Blackboard &blackboard, const FGResourceManager &manager ) {
                const auto &data{ blackboard.Get<SimpleCompute>() };

                eastl::vector<MyStruct> myStructs( data.mNumbersCount );
                const core::usize sizeBytes{ data.mNumbersCount * MKT_SIZEOF( MyStruct ) };

                if ( const void *mappedAddress{ manager.GetBufferMappedAddress( data.mReadbackBuffer ) } ) {
                    std::memcpy( myStructs.data(), mappedAddress, sizeBytes );
                }
            } );
    }
}// namespace mikoto::renderer
