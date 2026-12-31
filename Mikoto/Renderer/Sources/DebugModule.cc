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
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Assets/Utility.hh>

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
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>

#include <Scene/World.hh>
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

    auto DebugModule::SetOverdrawDebugViewEnabled( bool enabled ) -> void {
        mOverdrawDebugViewEnabled = enabled;
    }

    auto DebugModule::RegisterOverdrawDebugView( FrameGraph &graph ) -> void {
        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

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

        const auto &scene{ graph.GetData<GeometrySceneInfo>() };

        auto task{ FGTask::Raster( "Overdraw_Count", kPassGroup ) };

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

        graph.AddTask( FGTask::Raster( "Overdraw_Resolve", kPassGroup )
            .Reads( info.mCountImage )
            .ColorAttachment( info.mColorImage )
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

    auto DebugModule::SetMeshletDebugMode( MeshletDebugMode mode ) -> void {
        mMeshletDebugMode = mode;
    }

    auto DebugModule::RegisterMeshletDebugView( FrameGraph &graph ) -> void {
        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

        auto &info{ graph.GetOrCreate<MeshletDebugViewData>() };

        // Selecting/leaving this diagnostic rebuilds the graph. Normal rendering
        // keeps neither these attachments nor the two diagnostic pipelines alive.
        if ( mMeshletDebugMode == MeshletDebugMode::eOff ) {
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

        if ( mMeshletDebugMode == MeshletDebugMode::eMeshletsIndexed ) {
            pipelines.mMesh = {};
        }

        info.mIndexedPipeline = pipelines.mVertex;
        info.mMeshPipeline = pipelines.mMesh;

        const auto &camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        auto task{ FGTask::Raster( "Meshlets_Debug", kPassGroup ) };
        UseGeometryDraws( task, scene, graph.GetData<GeometryViewInfo>(), GeometryStream::eFinal );

        task.Reads( FGPipelineStage::eVertexShader, camera )
            .Reads( scene.mMaterialBuffer )
            .ColorAttachment( info.mColorImage )
            .DepthAttachment( info.mDepthImage );

        if ( pipelines.mMesh.mHandle ) {
            task.Reads( FGPipelineStage::eMeshShader, camera );
        }

        // The fragment stage looks up each triangle's meshlet in the meshlet arena.
        if ( scene.mMeshletBuffer.mHandle ) {
            task.Reads( FGPipelineStage::ePixelShader, scene.mMeshletBuffer );
        }

        graph.AddTask( task.Executes( [this, pipelines]( RasterContext &context, core::Blackboard &blackboard ) {
            if ( mMeshletDebugMode == MeshletDebugMode::eOff ) {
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
                core::u32 mShowLods{};
            } parameters{
                .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                .mMaterials = context.GetAddress( scene.mMaterialBuffer ),
                .mSampler = context.GetSampler( scene.mMaterialSampler ),
                .mShowLods = mMeshletDebugMode == MeshletDebugMode::eLevelsOfDetail ? 1u : 0u,
            };

            const auto dimensions{ rhi::InferDimensions( mResolution ) };
            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                .AddRenderTarget( data.mColorImage, rhi::Color{ 0.02f, 0.02f, 0.025f, 1.0f }, rhi::LoadOp::eClear )
                .AddDepthTarget( data.mDepthImage, rhi::LoadOp::eClear ) );
            context.SetViewport( rhi::ViewportState{}
                .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

            // Meshlets exist only where mesh shaders do; their views stay cleared otherwise.
            if ( scene.mMeshletBuffer.mHandle || mMeshletDebugMode == MeshletDebugMode::eLevelsOfDetail ) {
                const auto addresses{ GetGeometryAddresses( context, scene, view, GeometryStream::eFinal ) };

                for ( const auto geometryClass: { GeometryClass::eOpaque, GeometryClass::eMask, GeometryClass::eBlend } ) {
                    RecordGeometryClass( context, scene, view, addresses, GeometryStream::eFinal, geometryClass, pipelines, parameters );
                }
            }

            context.EndRender();
        } ) );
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
        if ( !graph.GetFlags().Has( FrameGraphFlagsBits::EnableDebugResources ) ) {
            return;
        }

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

        graph.AddTask( FGTask::Transfer( "Armature_Upload", kPassGroup )
            .CopyDestination( vertices )
            .CopyDestination( bones )
            .RunsWhen( [this] { return mArmatureMode != ArmatureDebugMode::eDisabled; } )
            .Executes( [this, vertices, bones]( TransferContext& ctx, core::Blackboard& ) {
                GatherArmatures();

                if ( !mArmatureBones.empty() ) {
                    const auto mesh{ BuildBoneMesh() };
                    ctx.Upload( vertices, 0, mesh.data(), sizeof( mesh ) );
                    ctx.Upload( bones, 0, mArmatureBones.data(), mArmatureBones.size() * sizeof( ArmatureBone ) );
                }
            } ) );

        graph.AddTask( FGTask::Raster( "Armature_Render", kPassGroup )
            .Reads( FGPipelineStage::eVertexShader, vertices )
            .Reads( FGPipelineStage::eVertexShader, bones )
            .Reads( FGPipelineStage::eVertexShader, graph.GetData<CameraModuleInfo>().mCameraData )
            .DepthAttachment( depth )
            .ColorAttachment( graph.GetData<PresentationPassData>().mColorImage )
            .RunsWhen( [this] { return mArmatureMode != ArmatureDebugMode::eDisabled; } )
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

        graph.AddTask( FGTask::Raster( "SimpleTriangle", kTestPassGroup )
            .ColorAttachment( passData.mColorTarget )
            .DepthAttachment( passData.mDepthTarget )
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
        info.mImportedTexture = graph.ImportTexture( "Resources/Textures/texture.png" );

        const auto &formatInfo{ rhi::GetFormatInfo( renderer::rhi::Format::eRGBA8_UNORM ) };
        auto bufferDesc{ FGBufferDescription{}
            .SetName( "TexturePass_Pipeline01_ReadbackBuffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | 
                renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( 1920 * 1080 * formatInfo.mBytesPerBlock )
            .SetHeapType( renderer::rhi::HeapType::eReadback ) };
        info.mReadBackBuffer = graph.Create( bufferDesc );

        graph.AddTask( FGTask::Raster( "SimpleTexture", kTestPassGroup )
            .ColorAttachment( info.mColorTarget )
            .DepthAttachment( info.mDepthTarget )
            .Reads( FGPipelineStage::ePixelShader, info.mImportedTexture )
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

        // Maybe change this to compute

        graph.AddTask( FGTask::Transfer( "SimpleTexture_Readback", kTestPassGroup )
            .CopyDestination( info.mReadBackBuffer )
            .CopySource( info.mColorTarget )
            .Executes( []( TransferContext &ctx, core::Blackboard &b ) {
                const auto &texturePassData{ b.Get<TexturePassData>() };

                // Try doing this with a compute shader instead
                // This takes a lot, in Nsight Graphics this shows 0.32ms
                ctx.CopyTextureToBuffer( texturePassData.mColorTarget, texturePassData.mReadBackBuffer );
            } ) );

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

                const auto folder{ filesystem::CacheDirectories::GetUserDirectory( filesystem::CacheDirectories::kImagesFolder ).GetPathTyped<std::filesystem::path>() };
                std::error_code error{};
                std::filesystem::create_directories( folder, error );
                asset::WriteImage( filesystem::Path{ folder / "SimpleTexture.png" }, blob.data(), 1920, 1080, asset::ImageFormat::eRGBA8_UINT );
            }, false );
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

        graph.AddTask( FGTask::Compute( "SimpleCompute", kTestPassGroup )
            .Writes( simpleCompute.mComputeBuffer )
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

        graph.AddTask( FGTask::Transfer( "SimpleCompute_Readback", kTestPassGroup )
            .CopyDestination( simpleCompute.mReadbackBuffer )
            .CopySource( simpleCompute.mComputeBuffer )
            .RunsOnce()
            .Executes( []( TransferContext &ctx, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<SimpleCompute>() };
                ctx.CopyBuffer( data.mComputeBuffer, data.mReadbackBuffer );
            } ) );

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
