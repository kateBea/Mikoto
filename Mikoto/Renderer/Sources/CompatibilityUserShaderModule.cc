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
#include <cstring>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityUserShaderModule.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static constexpr eastl::string_view kUploadPass{ "Compatibility.ProjectShaderWords" };

    // The words' texture: four words a texel.
    static constexpr usize kTexelBytes{ 4 * sizeof( u32 ) };
    static constexpr usize kRowBytes{ kUserWordColumns * kTexelBytes };

    static auto GetEffectPass( const material::PostProcessStage stage ) -> eastl::string_view {
        return stage == material::PostProcessStage::eBeforeToneMapping ? "Compatibility.EffectsBeforeToneMapping" : "Compatibility.EffectsAfterToneMapping";
    }

    auto CompatibilityUserShaderModule::Register( FrameGraph &graph ) -> void {
        mRows = 1;
        mWords = graph.Create( FGTextureDescription{}
            .SetName( "Compatibility.ProjectShaderWords" )
            .SetWidth( kUserWordColumns )
            .SetHeight( mRows )
            .SetFormat( rhi::Format::eRGBA32_UINT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

        graph.AddTask( FGTask::Transfer( kUploadPass, kPassGroup )
            .CopyDestination( mWords )
            .Executes( [this]( TransferContext &context ) {
                context.UploadTexture( mWords, mBytes.data(), mBytes.size() );
            } ) );
    }

    auto CompatibilityUserShaderModule::DeclareReads( FGTask &task ) const -> void {
        task.Samples( mWords );
    }

    auto CompatibilityUserShaderModule::RegisterEffects( FrameGraph &graph, const CompatibilityTargets &targets, const material::PostProcessStage stage,
        const FGTextureHandle color, const rhi::Format format ) -> void {
        auto &state{ mStages[static_cast<usize>( stage )] };
        const eastl::string name{ GetEffectPass( stage ) };
        state.mFormat = format;
        state.mOther = graph.Create( FGTextureDescription{}
            .SetName( name + "_Other" )
            .SetWidth( targets.mSize.mWidth )
            .SetHeight( targets.mSize.mHeight )
            .SetFormat( format )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        auto copy{ FGPipelineDescription{}
            .SetName( name + "_Copy" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( format )
            .PushShader( "UserScreenEffect_Vert.slang", FGStageType::eVertex )
            .PushShader( "UserScreenCopy_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel ) };

        for ( const auto &binding: GetUserSlotBindings() ) {
            copy.AddBinding( binding );
        }

        state.mCopyPipeline = graph.Create( copy );

        graph.AddTask( FGTask::Raster( name, kPassGroup )
            .SwitchableTarget( color )
            .SwitchableTarget( state.mOther )
            .Samples( targets.mSceneDepth )
            .Samples( targets.mFallback )
            .Samples( mWords )
            .Executes( [this, &targets, &state, color]( RasterContext &context ) {
                RunEffects( context, targets, state, color );
            } ) );
    }

    auto CompatibilityUserShaderModule::PlaceBytes( const eastl::span<const ubyte> bytes ) -> u32 {
        const auto first{ ( mBytes.size() + kTexelBytes - 1 ) / kTexelBytes * kTexelBytes };
        mBytes.resize( first + bytes.size() );
        eastl::copy( bytes.begin(), bytes.end(), mBytes.data() + first );
        return static_cast<u32>( first / kTexelBytes );
    }

    auto CompatibilityUserShaderModule::PlaceBuffer( const UserBuffer &buffer ) -> u32 {
        const auto placed{ eastl::find_if( mPlaced.begin(), mPlaced.end(), [&buffer]( const PlacedBuffer &other ) { return other.mBuffer == &buffer; } ) };

        if ( placed != mPlaced.end() ) {
            return placed->mFirst;
        }

        return mPlaced.emplace_back( PlacedBuffer{ .mBuffer = &buffer, .mFirst = PlaceBytes( buffer.mBytes ) } ).mFirst;
    }

    auto CompatibilityUserShaderModule::Place( const UserCallMemory &memory, const UserCallParameters &parameters, const u32 firstTexture, Item &item ) -> bool {
        item.mCall.mParameters = PlaceBytes( { memory.mBytes.data() + parameters.mFirstByte, parameters.mByteCount } );
        auto texture{ firstTexture };

        for ( const auto &use: memory.GetUses( parameters ) ) {
            u32 number{};

            if ( use.mBuffer ) {
                number = PlaceBuffer( *use.mBuffer );
            }
            else if ( texture == kUserTextureSlots ) {
                return false;
            }
            else {
                item.mImages[texture] = use.mImage;
                number = texture++;
            }

            std::memcpy( mBytes.data() + item.mCall.mParameters * kTexelBytes + use.mOffset, &number, sizeof( number ) );
        }

        return true;
    }

    auto CompatibilityUserShaderModule::GatherDraws( const UserShaderWorld &world, const scene::Camera &camera ) -> void {
        const auto viewProjection{ camera.GetViewProjection() };

        for ( const auto &draw: world.GetDraws() ) {
            // Counts from a buffer come from what computes, which doesn't run here.
            if ( draw.mArguments || !draw.IsShown( viewProjection ) ) {
                continue;
            }

            Item item{
                .mPipeline = draw.mShader->GetDrawPipeline( draw.mState ),
                .mCall = mFrame,
                .mVertexCount = draw.mVertexCount,
                .mInstanceCount = draw.mInstanceCount,
            };

            if ( !item.mPipeline ) {
                continue;
            }

            if ( !Place( world.GetDrawMemory(), draw.mParameters, 0, item ) ) {
                mScreenEffects.ReportOnce( string::Format( "'{}' uses more than {} textures, which Direct3D 11 and OpenGL have no room for.",
                    draw.mShader->GetPath().GetC_Str(), kUserTextureSlots ) );
                continue;
            }

            item.mCall.mTransform = draw.mTransform;

            if ( draw.mMesh ) {
                item.mCall.mVertices = PlaceBuffer( *draw.mMesh->mVertices );
                item.mCall.mIndices = PlaceBuffer( *draw.mMesh->mIndices );
            }

            mDraws.push_back( eastl::move( item ) );
        }
    }

    auto CompatibilityUserShaderModule::GatherEffects( const scene::World &world, const scene::Camera &camera, const material::PostProcessStage stage ) -> void {
        auto &state{ mStages[static_cast<usize>( stage )] };

        for ( const auto &found: mScreenEffects.Collect( &world, &camera, stage ) ) {
            UserCallParameters parameters{};

            if ( const auto problem{ mEffectMemory.Pack( found.mValues, *found.mLayout, parameters ) }; !problem.empty() ) {
                mScreenEffects.ReportOnce( DescribeEffectProblem( found, problem ) );
                continue;
            }

            Item item{
                .mPipeline = found.mShader->GetEffectPipeline( found.mLayout->mStruct, state.mFormat ),
                .mCall = mFrame,
                .mVertexCount = kFullscreenTriangleVertexCount,
            };
            item.mCall.mWeight = found.mWeight;
            item.mCall.mHasDepth = 1;

            if ( !item.mPipeline ) {
                continue;
            }

            if ( Place( mEffectMemory, parameters, kUserFirstOwnTexture, item ) ) {
                state.mEffects.push_back( eastl::move( item ) );
            }
            else {
                mScreenEffects.ReportOnce( DescribeEffectProblem( found, string::Format( "it uses more than {} textures, which Direct3D 11 and OpenGL have no room for",
                    kUserTextureSlots - kUserFirstOwnTexture ) ) );
            }
        }
    }

    auto CompatibilityUserShaderModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, const uint2 size, const f32 exposure ) -> void {
        MKT_BEGIN_PROFILER();

        mBytes.clear();
        mPlaced.clear();
        mDraws.clear();
        mEffectMemory.Clear();

        for ( auto &stage: mStages ) {
            stage.mEffects.clear();
        }

        if ( world && camera ) {
            const auto &projection{ camera->GetProjection() };
            const auto &view{ camera->GetViewMatrix() };
            mFrame = UserSlotCall{
                .mView = view,
                .mProjection = projection,
                .mInverseProjection = glm::inverse( projection ),
                .mInverseViewProjection = glm::inverse( projection * view ),
                .mViewPosition = float4{ camera->GetPosition(), 1.0f },
                .mTime = static_cast<f32>( world->GetTime().mPreviewTime ),
                .mDeltaTime = world->GetTime().mDelta,
                .mFrameIndex = static_cast<u32>( RenderSystem::Get().GetFrameIndex() ),
                .mViewSize = size,
                .mExposure = exposure,
            };

            if ( const auto *shaders{ world->GetRenderState()->FindExtension<UserShaderWorld>() } ) {
                GatherDraws( *shaders, *camera );
            }

            for ( const auto stage: { material::PostProcessStage::eBeforeToneMapping, material::PostProcessStage::eAfterToneMapping } ) {
                if ( mStages[static_cast<usize>( stage )].mOther.mHandle ) {
                    GatherEffects( *world, *camera, stage );
                }
            }
        }

        for ( const auto stage: { material::PostProcessStage::eBeforeToneMapping, material::PostProcessStage::eAfterToneMapping } ) {
            const auto &state{ mStages[static_cast<usize>( stage )] };

            if ( state.mOther.mHandle ) {
                SetPassEnabled( graph, GetEffectPass( stage ), !state.mEffects.empty() );
            }
        }

        SetPassEnabled( graph, kUploadPass, !mBytes.empty() );

        if ( mBytes.empty() ) {
            return;
        }

        // Whole rows, and no new texture for every little more.
        mRows = eastl::max( mRows, std::bit_ceil( static_cast<u32>( ( mBytes.size() + kRowBytes - 1 ) / kRowBytes ) ) );
        mBytes.resize( mRows * kRowBytes );
        graph.PrepareResources( [this]( FGResourcePreparationContext &context, Blackboard & ) {
            context.ResizeTexture( mWords, kUserWordColumns, mRows );
        } );
    }

    auto CompatibilityUserShaderModule::Bind( RasterContext &context, const CompatibilityTargets &targets, const Item &item ) const -> void {
        context.BindConstants( kUserCallSlot, item.mCall );
        context.BindSampler( kUserSamplerSlot, targets.mClampSampler );
        context.BindTexture( kUserWordSlot, mWords );

        for ( u32 texture{}; texture < kUserTextureSlots; ++texture ) {
            if ( item.mImages[texture] ) {
                context.BindExternalTexture( kUserFirstTextureSlot + texture, item.mImages[texture] );
            }
            else {
                context.BindTexture( kUserFirstTextureSlot + texture, targets.mFallback );
            }
        }
    }

    auto CompatibilityUserShaderModule::DrawScene( RasterContext &context, const CompatibilityTargets &targets ) const -> void {
        for ( const auto &draw: mDraws ) {
            context.Bind( draw.mPipeline );
            Bind( context, targets, draw );
            context.Draw( draw.mVertexCount, draw.mInstanceCount );
        }
    }

    auto CompatibilityUserShaderModule::RunEffects( RasterContext &context, const CompatibilityTargets &targets, const Stage &stage, const FGTextureHandle color ) const -> void {
        auto source{ color };
        auto target{ stage.mOther };

        const auto draw{ [&]( const Item &item, const auto &pipeline ) {
            context.MakeTargetReadable( source );
            BeginCompatibilityTarget( context, target, {}, targets.mSize );
            context.Bind( pipeline );
            Bind( context, targets, item );
            context.BindTexture( kUserFirstTextureSlot + kUserPictureTexture, source );
            context.BindTexture( kUserFirstTextureSlot + kUserDepthTexture, targets.mSceneDepth );
            context.Draw( kFullscreenTriangleVertexCount );
            context.EndRender();
            eastl::swap( source, target );
        } };

        for ( const auto &effect: stage.mEffects ) {
            draw( effect, effect.mPipeline );
        }

        // Everything after this reads the first texture.
        if ( source.mHandle != color.mHandle ) {
            draw( Item{ .mCall = mFrame }, stage.mCopyPipeline );
        }
    }
}// namespace mikoto::renderer
