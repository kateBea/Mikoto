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


#include <cstring>

#include <EASTL/algorithm.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/TemporalModule.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/UserShaderModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/PostProcessVolume.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // What a frame record says about the view's images: a shader reads only what its task declared.
    static constexpr u32 kDepthImage{ 1u << 0 };
    static constexpr u32 kNormalsImage{ 1u << 1 };
    static constexpr u32 kMotionImage{ 1u << 2 };
    static constexpr u32 kImageCombinations{ 1u << 3 };

    // The frame records, one for each combination, then the parameters.
    static constexpr usize kFrameStride{ 64 };
    static constexpr usize kFrameBytes{ kImageCombinations * kFrameStride };

    MKT_STATIC_ASSERT( sizeof( UserShaderFrame ) <= kFrameStride, "A frame record has room for itself." );

    static constexpr eastl::array<cstr, static_cast<usize>( UserPassStage::eCount )> kStageNames{ "BeforeLighting", "AfterTransparency", "AfterDepthOfField", "AfterToneMapping" };

    static auto GetEffectTask( material::PostProcessStage stage ) -> cstr {
        return stage == material::PostProcessStage::eBeforeToneMapping ? "ProjectShaders_EffectsBeforeToneMapping" : "ProjectShaders_EffectsAfterToneMapping";
    }

    UserShaderModule::UserShaderModule( rhi::RenderResolution resolution )
        : mViewSize{ rhi::GetRenderDimensions( resolution ) } {
    }

    auto UserShaderModule::SetWorld( const scene::World *world ) -> void {
        mScene = world;
        mWorld = world ? world->GetRenderState()->FindExtension<UserShaderWorld>() : nullptr;
    }

    auto UserShaderModule::GetRequirements( const scene::World *scene ) -> UserShaderRequirements {
        if ( !scene || !RenderSystem::Get().GetUserShaders() ) {
            return {};
        }

        const auto *world{ scene->GetRenderState()->FindExtension<UserShaderWorld>() };
        UserShaderRequirements requirements{
            .mDraws = world && world->HasDrawn(),
            .mEffects = ScreenEffects::HasAny( *scene ),
            .mPasses = world ? world->GetPassRevision() : 0,
            .mNeedsRays = world && eastl::any_of( world->GetPasses().begin(), world->GetPasses().end(), []( const auto &pass ) { return pass->UsesScene(); } ),
        };

        return requirements;
    }

    auto UserShaderModule::NeedsRays() const -> bool {
        return eastl::any_of( mPasses.begin(), mPasses.end(), []( const PassInstance &pass ) {
            return pass.mPass->UsesScene();
        } );
    }

    // [Collecting]

    auto UserShaderModule::Prepare( const ViewFrame &frame ) -> void {
        mCamera = frame.mCamera;
        mFrameIndex = frame.mIndex;
        SetWorld( frame.mWorld );

        if ( !frame.mKey.mUserShaders.IsAny() ) {
            return;
        }

        MKT_BEGIN_PROFILER();

        mMemory.Clear();
        CollectDraws();
        CollectDrawUses();
        CollectEffects( material::PostProcessStage::eBeforeToneMapping );
        CollectEffects( material::PostProcessStage::eAfterToneMapping );

        for ( auto &pass: mPasses ) {
            pass.mFirstBytes.clear();

            for ( const auto &task: pass.mPass->mTasks ) {
                pass.mFirstBytes.push_back( mMemory.TakeBytes( { task.mMemory.mBytes.data(), task.mMemory.mBytes.size() } ) );
            }
        }
    }

    auto UserShaderModule::CollectDraws() -> void {
        mDraws.clear();

        if ( !mWorld || !mCamera ) {
            return;
        }

        const auto viewProjection{ mCamera->GetViewProjection() };

        for ( const auto &draw: mWorld->GetDraws() ) {
            if ( !draw.IsShown( viewProjection ) ) {
                continue;
            }

            if ( auto pipeline{ draw.mShader->GetDrawPipeline( draw.mState ) } ) {
                mDraws.push_back( Draw{
                    .mDraw = &draw,
                    .mPipeline = eastl::move( pipeline ),
                    .mParameters = mMemory.Take( mWorld->GetDrawMemory(), draw.mParameters ),
                } );
            }
        }
    }

    auto UserShaderModule::CollectDrawUses() -> void {
        mDrawUses.clear();

        const auto add{ [this]( const eastl::shared_ptr<UserBuffer> &buffer, const eastl::shared_ptr<UserTexture> &texture ) -> DrawUse & {
            const auto known{ eastl::find_if( mDrawUses.begin(), mDrawUses.end(), [&]( const DrawUse &use ) {
                return use.mBuffer == buffer && use.mTexture == texture;
            } ) };

            return known != mDrawUses.end() ? *known : mDrawUses.emplace_back( DrawUse{ .mBuffer = buffer, .mTexture = texture } );
        } };

        for ( const auto &draw: mDraws ) {
            for ( const auto &use: mMemory.GetUses( draw.mParameters ) ) {
                auto &entry{ add( use.mBuffer, use.mBuffer ? nullptr : use.mTexture ) };
                entry.mIsRead |= !use.mWrites;
                entry.mIsWritten |= use.mWrites;
            }

            if ( const auto &mesh{ draw.mDraw->mMesh } ) {
                add( mesh->mVertices, nullptr ).mIsRead = true;
                add( mesh->mIndices, nullptr ).mIsRead = true;
            }

            if ( const auto &arguments{ draw.mDraw->mArguments } ) {
                add( arguments, nullptr ).mIsArguments = true;
            }
        }
    }

    auto UserShaderModule::CollectEffects( material::PostProcessStage stage ) -> void {
        auto &effects{ mEffects[static_cast<usize>( stage )] };
        effects.clear();

        for ( const auto &found: mScreenEffects.Collect( mScene, mCamera, stage ) ) {
            Effect effect{ .mWeight = found.mWeight };

            if ( const auto problem{ mMemory.Pack( found.mValues, *found.mLayout, effect.mParameters ) }; !problem.empty() ) {
                mScreenEffects.ReportOnce( DescribeEffectProblem( found, problem ) );
                continue;
            }

            effect.mPipeline = found.mShader->GetEffectPipeline( found.mLayout->mStruct, mPictureFormat );

            if ( effect.mPipeline ) {
                effects.push_back( eastl::move( effect ) );
            }
        }
    }

    // [Parameters]

    auto UserShaderModule::RegisterUpload( FrameGraph &graph, const UserShaderRequirements &requirements ) -> void {
        mPictureFormat = graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat;
        if ( !requirements.IsAny() ) {
            return;
        }

        mSamplers = UserSamplers::Create( graph );
        mParameters = graph.Create( FGBufferDescription{}
            .SetName( "ProjectShaders_Parameters" )
            .SetSizeBytes( kFrameBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        graph.AddTask( FGTask::Transfer( "ProjectShaders_ViewUpload", kPassGroup )
            .CopyDestination( mParameters )
            .RunsWhen( [this] { return !mMemory.mBytes.empty() || !mPasses.empty(); } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                Upload( context, blackboard );
            } ) );
    }

    auto UserShaderModule::Upload( TransferContext &context, Blackboard &blackboard ) -> void {
        const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
        const auto *temporal{ blackboard.TryGet<TemporalModuleInfo>() };

        for ( const auto &pass: mPasses ) {
            for ( usize task{}; task < pass.mPass->mTasks.size(); ++task ) {
                PatchTask( context, pass, task );
            }
        }

        const auto find{ [&]( u32 images, u32 image, FGTextureHandle texture ) {
            return ( images & image ) != 0 && texture.mHandle != 0 ? context.GetSRV( texture ) : kNoUserResource;
        } };

        UserShaderFrame frame{
            .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
            .mTime = mScene ? static_cast<f32>( mScene->GetTime().mPreviewTime ) : 0.0f,
            .mDeltaTime = mScene ? mScene->GetTime().mDelta : 0.0f,
            .mFrameIndex = static_cast<u32>( mFrameIndex ),
            .mViewSize = mViewSize,
        };
        mSamplers.Fill( context, frame );

        ( void )context.EnsureBufferCapacity( mParameters, kFrameBytes + mMemory.mBytes.size() );

        for ( u32 images{}; images < kImageCombinations; ++images ) {
            frame.mDepth = find( images, kDepthImage, prepass.mPrepassDepthTarget );
            frame.mNormals = find( images, kNormalsImage, prepass.mGBufferNormalTarget );
            frame.mMotion = find( images, kMotionImage, temporal ? temporal->mMotion : FGTextureHandle{} );
            context.UploadValue( mParameters, images * kFrameStride, frame );
        }

        if ( !mMemory.mBytes.empty() ) {
            context.Upload( mParameters, kFrameBytes, mMemory.mBytes.data(), mMemory.mBytes.size() );
        }
    }

    auto UserShaderModule::MakeCall( PassContext &context, usize firstByte, u32 images ) const -> UserShaderCall {
        const auto address{ context.GetAddress( mParameters ) };

        return UserShaderCall{
            .mParameters = address + kFrameBytes + firstByte,
            .mFrame = address + images * kFrameStride,
        };
    }

    // [Draws]

    auto UserShaderModule::RegisterDraws( FrameGraph &graph ) -> void {
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        auto task{ FGTask::Raster( "ProjectShaders_Draws", kPassGroup ) };

        // One declaration for each resource, written when any draw writes it.
        const auto getBuffers{ [this]( auto isWanted ) {
            return [this, isWanted] {
                eastl::vector<FGFrameBuffer> buffers{};

                for ( const auto &use: mDrawUses ) {
                    if ( use.mBuffer && isWanted( use ) ) {
                        buffers.push_back( { .mShared = use.mBuffer->mStorage } );
                    }
                }

                return buffers;
            };
        } };

        for ( const bool isWritten: { false, true } ) {
            const auto isWanted{ [isWritten]( const DrawUse &use ) {
                return use.mIsWritten == isWritten && ( use.mIsRead || use.mIsWritten );
            } };
            const auto access{ isWritten ? FGResourceAccess::eWrite : FGResourceAccess::eRead };
            const auto buffers{ graph.ImportBuffers( "ProjectShaders_DrawBuffers", getBuffers( isWanted ) ) };
            const auto textures{ graph.ImportTextures( "ProjectShaders_DrawTextures", [this, isWanted] {
                eastl::vector<FGFrameTexture> images{};

                for ( const auto &use: mDrawUses ) {
                    if ( use.mTexture && isWanted( use ) ) {
                        images.push_back( { .mShared = use.mTexture->mStorage } );
                    }
                }

                return images;
            } ) };

            for ( const auto stage: { FGPipelineStage::eVertexShader, FGPipelineStage::ePixelShader } ) {
                task.Uses( stage, buffers, access )
                    .Uses( stage, textures, access );
            }
        }

        const auto arguments{ graph.ImportBuffers( "ProjectShaders_DrawArguments", getBuffers( []( const DrawUse &use ) {
            return use.mIsArguments && !use.mIsWritten;
        } ) ) };

        graph.AddTask( task.Uses( FGPipelineStage::eIndirectArgument, arguments, FGResourceAccess::eRead )
            .Reads( FGPipelineStage::eVertexShader, mParameters )
            .Reads( FGPipelineStage::ePixelShader, mParameters )
            .Reads( FGPipelineStage::eVertexShader, camera )
            .Reads( FGPipelineStage::ePixelShader, camera )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .RunsWhen( [this] { return !mDraws.empty(); } )
            .Executes( [this]( RasterContext &context, Blackboard &blackboard ) {
                RunDraws( context, blackboard );
            } ) );

    }

    auto UserShaderModule::RunDraws( RasterContext &context, Blackboard &blackboard ) -> void {
        constexpr u32 kArgumentsStride{ sizeof( DrawIndirectCommand ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( mViewSize.x ), static_cast<i32>( mViewSize.y ) } )
            .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad )
            .AddRenderTarget( blackboard.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad ) );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( mViewSize.x ), static_cast<f32>( mViewSize.y ) ) ) );

        for ( const auto &item: mDraws ) {
            const auto &draw{ *item.mDraw };
            auto call{ MakeCall( context, item.mParameters.mFirstByte, 0 ) };
            call.mTransform = draw.mTransform;

            if ( draw.mMesh ) {
                auto vertices{ draw.mMesh->mVertices->mStorage->mBuffer };
                auto indices{ draw.mMesh->mIndices->mStorage->mBuffer };
                call.mVertices = vertices->GetShaderDeviceAddress();
                call.mIndices = indices->GetShaderDeviceAddress();
            }

            context.Bind( item.mPipeline );
            context.SetParameters( call );

            if ( draw.mArguments ) {
                context.DrawIndirect( DrawIndirectState{}
                    .SetBuffer( context.Find( draw.mArguments->mStorage->mBuffer ) )
                    .SetDrawCount( 1 )
                    .SetFirstDraw( draw.mArgumentsOffset / kArgumentsStride ) );
            }
            else {
                context.Draw( draw.mVertexCount, draw.mInstanceCount );
            }
        }

        context.EndRender();
    }

    // [Effects]

    auto UserShaderModule::RegisterEffects( FrameGraph &graph, material::PostProcessStage stage, FGTextureHandle color ) -> void {
        const auto other{ graph.CreateTransient( FGTextureDescription{}
            .SetName( string::Format( "{}_Other", GetEffectTask( stage ) ) )
            .SetWidth( mViewSize.x )
            .SetHeight( mViewSize.y )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( mPictureFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) ) };

        if ( mCopyPipeline.mHandle == 0 ) {
            mCopyPipeline = graph.Create( FGPipelineDescription{}
                .SetName( "ProjectShaders_CopyPipeline" )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( rhi::PrimitiveTopology::eTriangleList )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( false )
                .SetDepthWrite( false )
                .SetBlendEnable( false )
                .AddColorFormat( mPictureFormat )
                .PushShader( "UserScreenEffect_Vert.slang", FGStageType::eVertex )
                .PushShader( "UserScreenCopy_Frag.slang", FGStageType::ePixel ) );
        }

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        auto task{ FGTask::Raster( GetEffectTask( stage ), kPassGroup ) };

        task.SwitchableTarget( color )
            .SwitchableTarget( other )
            .Reads( FGPipelineStage::eVertexShader, mParameters )
            .Reads( FGPipelineStage::ePixelShader, mParameters )
            .Reads( FGPipelineStage::ePixelShader, graph.GetData<CameraModuleInfo>().mCameraData )
            .Samples( prepass.mPrepassDepthTarget );

        if ( prepass.mGBufferNormalTarget.mHandle != 0 ) {
            task.Samples( prepass.mGBufferNormalTarget );
        }

        graph.AddTask( task.RunsWhen( [this, stage] { return !mEffects[static_cast<usize>( stage )].empty(); } )
            .Executes( [this, stage, color, other]( RasterContext &context, Blackboard &blackboard ) {
                RunEffects( context, blackboard, stage, color, other );
            } ) );
    }

    // Each effect reads the picture the last one left and draws the next into the other texture.
    auto UserShaderModule::RunEffects( RasterContext &context, Blackboard &, material::PostProcessStage stage, FGTextureHandle color, FGTextureHandle other ) -> void {
        auto source{ color };
        auto target{ other };

        const auto draw{ [&]( UserShaderCall call, const auto &pipeline ) {
            context.MakeTargetReadable( source );
            call.mColor = context.GetSRV( source );

            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<i32>( mViewSize.x ), static_cast<i32>( mViewSize.y ) } )
                .AddRenderTarget( target, rhi::kColorTransparent, rhi::LoadOp::eClear ) );
            context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( mViewSize.x ), static_cast<f32>( mViewSize.y ) ) ) );
            context.Bind( pipeline );
            context.SetParameters( call );
            context.Draw( 3 );
            context.EndRender();

            eastl::swap( source, target );
        } };

        for ( const auto &effect: mEffects[static_cast<usize>( stage )] ) {
            auto call{ MakeCall( context, effect.mParameters.mFirstByte, kDepthImage | kNormalsImage ) };
            call.mWeight = effect.mWeight;
            draw( call, effect.mPipeline );
        }

        // Everything after this reads the first texture.
        if ( source.mHandle != color.mHandle ) {
            draw( MakeCall( context, 0, 0 ), mCopyPipeline );
        }
    }

    // [Passes]

    auto UserShaderModule::RegisterPasses( FrameGraph &graph, UserPassStage stage, FGTextureHandle color, const RayTracingModule *rays ) -> void {
        if ( !mWorld ) {
            return;
        }

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto *temporal{ graph.TryGetData<TemporalModuleInfo>() };

        for ( const auto &pass: mWorld->GetPasses() ) {
            if ( pass->mStage != stage ) {
                continue;
            }

            PassInstance instance{
                .mPass = pass,
                .mColor = color,
                .mDepth = prepass.mPrepassDepthTarget,
                .mNormals = prepass.mGBufferNormalTarget,
                .mMotion = temporal ? temporal->mMotion : FGTextureHandle{},
                .mScene = rays ? rays->GetSceneAccelerationStructure() : FGAccelerationStructureHandle{},
            };

            for ( const auto &texture: pass->mTextures ) {
                const auto size{ texture.GetSize( mViewSize ) };

                instance.mTextures.push_back( graph.CreateTransient( FGTextureDescription{}
                    .SetName( string::Format( "{}_{}", pass->mName.c_str(), texture.mName.c_str() ) )
                    .SetWidth( size.x )
                    .SetHeight( size.y )
                    .SetDimensions( rhi::TextureDimension::eTexture2D )
                    .SetFormat( texture.mFormat )
                    .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) ) );
            }

            for ( const auto &buffer: pass->mBuffers ) {
                instance.mBuffers.push_back( graph.Create( FGBufferDescription{}
                    .SetName( string::Format( "{}_{}", pass->mName.c_str(), buffer.mName.c_str() ) )
                    .SetElementsSize( buffer.mCount, buffer.mStride )
                    .SetUsage( rhi::BufferUsageFlagsBits::Structured ) ) );
            }

            mPasses.push_back( eastl::move( instance ) );

            for ( usize task{}; task < pass->mTasks.size(); ++task ) {
                RegisterTask( graph, mPasses.size() - 1, task );
            }
        }
    }

    auto UserShaderModule::RegisterTask( FrameGraph &graph, usize pass, usize task ) -> void {
        const auto &instance{ mPasses[pass] };
        const auto &declared{ instance.mPass->mTasks[task] };
        const auto name{ string::Format( "ProjectPass_{}_{}_{}", kStageNames[static_cast<usize>( instance.mPass->mStage )], instance.mPass->mName.c_str(), declared.mName.c_str() ) };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto shader{ declared.mDraws ? FGPipelineStage::ePixelShader : FGPipelineStage::eComputeShader };

        auto node{ declared.mDraws ? FGTask::Raster( name, kPassGroup ) : FGTask::Compute( name, kPassGroup ) };
        node.Reads( shader, mParameters )
            .Reads( shader, camera );

        if ( declared.mDraws ) {
            node.Reads( FGPipelineStage::eVertexShader, mParameters )
                .Reads( FGPipelineStage::eVertexShader, camera );
        }

        for ( const auto &use: declared.mUses ) {
            // Those that live longer than a frame come from a source ( UseOwnResources ).
            if ( use.mBuffer || use.mTexture ) {
                continue;
            }

            if ( use.mResource.mKind == UserPassResource::Kind::eScene ) {
                if ( instance.mScene.mHandle != 0 ) {
                    node.Reads( shader, instance.mScene );
                }

                continue;
            }

            if ( use.mResource.mKind == UserPassResource::Kind::eBuffer ) {
                const auto buffer{ instance.mBuffers[use.mResource.mIndex] };

                if ( use.mAccess == UserPassAccess::eWrite ) {
                    node.Writes( shader, buffer );
                }
                else {
                    node.Reads( shader, buffer );
                }

                continue;
            }

            const auto texture{ FindTexture( instance, use.mResource ) };

            // An image this view doesn't have: the shader sees none.
            if ( texture.mHandle == 0 ) {
                continue;
            }

            switch ( use.mAccess ) {
                case UserPassAccess::eRead: node.Samples( shader, texture ); break;
                case UserPassAccess::eWrite: node.Writes( shader, texture ); break;
                case UserPassAccess::eTarget: node.ColorAttachment( texture ); break;
                case UserPassAccess::eDepth: node.DepthAttachment( texture ); break;
            }
        }

        UseOwnResources( graph, node, instance.mPass, task, shader );
        node.RunsWhen( [this, pass, task] { return !mPasses[pass].mPass->mTasks[task].mCommands.empty(); } );

        if ( declared.mDraws ) {
            node.Executes( [this, pass, task]( RasterContext &context ) {
                RunRaster( context, mPasses[pass], task );
            } );
        }
        else {
            node.Executes( [this, pass, task]( ComputeContext &context ) {
                RunCompute( context, mPasses[pass], task );
            } );
        }

        // A script may look at its result without anything in the picture depending on it.
        const bool writesOwn{ eastl::any_of( declared.mUses.begin(), declared.mUses.end(), []( const UserPassUse &use ) {
            return ( use.mBuffer || use.mTexture ) && use.mAccess != UserPassAccess::eRead;
        } ) };

        graph.AddTask( node.KeepAlive( writesOwn ) );

    }

    auto UserShaderModule::UseOwnResources( FrameGraph &graph, FGTask &node, const eastl::shared_ptr<UserPass> &pass, const usize task, const FGPipelineStage shader ) -> void {
        for ( const auto access: { UserPassAccess::eRead, UserPassAccess::eWrite, UserPassAccess::eTarget, UserPassAccess::eDepth } ) {
            const auto &uses{ pass->mTasks[task].mUses };
            const auto stage{ access == UserPassAccess::eTarget ? FGPipelineStage::eRenderTarget : shader };
            const auto graphAccess{ access == UserPassAccess::eRead ? FGResourceAccess::eRead : FGResourceAccess::eWrite };

            if ( eastl::any_of( uses.begin(), uses.end(), [access]( const UserPassUse &use ) { return use.mBuffer && use.mAccess == access; } ) ) {
                node.Uses( shader, graph.ImportBuffers( pass->mName, [pass, task, access] {
                    eastl::vector<FGFrameBuffer> buffers{};

                    for ( const auto &use: pass->mTasks[task].mUses ) {
                        if ( use.mBuffer && use.mAccess == access ) {
                            buffers.push_back( { .mShared = use.mBuffer->mStorage } );
                        }
                    }

                    return buffers;
                } ), graphAccess );
            }

            if ( eastl::any_of( uses.begin(), uses.end(), [access]( const UserPassUse &use ) { return use.mTexture && use.mAccess == access; } ) ) {
                node.Uses( stage, graph.ImportTextures( pass->mName, [pass, task, access] {
                    eastl::vector<FGFrameTexture> textures{};

                    for ( const auto &use: pass->mTasks[task].mUses ) {
                        if ( use.mTexture && use.mAccess == access ) {
                            textures.push_back( { .mShared = use.mTexture->mStorage } );
                        }
                    }

                    return textures;
                } ), graphAccess );
            }
        }
    }

    auto UserShaderModule::FindTexture( const PassInstance &pass, UserPassResource resource ) const -> FGTextureHandle {
        switch ( resource.mKind ) {
            case UserPassResource::Kind::eColor: return pass.mColor;
            case UserPassResource::Kind::eDepth: return pass.mDepth;
            case UserPassResource::Kind::eNormals: return pass.mNormals;
            case UserPassResource::Kind::eMotion: return pass.mMotion;
            case UserPassResource::Kind::eTexture: return pass.mTextures[resource.mIndex];
            default: return {};
        }
    }

    auto UserShaderModule::GetTextureSize( const PassInstance &pass, UserPassResource resource ) const -> uint2 {
        return resource.mKind == UserPassResource::Kind::eTexture ? pass.mPass->mTextures[resource.mIndex].GetSize( mViewSize ) : mViewSize;
    }

    auto UserShaderModule::GetTextureFormat( const PassInstance &pass, UserPassResource resource ) const -> rhi::Format {
        return resource.mKind == UserPassResource::Kind::eTexture ? pass.mPass->mTextures[resource.mIndex].mFormat : mPictureFormat;
    }

    auto UserShaderModule::PatchTask( TransferContext &context, const PassInstance &pass, usize task ) -> void {
        const auto &declared{ pass.mPass->mTasks[task] };

        for ( const auto &command: declared.mCommands ) {
            for ( const auto &use: declared.mMemory.GetUses( command.mParameters ) ) {
                if ( !use.mPassResource ) {
                    continue;
                }

                const auto resource{ *use.mPassResource };
                auto *target{ mMemory.mBytes.data() + pass.mFirstBytes[task] + command.mParameters.mFirstByte + use.mOffset };
                auto index{ kNoUserResource };

                // Its name takes two numbers ( RayScene in Mikoto.slang ).
                if ( resource.mKind == UserPassResource::Kind::eScene ) {
                    const auto scene{ pass.mScene.mHandle != 0 ? context.GetRayScene( pass.mScene ) : u64{ kNoUserResource } };
                    std::memcpy( target, &scene, sizeof( scene ) );
                    continue;
                }

                if ( resource.mKind == UserPassResource::Kind::eBuffer ) {
                    const auto buffer{ pass.mBuffers[resource.mIndex] };
                    index = use.mWrites ? context.GetUAV( buffer ) : context.GetSRV( buffer );
                }
                else if ( const auto texture{ FindTexture( pass, resource ) }; texture.mHandle != 0 ) {
                    index = use.mWrites ? context.GetUAV( texture ) : context.GetSRV( texture );
                }

                std::memcpy( target, &index, sizeof( index ) );
            }
        }
    }

    // The view's images that a task declared it reads.
    static auto GetDeclaredImages( const UserPassTask &task ) -> u32 {
        u32 images{};

        for ( const auto &use: task.mUses ) {
            if ( use.mAccess != UserPassAccess::eRead || use.mBuffer || use.mTexture ) {
                continue;
            }

            images |= use.mResource.mKind == UserPassResource::Kind::eDepth ? kDepthImage : 0;
            images |= use.mResource.mKind == UserPassResource::Kind::eNormals ? kNormalsImage : 0;
            images |= use.mResource.mKind == UserPassResource::Kind::eMotion ? kMotionImage : 0;
        }

        return images;
    }

    auto UserShaderModule::RunCompute( ComputeContext &context, const PassInstance &pass, usize task ) -> void {
        const auto &declared{ pass.mPass->mTasks[task] };
        const auto images{ GetDeclaredImages( declared ) };
        bool isFirst{ true };

        for ( const auto &command: declared.mCommands ) {
            // The graph waits between tasks; within one, each command sees what the last one wrote.
            if ( !isFirst ) {
                context.WaitForBufferWrites();
            }

            isFirst = false;
            auto groups{ command.mGroups };

            if ( command.mKind == UserPassCommand::Kind::eDispatchPixels ) {
                const auto size{ GetTextureSize( pass, command.mPixels ) };
                groups = { ( size.x + command.mGroupSize.x - 1 ) / command.mGroupSize.x, ( size.y + command.mGroupSize.y - 1 ) / command.mGroupSize.y, 1 };
            }

            context.Bind( command.mPipeline );
            context.SetParameters( MakeCall( context, pass.mFirstBytes[task] + command.mParameters.mFirstByte, images ) );
            context.Dispatch( groups.x, groups.y, groups.z );
        }
    }

    auto UserShaderModule::RunRaster( RasterContext &context, const PassInstance &pass, usize task ) -> void {
        const auto &declared{ pass.mPass->mTasks[task] };
        const auto images{ GetDeclaredImages( declared ) };
        const auto isTarget{ []( const UserPassUse &use ) { return use.mAccess == UserPassAccess::eTarget; } };
        const auto isDepth{ []( const UserPassUse &use ) { return use.mAccess == UserPassAccess::eDepth; } };
        const auto *target{ eastl::find_if( declared.mUses.begin(), declared.mUses.end(), isTarget ) };
        const bool hasDepth{ eastl::any_of( declared.mUses.begin(), declared.mUses.end(), isDepth ) };

        // A texture of the script keeps its picture; one that only lives in this frame starts empty with its first task.
        const auto &tasks{ pass.mPass->mTasks };
        const bool isOwn{ target->mTexture != nullptr };
        const bool isEmpty{ !isOwn && target->mResource.mKind == UserPassResource::Kind::eTexture &&
            eastl::none_of( tasks.begin(), tasks.begin() + task, [target]( const UserPassTask &earlier ) {
                return eastl::any_of( earlier.mUses.begin(), earlier.mUses.end(), [target]( const UserPassUse &use ) {
                    return !use.mBuffer && !use.mTexture && use.mResource == target->mResource;
                } );
            } ) };
        const auto size{ isOwn ? target->mTexture->mSize : GetTextureSize( pass, target->mResource ) };
        const auto format{ isOwn ? target->mTexture->mFormat : GetTextureFormat( pass, target->mResource ) };

        auto description{ RenderBeginDescription{}.SetRenderArea( rhi::Rect{ static_cast<i32>( size.x ), static_cast<i32>( size.y ) } ) };

        if ( hasDepth ) {
            description.AddDepthTarget( pass.mDepth, rhi::LoadOp::eLoad );
        }

        description.AddRenderTarget( isOwn ? context.Find( target->mTexture->mStorage->mTexture ) : FindTexture( pass, target->mResource ),
            rhi::kColorTransparent, isEmpty ? rhi::LoadOp::eClear : rhi::LoadOp::eLoad );

        context.BeginRender( description );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( static_cast<f32>( size.x ), static_cast<f32>( size.y ) ) ) );

        for ( const auto &command: declared.mCommands ) {
            auto state{ command.mState };
            state.mHasDepth = hasDepth;
            state.mColorFormat = format;

            const auto pipeline{ command.mShader->GetRevision() == command.mShaderRevision ? command.mShader->GetDrawPipeline( state ) : rhi::PipelineHandle{} };

            if ( !pipeline ) {
                continue;
            }

            context.Bind( pipeline );
            context.SetParameters( MakeCall( context, pass.mFirstBytes[task] + command.mParameters.mFirstByte, images ) );
            context.Draw( command.mVertexCount, command.mInstanceCount );
        }

        context.EndRender();
    }
}// namespace mikoto::graphics
