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

#include <cstddef>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Particles/CompatibilityParticleModule.hh>
#include <Particles/ParticleSimulatorComponent.hh>

namespace mikoto::particles {

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    // Match CompatibilityParticle.slang and CompatibilityParticle_Frag.slang.
    static constexpr u32 kViewSlot{ 1 };
    static constexpr u32 kSamplerSlot{ 2 };
    static constexpr u32 kPictureSlot{ 19 };

    static constexpr eastl::string_view kUploadPass{ "Compatibility.ParticleUpload" };
    static constexpr u32 kVerticesPerParticle{ 6 };
    static constexpr usize kInitialParticles{ 1024 };

    /** What a particle shows. */
    enum class CompatibilityParticleKind : u32 {
        eDisc,
        ePicture,
        eSmoke, /**< a picture that holds light from six sides */
    };

    struct alignas( 16 ) CompatibilityParticleParameters {
        float4 mRight{};
        float4 mUp{};
    };

    struct ParticleAttribute {
        rhi::Format mFormat{};
        u32 mOffset{};
    };

    // CompatibilityParticle_Vert.slang's inputs, in the order of its locations.
    static constexpr eastl::array kParticleAttributes{
        ParticleAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CompatibilityParticle, mPositionSize ) },
        ParticleAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CompatibilityParticle, mColor ) },
        ParticleAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CompatibilityParticle, mVelocityRotation ) },
        ParticleAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CompatibilityParticle, mAxisAspect ) },
        ParticleAttribute{ rhi::Format::eRGBA32_FLOAT, offsetof( CompatibilityParticle, mPivotLook ) },
        ParticleAttribute{ rhi::Format::eRGBA32_UINT, offsetof( CompatibilityParticle, mPicture ) },
        ParticleAttribute{ rhi::Format::eR32_UINT, offsetof( CompatibilityParticle, mFacing ) },
    };

    auto CompatibilityParticleModule::Register( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto description{ FGPipelineDescription{}
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetBlendEnable( true )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( kCompatibilityDepthFormat )
            .AddColorFormat( kCompatibilitySceneFormat )
            .PushShader( "../compatibility/slang/CompatibilityParticle_Vert.slang", FGStageType::eVertex )
            .PushShader( "../compatibility/slang/CompatibilityParticle_Frag.slang", FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kCompatibilityFrameSlot ) )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kViewSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kSamplerSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kPictureSlot ) )
            .AddVertexStream( rhi::VertexBindingDescription{}
                .SetBinding( 0 )
                .SetStride( sizeof( CompatibilityParticle ) )
                .SetInputRate( rhi::InputRate::ePerInstance ) ) };
        CompatibilityEnvironmentModule::AddSourceBindings( description );
        CompatibilityEnvironmentModule::AddLightingBindings( description );

        for ( u32 location{}; location < kParticleAttributes.size(); ++location ) {
            description.AddVertexAttribute( rhi::VertexAttributeDescription{}
                .SetName( "TEXCOORD" )
                .SetLocation( location )
                .SetBinding( 0 )
                .SetFormat( kParticleAttributes[location].mFormat )
                .SetOffset( kParticleAttributes[location].mOffset ) );
        }

        mAlphaPipeline = graph.Create( description.SetName( "Compatibility.Particles" ) );

        // Adds light and covers nothing.
        mAdditivePipeline = graph.Create( description.SetName( "Compatibility.AdditiveParticles" )
            .SetAlphaBlendState( rhi::BlendState{
                .mSrcColorFactor = rhi::BlendFactor::eSrcAlpha,
                .mDstColorFactor = rhi::BlendFactor::eOne,
                .mSrcAlphaFactor = rhi::BlendFactor::eZero,
                .mDstAlphaFactor = rhi::BlendFactor::eOne,
            } ) );

        mBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Compatibility.ParticleInstances" )
            .SetUsage( rhi::BufferUsageFlagsBits::Vertex | rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( kInitialParticles * sizeof( CompatibilityParticle ) ) );
        graph.AddTask( FGTask::Transfer( kUploadPass, kPassGroup )
            .CopyDestination( mBuffer )
            .Executes( [this]( TransferContext &context ) {
                context.UploadArray( mBuffer, 0, mParticles );
            } ) );
    }

    auto CompatibilityParticleModule::DeclareReads( FGTask &task ) const -> void {
        task.VertexBuffer( mBuffer );
    }

    static auto GetFlipbookCell( const ParticleSpriteSettings &sprite, const Particle &particle ) -> u32 {
        const auto cells{ sprite.GetFlipbookCells() };

        if ( cells <= 1 ) {
            return 0;
        }

        const auto count{ static_cast<f32>( cells ) };
        return sprite.mFlipbookMode == ParticleFlipbookMode::eRandom
                   ? eastl::min( static_cast<u32>( particle.mRandom * count ), cells - 1 )
                   : static_cast<u32>( particle.GetNormalizedAge() * sprite.mFlipbookCycles * count ) % cells;
    }

    auto CompatibilityParticleModule::Gather( const ParticleEmitterInstance &instance, const float4x4 &view ) -> void {
        const auto &emitter{ *instance.GetEmitter() };
        const auto &sprite{ emitter.GetDescription().mSprite };
        const auto &material{ emitter.GetMaterial() };
        const auto tint{ emitter.GetTint() };
        const auto bloom{ material && material->IsBloomEnabled() ? material->GetBloomIntensity() : 0.0f };

        for ( const auto &particle: instance.GetParticles() ) {
            if ( mEntries.size() == kMaxRenderedParticles ) {
                return;
            }

            auto color{ particle.mColor * tint };

            if ( material ) {
                const auto &gradient{ material->GetColorGradient() };

                if ( gradient.mOptions.x != 0 ) {
                    color = glm::mix( color, color * material::EvaluateColorGradient( gradient, particle.GetNormalizedAge() ), gradient.mRange.z );
                }
            }

            // Behind the camera ( view space looks down -z ), empty or invisible.
            const auto depth{ ( view * float4{ particle.mPosition, 1.0f } ).z };

            if ( depth >= particle.mSize || particle.mSize <= 0.0f || color.a <= 0.0f ) {
                continue;
            }

            auto texture{ instance.GetParticleTexture( particle.mTextureIndex ) };
            const auto kind{ !texture ? CompatibilityParticleKind::eDisc
                                      : sprite.mSixWayLight ? CompatibilityParticleKind::eSmoke
                                                            : CompatibilityParticleKind::ePicture };
            mEntries.push_back( {
                .mParticle = {
                    .mPositionSize = { particle.mPosition, particle.mSize },
                    .mColor = color,
                    .mVelocityRotation = { particle.mVelocity, particle.mRotation },
                    .mAxisAspect = { sprite.mAxis, sprite.mAspect },
                    .mPivotLook = { sprite.mPivot, sprite.mSoftness, bloom },
                    .mPicture = { sprite.mFlipbookColumns, sprite.mFlipbookRows, GetFlipbookCell( sprite, particle ), static_cast<u32>( kind ) },
                    .mFacing = static_cast<u32>( sprite.mFacing ),
                },
                .mTexture = eastl::move( texture ),
                .mDepth = depth,
                .mIsAdditive = sprite.mBlend == ParticleBlend::eAdditive,
            } );
        }
    }

    auto CompatibilityParticleModule::MakeBatches() -> void {
        // Those that cover from far to near, then those that only add light, by their picture.
        eastl::sort( mEntries.begin(), mEntries.end(), []( const Entry &first, const Entry &second ) {
            if ( first.mIsAdditive != second.mIsAdditive ) {
                return second.mIsAdditive;
            }

            return first.mIsAdditive ? first.mTexture.GetPtr() < second.mTexture.GetPtr() : first.mDepth < second.mDepth;
        } );

        mParticles.reserve( mEntries.size() );

        for ( const auto &entry: mEntries ) {
            if ( mBatches.empty() || mBatches.back().mTexture != entry.mTexture || mBatches.back().mIsAdditive != entry.mIsAdditive ) {
                mBatches.push_back( {
                    .mTexture = entry.mTexture,
                    .mFirst = static_cast<u32>( mParticles.size() ),
                    .mIsAdditive = entry.mIsAdditive,
                } );
            }

            ++mBatches.back().mCount;
            mParticles.push_back( entry.mParticle );
        }
    }

    auto CompatibilityParticleModule::Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera ) -> void {
        MKT_BEGIN_PROFILER();

        mEntries.clear();
        mParticles.clear();
        mBatches.clear();

        if ( world && camera ) {
            const auto &view{ camera->GetViewMatrix() };
            const auto rows{ glm::transpose( view ) };
            mRight = rows[0];
            mUp = rows[1];

            for ( const auto [entity, simulator, tag]: world->GetRegistry().view<ParticleSimulatorComponent, scene::TagComponent>().each() ) {
                if ( !tag.IsActive() ) {
                    continue;
                }

                for ( const auto &instance: simulator.GetInstances() ) {
                    if ( instance.GetEmitter() ) {
                        Gather( instance, view );
                    }
                }
            }

            MakeBatches();
        }

        SetPassEnabled( graph, kUploadPass, !mParticles.empty() );

        if ( !mParticles.empty() ) {
            graph.PrepareResources( [this]( FGResourcePreparationContext &context, Blackboard & ) {
                ( void )context.EnsureBufferCapacity( mBuffer, mParticles.size() * sizeof( CompatibilityParticle ) );
            } );
        }
    }

    auto CompatibilityParticleModule::Draw( RasterContext &context, const CompatibilitySceneInputs &scene ) const -> void {
        for ( const auto &batch: mBatches ) {
            context.Bind( batch.mIsAdditive ? mAdditivePipeline : mAlphaPipeline );
            context.BindConstants( kCompatibilityFrameSlot, scene.mFrame );
            context.BindConstants( kViewSlot, CompatibilityParticleParameters{ .mRight = mRight, .mUp = mUp } );
            context.BindSampler( kSamplerSlot, scene.mTargets.mClampSampler );
            scene.mEnvironment.BindSources( context, scene.mTargets );
            scene.mEnvironment.BindLighting( context, scene.mTargets );

            if ( batch.mTexture ) {
                context.BindExternalTexture( kPictureSlot, batch.mTexture );
            }
            else {
                context.BindTexture( kPictureSlot, scene.mTargets.mFallback );
            }

            context.BindVertexBuffer( mBuffer, sizeof( CompatibilityParticle ), 0, u64{ batch.mFirst } * sizeof( CompatibilityParticle ) );
            context.Draw( kVerticesPerParticle, batch.mCount );
        }
    }
}// namespace mikoto::particles
