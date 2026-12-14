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
#include <EASTL/sort.h>

#include <Core/Core.hh>
#include <Core/CVar.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Text/LocalizationService.hh>
#include <Core/SystemStats.hh>
#include <Core/TimeService.hh>

#include <Assets/Utility.hh>
#include <Assets/FontFactory.hh>

#include <Text/TextLayout.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/AssetRegistryService.hh>

#include <Animation/Animator.hh>
#include <Animation/Skeleton.hh>
#include <Animation/AnimationWorld.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/ForwardRenderer/Passes/DebugModule.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/World.hh>
#include <Scene/Component.hh>

namespace mikoto::renderer {

    // Canvas_Frag quad kinds drawn by the info overlay.
    static constexpr core::u32 kCanvasGlyphQuad{ 2 };
    static constexpr core::u32 kCanvasColorGlyphQuad{ 3 };
    static constexpr core::u32 kCanvasTexturedQuad{ 1 };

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

        {
            const auto &scene{ graph.GetData<GeometrySceneInfo>() };

            auto task{ FGTask::Raster( "Overdraw_Count" ) };

            task.Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( scene.mMaterialBuffer );

            // Vertex path only: the final stream keeps vertex lists for every class.
            UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

            task.ColorAttachment( graph.GetData<OverdrawDebugViewData>().mCountImage );

            graph.AddTask( task.Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
                if ( !mOverdrawDebugViewEnabled ) {
                    return;
                }

                const auto &data{ b.Get<OverdrawDebugViewData>() };
                const auto &scene{ b.Get<GeometrySceneInfo>() };
                const auto &view{ b.Get<GeometryViewInfo>() };

                // Matches ZPass_Vert and Overdraw_Frag. Deformation, winding and
                // UV handling remain consistent with ordinary mesh rendering.
                struct Parameters {
                    core::u64 mScene{};
                    core::u64 mInstances{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mSampler{};
                } parameters{
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = ctx.GetAddress( scene.mMaterialBuffer ),
                    .mSampler = ctx.GetSampler( scene.mMaterialSampler ),
                };

                const auto dimensions{ rhi::InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( data.mCountImage, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );
                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                const auto addresses{ GetGeometryAddresses( ctx, scene, view, GeometryStream::eFinal ) };

                for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                    RecordGeometryClass( ctx, scene, view, addresses, GeometryStream::eFinal, geometryClass, GeometryPipelines{ .mVertex = data.mCountPipeline }, parameters );
                }

                ctx.EndRender();
            } ) );
        }

        {
            auto &data{ graph.GetOrCreate<OverdrawDebugViewData>() };

            graph.AddTask( FGTask::Raster( "Overdraw_Resolve" )
                .Reads( data.mCountImage )
                .ColorAttachment( data.mColorImage )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
                    if ( !mOverdrawDebugViewEnabled ) {
                        return;
                    }

                    const auto &data{ b.Get<OverdrawDebugViewData>() };
                    struct Parameters {
                        core::u32 mCounts{};
                    } parameters{
                        .mCounts = ctx.GetSRV( data.mCountImage ),
                    };
                    const auto dimensions{ rhi::InferDimensions( mResolution ) };
                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                        .AddRenderTarget( data.mColorImage, rhi::Color{ 0.0f }, rhi::LoadOp::eClear ) );

                    ctx.SetViewport( rhi::ViewportState{}
                        .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                    ctx.Bind( data.mResolvePipeline );
                
                    ctx.SetParameters( parameters );
                    ctx.Draw( 3 );
                
                    ctx.EndRender();
                } ) );
        }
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

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto pipeline{ FGPipelineDescription{}
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( "MeshletDebug_Frag.slang", FGStageType::ePixel ) };

        // The mesh-shader view draws opaque and mask instances exactly as the main passes do
        // ( GeometryTask_Amp culls meshlets ); the indexed reference keeps the vertex path.
        auto pipelines{ CreateGeometryPipelines( graph, scene, "Meshlets", pipeline, "MeshletDebug_Vert.slang", "MeshletDebug_TaskMesh.slang" ) };

        if ( !mUseMeshShaderDebugView ) {
            pipelines.mMesh = {};
        }

        info.mIndexedPipeline = pipelines.mVertex;
        info.mMeshPipeline = pipelines.mMesh;

        {
            const auto &data{ graph.GetData<MeshletDebugViewData>() };
            const auto &camera{ graph.GetData<CameraModuleInfo>().mCameraData };

            auto task{ FGTask::Raster( "Meshlets_Debug" ) };
            UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

            task.Reads( FGPipelineStage::eVertexShader, camera )
                .Reads( scene.mMaterialBuffer )
                .ColorAttachment( data.mColorImage )
                .DepthAttachment( data.mDepthImage );

            if ( pipelines.mMesh.mHandle ) {
                task.Reads( FGPipelineStage::eMeshShader, camera );
            }

            // The fragment stage looks up each triangle's meshlet in the meshlet arena.
            if ( scene.mMeshletBuffer.mHandle ) {
                task.Reads( FGPipelineStage::ePixelShader, scene.mMeshletBuffer );
            }

            graph.AddTask( task.Executes( [this, pipelines]( RasterContext &context, core::Blackboard &blackboard ) {
                if ( !mMeshletDebugViewEnabled ) {
                    return;
                }

                const auto &data{ blackboard.Get<MeshletDebugViewData>() };
                const auto &scene{ blackboard.Get<GeometrySceneInfo>() };
                const auto &view{ blackboard.Get<GeometryViewInfo>() };

                // Matches MeshletDebugParameters in MeshletDebug_Helpers.slang.
                struct Parameters {
                    core::u64 mScene{};
                    core::u64 mInstances{};
                    core::u64 mCamera{};
                    core::u64 mMaterials{};
                    core::u32 mColorSeed{};
                    core::u32 mSampler{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                    .mSampler = context.GetSampler( scene.mMaterialSampler ),
                };

                const auto dimensions{ rhi::InferDimensions( mResolution ) };
                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( data.mColorImage, rhi::Color{ 0.02f, 0.02f, 0.025f, 1.0f }, rhi::LoadOp::eClear )
                    .AddDepthTarget( data.mDepthImage, rhi::LoadOp::eClear ) );
                context.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                // Meshlets exist only where mesh shaders do; the view stays cleared otherwise.
                if ( scene.mMeshletBuffer.mHandle ) {
                    const auto addresses{ GetGeometryAddresses( context, scene, view, GeometryStream::eFinal ) };

                    for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                        RecordGeometryClass( context, scene, view, addresses, GeometryStream::eFinal, geometryClass, pipelines, parameters );
                    }
                }

                context.EndRender();
            } ) );
        }
    }

    auto DebugModule::SetScene( const scene::World* scene ) -> void {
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
        if ( !mScene || mArmatureMode == ArmatureDebugMode::eDisabled ) {
            return;
        }

        const auto &animations{ mScene->GetAnimation() };

        for ( auto &[model, cached]: mArmatureModels ) {
            cached.mUsedThisFrame = false;
        }

        // Draw each animator's rigs once. Submeshes already share these model-space poses.
        for ( const auto [entity, tag, transform, component]:
            mScene->GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::AnimatorComponent>().each() ) {
            const auto* animator{ animations.Find( component.GetAnimatorID() ) };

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

        graph.AddTask( FGTask::Transfer( "Armature_Upload" )
            .CopyDestination( vertices )
            .CopyDestination( bones )
            .Executes( [this, vertices, bones]( TransferContext& ctx, core::Blackboard& ) {
                GatherArmatures();

                if ( !mArmatureBones.empty() ) {
                    const auto mesh{ BuildBoneMesh() };
                    ctx.Upload( vertices, 0, mesh.data(), sizeof( mesh ) );
                    ctx.Upload( bones, 0, mArmatureBones.data(), mArmatureBones.size() * sizeof( ArmatureBone ) );
                }
            } ) );

        graph.AddTask( FGTask::Raster( "Armature_Render" )
            .Reads( FGPipelineStage::eVertexShader, vertices )
            .Reads( FGPipelineStage::eVertexShader, bones )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData )
            .DepthAttachment( depth )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .Executes( [this, vertices, bones, depth, pipeline]( RasterContext& ctx, core::Blackboard& b ) {
                if ( mArmatureBones.empty() ) {
                    return;
                }

                struct Parameters {
                    SPointer mVertices{};
                    SPointer mBones{};
                    SPointer mCamera{};
                } params{
                    .mVertices = ctx.GetAddress( vertices ),
                    .mBones = ctx.GetAddress( bones ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                };

                const auto [width, height]{ InferDimensions( mResolution ) };

                ctx.SetParameters( params );
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, Color{}, LoadOp::eLoad )
                    .AddDepthTarget( depth, LoadOp::eClear ) );
                ctx.SetViewport( ViewportState{}.AddViewportAndScissorRect( Viewport{ as<f32>( width ), as<f32>( height ) } ) );
                ctx.Bind( pipeline );
                ctx.Draw( 24, as<u32>( mArmatureBones.size() ) );
                ctx.EndRender();
            } ) );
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

        {
            auto &data{ graph.GetOrCreate<TrianglePassData>() };

            graph.AddTask( FGTask::Raster( "SimpleTriangle" )
                .ColorAttachment( data.mColorTarget )
                .DepthAttachment( data.mDepthTarget )
                .Executes( []( RasterContext &ctx, core::Blackboard &b ) -> void {
                    const auto &data{ b.Get<TrianglePassData>() };
                    const auto graphicsState{ RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ 1920, 1080 } )
                        .AddDepthTarget( data.mDepthTarget )
                        .AddRenderTarget( data.mColorTarget, renderer::rhi::kColorGreen, renderer::rhi::LoadOp::eClear ) };
                    ctx.BeginRender( graphicsState );

                    ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( 1920, 1080 ) ) );

                    ctx.Bind( data.mPipeline );
                    ctx.Draw( 3 );

                    ctx.EndRender();
                } ) );
        }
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

        {
            auto &data{ graph.GetOrCreate<TexturePassData>() };

            graph.AddTask( FGTask::Raster( "SimpleTexture" )
                .ColorAttachment( data.mColorTarget )
                .DepthAttachment( data.mDepthTarget )
                .Reads( FGPipelineStage::ePixelShader, data.mImportedTexture )
                .Executes( []( RasterContext &ctx, core::Blackboard &blackboard ) -> void {
                    const auto &data{ blackboard.Get<TexturePassData>() };
                    struct DrawParams {
                        core::u32 mTextureIndex{};
                        core::u32 mSamplerIndex{};
                    } params{
                        .mTextureIndex = ctx.GetSRV( data.mImportedTexture ),
                        .mSamplerIndex = ctx.GetSampler( data.mSampler ),
                    };

                    ctx.SetParameters( params );

                    const auto graphicsState{ RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ 1920, 1080 } )
                        .AddDepthTarget( data.mDepthTarget )
                        .AddRenderTarget( data.mColorTarget, renderer::rhi::kColorCyan, renderer::rhi::LoadOp::eClear ) };
                    ctx.BeginRender( graphicsState );

                    ctx.SetViewport( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( 1920, 1080 ) ) );

                    ctx.Bind( data.mPipeline );
                    ctx.Draw( 4 );

                    ctx.EndRender();
                } ) );
        }

        // Maybe change this to compute
        {
            const auto &texturePassData{ graph.GetData<TexturePassData>() };

            graph.AddTask( FGTask::Transfer( "SimpleTexture_Readback" )
                .CopyDestination( texturePassData.mReadBackBuffer )
                .CopySource( texturePassData.mColorTarget )
                .Executes( []( TransferContext &ctx, core::Blackboard &b ) {
                    const auto &texturePassData{ b.Get<TexturePassData>() };

                    // Try doing this with a compute shader instead
                    // This takes a lot, in Nsight Graphics this shows 0.32ms
                    ctx.CopyTextureToBuffer( texturePassData.mColorTarget, texturePassData.mReadBackBuffer );
                } ) );
        }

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

    auto DebugModule::SetInfoOverlayCorner( InfoOverlayCorner corner ) -> void {
        mInfoOverlayCorner = corner;
    }

    auto DebugModule::SetDisplayAspect( core::f32 aspect ) -> void {
        mDisplayAspect = aspect;
    }

    /**
     * The overlay's rows, top to bottom: a title and the GPU, frame timing, the most expensive
     * GPU passes, instance culling, then the frame graph, command and memory counts.
     */
    auto DebugModule::BuildInfoOverlay( FrameGraph& graph ) const -> eastl::vector<InfoOverlayRow> {
        static constexpr core::f64 kBytesPerMebibyte{ 1024.0 * 1024.0 };
        static constexpr core::f64 kMillisecondsPerSecond{ 1000.0 };
        static constexpr core::usize kMaxPassRows{ 4 };
        static constexpr core::usize kMaxLabelCharacters{ 30 };
        static constexpr eastl::string_view kUnavailable{ "-" };
        static constexpr core::f64 kGpuBoundFraction{ .85 };// GPU time over frametime above which the GPU is the limit.
        static constexpr eastl::string_view kEllipsis{ "…" };

        const auto mebibytes{ []( auto bytes ) {
            return core::as<core::f64>( bytes ) / kBytesPerMebibyte;
        } };

        // Long pass and CPU names keep the panel narrow.
        const auto shorten{ []( eastl::string_view text ) {
            eastl::string result{ text.substr( 0, kMaxLabelCharacters ) };

            if ( text.size() > kMaxLabelCharacters ) {
                result.append( kEllipsis.data(), kEllipsis.size() );
            }

            return result;
        } };

        const auto statistics{ graph.GetStatistics() };
        const auto& commands{ statistics.mCommands };
        const auto& transients{ graph.GetTransientStatistics() };
        const auto& system{ *core::SystemStats::GetPtr() };
        const auto& time{ *core::TimeService::GetPtr() };

        const auto frameTime{ time.GetTimeStep( core::TimeUnit::eMilliseconds ) };
        const auto fps{ frameTime > 0.0 ? kMillisecondsPerSecond / frameTime : 0.0 };
        const auto budget{ time.GetFrameBudget() };
        const auto [width, height]{ InferDimensions( mResolution ) };

        // The whole-graph and per-pass timestamps of the last finished frame, when the device has them.
        const auto& gpuFrame{ graph.GetGpuProfiler().GetSnapshot() };

        // The OS's count for this process when it has one, the engine's allocations otherwise.
        const auto gpuUsed{ statistics.mProcessGpuMemory.mAvailable ? statistics.mProcessGpuMemory.mLocalBytes : statistics.mGpuMemoryAllocated };

        // GPU culling counts of a finished frame ( zero until the first readback ).
        const auto cull{ graph.GetBlackboard().Contains<GeometryViewInfo>() ? graph.GetBlackboard().Get<GeometryViewInfo>().mCullCounts : GeometryCullCounts{} };

        eastl::vector<InfoOverlayRow> rows{};
        const auto add{ [&]( InfoOverlayRowStyle style, eastl::string label, eastl::string value = {} ) {
            rows.push_back( { .mStyle = style, .mLabel = eastl::move( label ), .mValue = eastl::move( value ) } );
        } };
        const auto label{ []( core::cstr key ) {
            return MKT_LOC( key );
        } };

        add( InfoOverlayRowStyle::eTitle, string::Format( "Mikoto · {}", rhi::GetGraphicsApiName( statistics.mGraphicsApi ) ) );
        add( InfoOverlayRowStyle::eSubtitle, eastl::string{ statistics.mGraphicsDeviceName.data(), statistics.mGraphicsDeviceName.size() } );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eRow, label( "renderer_info_fps" ), string::Format( "{:.1f}", fps ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu_frame" ), string::Format( "{:.2f} ms", frameTime ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_gpu_frame" ),
            gpuFrame.mHasTiming ? string::Format( "{:.2f} ms", gpuFrame.mFrameMilliseconds ) : eastl::string{ kUnavailable } );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_budget" ), string::Format( "{:.2f} ms ({:.0f} Hz)", budget, kMillisecondsPerSecond / budget ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_resolution" ), string::Format( "{}×{}", width, height ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_output" ), eastl::string{ "SDR · BGRA8" } );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_cpu" ), shorten( system.GetCpuName() ) );

        // The CPU frametime is the whole frame, waits included. When the GPU is the limit the CPU
        // waits on it, so the two times meet; when the CPU is the limit the GPU idles and finishes
        // well before the frame does. GPU bound when the GPU is busy for most of the frame.
        if ( gpuFrame.mHasTiming && frameTime > 0.0 ) {
            const bool gpuBound{ gpuFrame.mFrameMilliseconds >= frameTime * kGpuBoundFraction };
            rows.push_back( {
                .mStyle = InfoOverlayRowStyle::eRow,
                .mLabel = label( "renderer_info_bound_by" ),
                .mValue = eastl::string{ gpuBound ? "GPU" : "CPU" },
                .mAccent = gpuBound ? InfoOverlayAccent::eGpuBound : InfoOverlayAccent::eCpuBound,
            } );
        }

        add( InfoOverlayRowStyle::eRule, {} );

        // The most expensive passes, costliest first, and the rest summed.
        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_gpu_passes" ) );

        if ( gpuFrame.mHasTiming && !gpuFrame.mPasses.empty() ) {
            const auto& passes{ gpuFrame.mPasses };
            eastl::vector<core::usize> order( passes.size() );

            for ( core::usize index{}; index < order.size(); ++index ) {
                order[index] = index;
            }

            const auto shown{ eastl::min( kMaxPassRows, order.size() ) };
            eastl::partial_sort( order.begin(), order.begin() + shown, order.end(), [&]( core::usize a, core::usize b ) {
                return passes[a].mMilliseconds > passes[b].mMilliseconds;
            } );

            core::f64 rest{};
            for ( core::usize index{ shown }; index < order.size(); ++index ) {
                rest += passes[order[index]].mMilliseconds;
            }

            for ( core::usize index{}; index < shown; ++index ) {
                const auto& pass{ passes[order[index]] };
                add( InfoOverlayRowStyle::eRow, shorten( pass.mName ), string::Format( "{:.2f} ms", pass.mMilliseconds ) );
            }

            if ( shown < order.size() ) {
                add( InfoOverlayRowStyle::eRow, string::Format( fmt::runtime( label( "renderer_info_other_passes" ).c_str() ), order.size() - shown ),
                    string::Format( "{:.2f} ms", rest ) );
            }
        }
        else {
            add( InfoOverlayRowStyle::eNote, label( "renderer_info_no_gpu_timing" ) );
        }

        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_culling" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_instances" ), string::Format( "{} / {}", cull.mVisible, cull.mCandidates ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_outside_view" ), string::Format( "{}", cull.mCandidates - cull.mInside ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_occluded" ), string::Format( "{}", cull.mOccluded ) );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_graph" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_passes" ), string::Format( "{} / {}", statistics.mExecutedPassCount, statistics.mPassCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_culled_passes" ), string::Format( "{}", statistics.mCulledPassCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_batches" ), string::Format( "{}", statistics.mGraphicsBatchCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_async_compute" ),
            string::Format( "{} / {}", statistics.mAsyncComputePassCount, statistics.mAsyncComputeWindowCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_switches" ), string::Format( "{}", statistics.mWorkloadSwitchCount ) );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_commands" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_pipelines" ), string::Format( "{} / {}", statistics.mPipelineCount, commands.mPipelineBindCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_draws" ), string::Format( "{} + {}", commands.mDrawCallCount, commands.mIndirectDrawCallCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_dispatches" ), string::Format( "{} + {}", commands.mDispatchCallCount, commands.mRayDispatchCallCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_barriers" ),
            string::Format( "{} · {} · {}", commands.mBarriers.mImageCount, commands.mBarriers.mBufferCount, commands.mBarriers.mMemoryCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_barrier_batches" ), string::Format( "{}", commands.mBarriers.mCallCount ) );
        add( InfoOverlayRowStyle::eRule, {} );

        add( InfoOverlayRowStyle::eHeading, label( "renderer_info_memory" ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_resources" ), string::Format( "{} · {}", statistics.mImageCount, statistics.mBufferCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_transients" ),
            string::Format( "{:.1f} / {:.1f} MiB", mebibytes( transients.mCommittedBytes ), mebibytes( transients.mRequestedBytes ) ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_transient_blocks" ), string::Format( "{} · {}", transients.mTextureCount, transients.mBlockCount ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_vram" ),
            string::Format( "{:.0f} MiB · {:.0f} / {:.0f}", mebibytes( gpuUsed ), mebibytes( statistics.mGpuMemoryAvailable ), mebibytes( statistics.mGpuMemoryTotal ) ) );
        add( InfoOverlayRowStyle::eRow, label( "renderer_info_ram" ),
            string::Format( "{:.0f} MiB · {:.0f} / {:.0f}", mebibytes( system.GetProcessRamUsage() ), mebibytes( system.GetFreeRam() ), mebibytes( system.GetTotalRam() ) ) );

        return rows;
    }

    auto DebugModule::FormatInfoOverlay( FrameGraph& graph ) const -> eastl::string {
        static constexpr eastl::string_view kRule{ "------------------------" };

        eastl::string contents{};

        for ( const auto& row: BuildInfoOverlay( graph ) ) {
            switch ( row.mStyle ) {
                case InfoOverlayRowStyle::eRule:
                    contents.append( kRule.data(), kRule.size() );
                    break;
                case InfoOverlayRowStyle::eRow:
                    contents += row.mLabel;
                    contents += ": ";
                    contents += row.mValue;
                    break;
                default:
                    contents += row.mLabel;
                    break;
            }

            contents += '\n';
        }

        return contents;
    }

    /**
     * Lays the rows out as a translucent panel in the chosen corner, all sizes in 1080p pixels
     * scaled to the render target:
     *
     *   - one quad for the panel: a rounded rectangle of light grey at kPanelOpacity, so the scene
     *     shows through and black text reads over light and dark scenes alike;
     *   - per row, the label laid out left-aligned at the panel's left padding and the value
     *     right-aligned at its right padding ( LayoutText with Alignment::eRight ends the run at
     *     the origin ), both on the row's top so mixed fonts share the line;
     *   - rules as one-pixel quads of black at kRuleOpacity;
     *   - glyphs as MSDF quads without stroke: plain dark text, no outline.
     *
     * The panel is as wide as its widest label plus value plus kColumnGap.
     */
    auto DebugModule::GatherInfoOverlay( TransferContext& ctx, FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        static constexpr core::f32 kReferenceHeight{ 1080.0f };
        static constexpr core::float3 kPanelColor{ .72f, .73f, .75f };// Light grey.
        static constexpr core::f32 kPanelOpacity{ .3f };
        static constexpr core::f32 kPanelRounding{ 10.0f };
        static constexpr core::f32 kRuleOpacity{ .16f };
        static constexpr core::f32 kRuleMargin{ 6.0f };
        static constexpr core::f32 kRowGap{ 2.0f };
        static constexpr core::f32 kColumnGap{ 28.0f };
        static constexpr core::f32 kMinimumWidth{ 300.0f };
        static constexpr core::float2 kPadding{ 14.0f, 10.0f };
        static constexpr core::float2 kMargin{ 12.0f, 12.0f };
        static constexpr core::float4 kTextColor{ .02f, .02f, .03f, .92f };
        static constexpr core::float4 kSecondaryColor{ .02f, .02f, .03f, .62f };
        static constexpr core::float4 kCpuBoundColor{ .06f, .32f, .82f, 1.0f };// Blue, dark enough for the light panel.
        static constexpr core::float4 kGpuBoundColor{ .05f, .52f, .22f, 1.0f };// Green.

        struct StyleMetrics {
            InfoOverlayFont mFont{};
            core::f32 mSize{};
            core::float4 mColor{};
        };

        // Indexed by InfoOverlayRowStyle; eRule draws no text.
        static constexpr StyleMetrics kStyles[]{
            { InfoOverlayFont::eHeading, 20.0f, kTextColor },     // eTitle
            { InfoOverlayFont::eBody, 15.0f, kSecondaryColor },   // eSubtitle
            { InfoOverlayFont::eHeading, 16.0f, kTextColor },     // eHeading
            { InfoOverlayFont::eBody, 15.0f, kTextColor },        // eRow
            { InfoOverlayFont::eBody, 13.0f, kSecondaryColor },   // eNote
            { InfoOverlayFont::eBody, 0.0f, kTextColor },         // eRule
        };

        mInfoQuads.clear();
        mInfoGlyphs.clear();

        if ( !mInfoOverlayEnabled ) {
            return;
        }

        for ( core::usize index{}; index < mInfoFonts.size(); ++index ) {
            if ( mInfoFonts[index].IsEmpty() ) {
                mInfoFonts[index] = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ kInfoOverlayFonts[index] } ).GetResource();
            }

            if ( mInfoFonts[index].IsEmpty() ) {
                return;
            }
        }

        // Capture scene work before this overlay's upload and draw add their own commands.
        const auto rows{ BuildInfoOverlay( graph ) };

        const auto [targetWidth, height]{ InferDimensions( mResolution ) };

        // The target is stretched to the viewport. Laying out in a space of the viewport's shape,
        // as tall as the target, keeps glyphs square on screen; the projection squeezes it back.
        const auto width{ mDisplayAspect > 0.0f ? core::as<core::f32>( height ) * mDisplayAspect : core::as<core::f32>( targetWidth ) };

        // Keep the overlay's apparent size when the render target is scaled into the viewport.
        const auto scale{ core::as<core::f32>( height ) / kReferenceHeight };

        struct Run {
            text::TextLayout mLayout{};
            InfoOverlayFont mFont{};
            core::float2 mOrigin{};
            core::float4 mColor{};
            core::f32 mSize{};
        };

        const auto layoutRun{ [&]( const eastl::string& contents, const StyleMetrics& style, text::Alignment alignment ) {
            eastl::vector<core::u32> codepoints{};
            text::ForEachUtf8CodePoint( contents, [&]( core::u32 point ) {
                codepoints.push_back( point );
            } );

            auto& font{ *mInfoFonts[core::as<core::usize>( style.mFont )] };
            asset::FontFactory::Get()->EnsureGlyphs( font, { codepoints.data(), codepoints.size() } );

            return Run{
                .mLayout = text::LayoutText( font, std::span<const core::u32>{ codepoints.data(), codepoints.size() },
                    { style.mSize * scale, 0, 1.0f, alignment, true }, kMaxInfoOverlayQuads / 2 ),
                .mFont = style.mFont,
                .mColor = style.mColor,
                .mSize = style.mSize * scale,
            };
        } };

        // First pass: lay every run out at a row-relative origin and measure the panel.
        eastl::vector<Run> labels{};
        eastl::vector<Run> values{};
        eastl::vector<core::f32> rules{};// Row tops of the rules.
        core::f32 cursor{};
        core::f32 contentWidth{ kMinimumWidth * scale - kPadding.x * 2.0f * scale };

        for ( const auto& row: rows ) {
            const auto& style{ kStyles[core::as<core::usize>( row.mStyle )] };

            if ( row.mStyle == InfoOverlayRowStyle::eRule ) {
                cursor += kRuleMargin * scale;
                rules.push_back( cursor );
                cursor += kRuleMargin * scale;
                continue;
            }

            auto label{ layoutRun( row.mLabel, style, text::Alignment::eLeft ) };
            label.mOrigin = { 0.0f, cursor };
            core::f32 rowWidth{ label.mLayout.mMaximum.x };

            if ( !row.mValue.empty() ) {
                // Accented values are bold and coloured; the label keeps the row's style.
                auto valueStyle{ style };

                if ( row.mAccent != InfoOverlayAccent::eNone ) {
                    valueStyle.mFont = InfoOverlayFont::eHeading;
                    valueStyle.mColor = row.mAccent == InfoOverlayAccent::eCpuBound ? kCpuBoundColor : kGpuBoundColor;
                }

                auto value{ layoutRun( row.mValue, valueStyle, text::Alignment::eRight ) };
                value.mOrigin = { 0.0f, cursor };
                rowWidth += kColumnGap * scale + value.mLayout.mMaximum.x - value.mLayout.mMinimum.x;
                values.push_back( eastl::move( value ) );
            }

            labels.push_back( eastl::move( label ) );
            contentWidth = eastl::max( contentWidth, rowWidth );
            cursor += mInfoFonts[core::as<core::usize>( style.mFont )]->GetLineHeight() * style.mSize * scale + kRowGap * scale;
        }

        const core::float2 padding{ kPadding * scale };
        const core::float2 margin{ kMargin * scale };
        const core::float2 panelSize{ contentWidth + padding.x * 2.0f, cursor + padding.y * 2.0f };
        const bool right{ mInfoOverlayCorner == InfoOverlayCorner::eTopRight || mInfoOverlayCorner == InfoOverlayCorner::eBottomRight };
        const bool bottom{ mInfoOverlayCorner == InfoOverlayCorner::eBottomLeft || mInfoOverlayCorner == InfoOverlayCorner::eBottomRight };

        const core::float2 panelOrigin{
            right ? eastl::max( margin.x, core::as<core::f32>( width ) - panelSize.x - margin.x ) : margin.x,
            bottom ? eastl::max( margin.y, core::as<core::f32>( height ) - panelSize.y - margin.y ) : margin.y,
        };
        const auto contentOrigin{ panelOrigin + padding };
        const auto projection{ text::ScreenTextProjection( width, height ) };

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

        // Frosted glass: the blurred scene behind the panel ( InfoOverlayBlur_Comp ), then a grey tint.
        const core::float2 screen{ width, core::as<core::f32>( height ) };
        auto& backdrop{ appendQuad( panelOrigin, panelSize, core::float4{ 1.0f } ) };
        backdrop.mRounding = kPanelRounding * scale;
        backdrop.mKind = kCanvasTexturedQuad;
        backdrop.mTexture = ctx.GetSRV( mInfoBlur[0] );
        backdrop.mUV = core::float4{ panelOrigin / screen, ( panelOrigin + panelSize ) / screen };

        appendQuad( panelOrigin, panelSize, { kPanelColor, kPanelOpacity } ).mRounding = kPanelRounding * scale;

        for ( const auto top: rules ) {
            appendQuad( contentOrigin + core::float2{ 0.0f, top }, { contentWidth, eastl::max( 1.0f, scale ) }, { 0.0f, 0.0f, 0.0f, kRuleOpacity } );
        }

        ankerl::unordered_dense::map<const rhi::ITexture*, core::u32> atlasDescriptors{};

        const auto appendRun{ [&]( const Run& run, core::float2 origin ) {
            const auto& font{ *mInfoFonts[core::as<core::usize>( run.mFont )] };

            for ( const auto& glyphQuad: run.mLayout.mGlyphs ) {
                if ( mInfoQuads.size() >= kMaxInfoOverlayQuads ) {
                    return;
                }

                const auto& glyph{ font.GetGlyph( glyphQuad.mCodepoint ) };
                const auto atlas{ font.GetAtlas( glyph.mAtlasPage ) };

                if ( atlas.IsEmpty() ) {
                    continue;
                }

                const auto descriptor{ [&]( const rhi::TextureHandle& texture ) {
                    const auto [entry, inserted]{ atlasDescriptors.try_emplace( texture.GetPtr(), 0 ) };

                    if ( inserted ) {
                        entry->second = ctx.GetExternalSRV( texture );
                    }

                    return entry->second;
                } };

                const auto bounds{ glyph.mAtlasBounds };
                const auto left{ bounds.x / atlas->GetWidth() };
                const auto right{ bounds.z / atlas->GetWidth() };
                const auto bottom{ bounds.y / atlas->GetHeight() };
                const auto top{ bounds.w / atlas->GetHeight() };

                // Outline glyphs go through Slug ( exact curve coverage, as TextRenderModule's screen
                // text ); colour glyphs and fonts without Slug pages keep the MSDF canvas quad.
                const auto slugPage{ font.GetSlugPage( glyph.mAtlasPage ) };
                const bool slug{ glyph.mImageType == GlyphImageType::eOutline && glyph.mSlugStrokeCount &&
                    !slugPage.curves.IsEmpty() && !slugPage.bands.IsEmpty() && !slugPage.strokeCurves.IsEmpty() };

                if ( slug ) {
                    if ( mInfoGlyphs.size() >= kMaxInfoOverlayQuads ) {
                        return;
                    }

                    mInfoGlyphs.push_back( TextDrawParameters{
                        .mProjection = projection,
                        .mView = core::float4x4{ 1.0f },
                        .mModel = glm::translate( core::float4x4{ 1.0f }, core::float3{ origin, 0.0f } ),
                        .mPosition = { glyphQuad.mPosition, 0.0f, 1.0f },
                        .mSize = { glyphQuad.mSize, -1.0f, run.mSize },
                        .mColor = run.mColor,
                        .mTexCoords = { { left, top }, { right, top }, { right, bottom }, { left, bottom } },
                        .mDistanceRange = font.GetDistanceRange(),
                        .mImageType = glyph.mImageType,
                        .mGlyphPlaneBounds = glyph.mPlaneBounds,
                        .mBandTransform = glyph.mSlugBandTransform,
                        .mGlyphBands = { glyph.mSlugGlyph[0], glyph.mSlugGlyph[1], glyph.mSlugGlyph[2], glyph.mSlugGlyph[3] },
                        .mViewport = { core::as<core::f32>( targetWidth ), core::as<core::f32>( height ) },
                        .mCurveTextureID = descriptor( slugPage.curves ),
                        .mBandTextureID = descriptor( slugPage.bands ),
                        .mSlugStroke = { 0, glyph.mSlugStrokeStart, glyph.mSlugStrokeCount, 0 },
                    } );
                    continue;
                }

                auto& quad{ appendQuad( origin + glyphQuad.mPosition, glyphQuad.mSize, run.mColor ) };
                quad.mUV = { left, top, right, bottom };
                quad.mTexture = descriptor( atlas );
                quad.mDistanceRange = font.GetDistanceRange();
                quad.mKind = glyph.mImageType == GlyphImageType::eColor ? kCanvasColorGlyphQuad : kCanvasGlyphQuad;
            }
        } };

        for ( const auto& run: labels ) {
            appendRun( run, contentOrigin + run.mOrigin );
        }

        for ( const auto& run: values ) {
            appendRun( run, contentOrigin + run.mOrigin + core::float2{ contentWidth, 0.0f } );
        }

        ctx.Upload( mInfoBuffer, 0, mInfoQuads.data(), mInfoQuads.size() * sizeof( CanvasQuad ) );

        if ( !mInfoGlyphs.empty() ) {
            ctx.UploadArray( mInfoGlyphBuffer, 0, mInfoGlyphs );
        }
    }

    auto DebugModule::RegisterInfoOverlayPass( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER();

        mInfoBuffer = graph.Create( FGBufferDescription{}
            .SetName( "DebugInfoOverlay_Quads" )
            .SetElementsSize( kMaxInfoOverlayQuads, sizeof( CanvasQuad ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        mInfoGlyphBuffer = graph.Create( FGBufferDescription{}
            .SetName( "DebugInfoOverlay_Glyphs" )
            .SetSizeBytes( kMaxInfoOverlayQuads * sizeof( TextDrawParameters ) )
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

        // The frosted backdrop: the presented image reduced and blurred, ping-ponging between
        // two targets ( down into 0, horizontal into 1, vertical back into 0 ).
        const auto [targetWidth, targetHeight]{ InferDimensions( mResolution ) };
        const core::uint2 blurSize{ ( core::as<core::u32>( targetWidth ) + kInfoBlurDownsample - 1 ) / kInfoBlurDownsample,
            ( core::as<core::u32>( targetHeight ) + kInfoBlurDownsample - 1 ) / kInfoBlurDownsample };

        for ( core::usize index{}; index < mInfoBlur.size(); ++index ) {
            mInfoBlur[index] = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "DebugInfoOverlay_Blur{}", index ).c_str() )
                .SetWidth( core::as<core::i32>( blurSize.x ) )
                .SetHeight( core::as<core::i32>( blurSize.y ) )
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( rhi::Format::eRGBA8_UNORM )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        }

        const auto blurPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "DebugInfoOverlay_Blur" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "InfoOverlayBlur_Comp.slang", FGStageType::eCompute ) ) };

        struct BlurStage {
            core::cstr mName{};
            FGTextureHandle mSource{};
            FGTextureHandle mTarget{};
            core::u32 mStage{};
        };

        const BlurStage blurStages[]{
            { "DebugInfoOverlay_BlurDown", graph.GetData<PresentationPassData>().mColorImage, mInfoBlur[0], 0 },
            { "DebugInfoOverlay_BlurHorizontal", mInfoBlur[0], mInfoBlur[1], 1 },
            { "DebugInfoOverlay_BlurVertical", mInfoBlur[1], mInfoBlur[0], 2 },
        };

        for ( const auto& stage: blurStages ) {
            graph.AddTask( FGTask::Compute( stage.mName )
                .Reads( FGPipelineStage::eComputeShader, stage.mSource )
                .Writes( stage.mTarget )
                .Executes( [this, stage, blurPipeline, blurSize]( ComputeContext& ctx ) {
                    if ( !mInfoOverlayEnabled ) {
                        return;
                    }

                    // InfoOverlayBlur_Comp's Parameters and group size.
                    static constexpr core::u32 kBlurGroupSize{ 8 };

                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mTarget{};
                        core::uint2 mSize{};
                        core::u32 mStage{};
                    } parameters{
                        .mSource = ctx.GetSRV( stage.mSource ),
                        .mTarget = ctx.GetUAV( stage.mTarget ),
                        .mSize = blurSize,
                        .mStage = stage.mStage,
                    };

                    ctx.Bind( blurPipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( ( blurSize.x + kBlurGroupSize - 1 ) / kBlurGroupSize, ( blurSize.y + kBlurGroupSize - 1 ) / kBlurGroupSize, 1 );
                } ) );
        }

        const auto glyphPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "DebugInfoOverlay_Slug" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .AddColorFormat( rhi::Format::eBGRA8_UNORM )
            .PushShader( "SlugHornText_Vert.slang", FGStageType::eVertex )
            .PushShader( "SlugHornText_Frag.slang", FGStageType::ePixel ) ) };

        // The upload must follow independent compute/debug branches as well as final-image writers.
        eastl::vector<eastl::string> precedingPasses{};

        for ( const auto& [name, pass]: graph.GetNodeControl().mNodes ) {
            precedingPasses.push_back( name );
        }

        graph.AddTask( FGTask::Transfer( "DebugInfoOverlay_Upload" )
            .CopyDestination( mInfoBuffer )
            .CopyDestination( mInfoGlyphBuffer )
            .Executes( [this, &graph]( TransferContext& ctx, core::Blackboard& ) {
                GatherInfoOverlay( ctx, graph );
            } ) );

        auto& upload{ graph.GetNodeControl().mNodes.at( "DebugInfoOverlay_Upload" ) };

        for ( const auto& name: precedingPasses ) {
            upload.mDependsOn.insert( name );
        }

        graph.AddTask( FGTask::Raster( "DebugOverlayPass" )
            .Reads( FGPipelineStage::eVertexShader, mInfoBuffer )
            .Reads( mInfoBuffer )
            .Reads( FGPipelineStage::eVertexShader, mInfoGlyphBuffer )
            .Reads( mInfoGlyphBuffer )
            .Reads( FGPipelineStage::ePixelShader, mInfoBlur[0] )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .Executes( [this, sampler, pipeline, glyphPipeline]( RasterContext& ctx, core::Blackboard& b ) {
                if ( !mInfoOverlayEnabled || mInfoQuads.empty() ) {
                    return;
                }

                const auto [width, height]{ InferDimensions( mResolution ) };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<PresentationPassData>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );

                struct DrawParameters {
                    SPointer mQuads{};
                    core::u32 mSampler{};
                    core::u32 mOffset{};
                } parameters{
                    .mQuads = ctx.GetAddress( mInfoBuffer ),
                    .mSampler = ctx.GetSampler( sampler )
                };

                ctx.Bind( pipeline );
                ctx.SetParameters( parameters );
                ctx.Draw( 6, core::as<core::u32>( mInfoQuads.size() ) );

                if ( !mInfoGlyphs.empty() ) {
                    // SlugHornText_Vert's TextDrawParams.
                    struct GlyphParameters {
                        core::u32 mSampler{};
                        core::u32 mBuffer{};
                        core::u32 mGlyphOffset{};
                    } glyphs{
                        .mSampler = ctx.GetSampler( sampler ),
                        .mBuffer = ctx.GetSRV( mInfoGlyphBuffer ),
                    };

                    ctx.Bind( glyphPipeline );
                    ctx.SetParameters( glyphs );
                    ctx.Draw( 6, core::as<core::u32>( mInfoGlyphs.size() ) );
                }

                ctx.EndRender();
            } ) );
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

        {
            auto &data{ graph.GetOrCreate<SimpleCompute>() };

            graph.AddTask( FGTask::Compute( "SimpleCompute" )
                .Writes( data.mComputeBuffer )
                .Executes( []( ComputeContext &ctx, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<SimpleCompute>() };
                    struct ComputeParams {
                        SPointer mBufferIndex{};
                        SArraySize mBufferSize{};
                    } params{
                        .mBufferIndex = ctx.GetAddress( data.mComputeBuffer ),
                        .mBufferSize = data.mNumbersCount,
                    };

                    ctx.SetParameters( params );
                    ctx.Bind( data.mPipeline );

                    ctx.Dispatch( data.mGroupCount, 1, 1 );
                } ) );
        }

        {
            auto &data{ graph.GetOrCreate<SimpleCompute>() };

            graph.AddTask( FGTask::Transfer( "SimpleCompute_Readback" )
                .CopyDestination( data.mReadbackBuffer )
                .CopySource( data.mComputeBuffer )
                .Executes( []( TransferContext &ctx, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<SimpleCompute>() };
                    ctx.CopyBuffer( data.mComputeBuffer, data.mReadbackBuffer );
                } ) );
        }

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
