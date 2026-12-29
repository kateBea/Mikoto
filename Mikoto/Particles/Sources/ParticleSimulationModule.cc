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

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/AirModule.hh>
#include <Renderer/ForwardRenderer/Passes/AmbientLightModule.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Particles/ParticleSimulationModule.hh>
#include <Renderer/ForwardRenderer/Passes/DepthOfFieldModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TransparencyModule.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Particles/ParticleSimulationModule.hh>

namespace mikoto::particles {

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    // Two triangles per billboard, expanded in Particle_Vert.
    static constexpr u32 kBillboardVertices{ 6 };

    // Draw arguments: alpha draw, additive draw ( DrawIndirectCommand each ), record count.
    static constexpr u32 kAlphaDraw{ 0 };
    static constexpr u32 kAdditiveDraw{ 1 };

    // Particle_Frag stages beyond the transparency grid's ( kTransparencyStage* ).
    static constexpr u32 kParticleStageAccumulate{ 3 };
    static constexpr u32 kParticleStageAdditive{ 4 };
    static constexpr u32 kParticleStageAfterDepthOfField{ 5 };
    static constexpr u32 kArgumentWords{ 12 };
    static constexpr u32 kRecordCountWord{ 8 };

    // The sort ( ParticleSort_Comp ): blocks sorted in group shared memory, then larger strides.
    static constexpr u32 kSortThreads{ 512 };
    static constexpr u32 kSortBlock{ kSortThreads * 2 };

    enum class SortMode : u32 {
        eLocal,
        eMerge,
        eGlobal,
    };

    static constexpr u32 kCollisionDepthGroupSize{ 8 };

    // ParticleLight in Particle.slang: a color for each of six sides.
    static constexpr usize kParticleLightBytes{ 6 * sizeof( float4 ) };
    static constexpr u32 kLightGroupSize{ 64 };

    struct GatherParameters {
        u64 mRecords{};
        u64 mSprites{};
        u64 mSlotSprites{};
        u64 mAlphaKeys{};
        u64 mAdditive{};
        u64 mArguments{};
        u64 mCamera{};
        u64 mPool{};
        u64 mAliveLists{};
        u64 mCounters{};
        u32 mCpuCount{};
        u32 mGpuThreads{};
        u32 mSlotCount{};
        u32 mPoolCapacity{};
        u32 mRecordCapacity{};
    };

    struct SortParameters {
        u64 mKeys{};
        u64 mArguments{};
        u32 mMode{};
        u32 mStage{};
        u32 mStride{};
    };

    struct CollisionDepthParameters {
        u64 mOutput{};
        uint2 mSourceSize{};
        uint2 mOutputSize{};
        u32 mSource{};
    };

    struct DrawParameters {
        u64 mRecords{};
        u64 mSprites{};
        u64 mList{};
        u64 mCamera{};
        u64 mAppearance{};
        u32 mSampler{};
        u32 mListStride{};
        u32 mStage{};// kTransparencyStage* or kParticleStage*
        u32 mIsAdditive{};
        u64 mLights{};
    };

    static auto GetGroupCount( u32 count, u32 groupSize ) -> u32 {
        return ( count + groupSize - 1 ) / groupSize;
    }

    static auto CreateBuffer( FrameGraph &graph, core::cstr name, u32 count, usize stride, rhi::BufferUsageFlags extra = rhi::BufferUsageFlagsBits::None ) -> FGBufferHandle {
        return graph.Create( FGBufferDescription{}
            .SetName( name )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | extra )
            .SetElementsSize( count, stride )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
    }

    static auto CreateComputePipeline( FrameGraph &graph, eastl::string_view name, eastl::string_view shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    ParticleSimulationModule::ParticleSimulationModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
        // Large enough for whichever record a kernel could touch; never read while there is no world.
        for ( u32 index{}; index < kParticleGpuStorageCount; ++index ) {
            auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
            storage->mDescription = rhi::BufferCreateDescription{}
                .SetName( "ParticleSimulation_WorldPlaceholder" )
                .SetByteSize( sizeof( ParticleCollisionFrame ) )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal );
            mPlaceholders[index] = eastl::move( storage );
        }
    }

    auto ParticleSimulationModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
        mWorldState = scene ? scene->GetRenderState().GetPtr() : nullptr;
        mGpuWorld = mWorldState ? mWorldState->FindExtension<ParticleGpuWorld>() : nullptr;
    }

    auto ParticleSimulationModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    // The passes drawing billboards: the sorted draw, the transparency grid's two stages, and the
    // emitters drawn after depth of field.
    static constexpr eastl::array<cstr, 4> kSurfacePasses{ "ParticleSimulation_Graphics", "ParticleSimulation_Transparency", "ParticleSimulation_Splat",
        "ParticleSimulation_AfterDepthOfField" };

    auto ParticleSimulationModule::RegisterPasses( FrameGraph &graph, ViewFeatureStage stage, u32 transparencyStage ) -> void {
        switch ( stage ) {
            case ViewFeatureStage::eSimulation:
                RegisterSimulationPasses( graph );
                break;
            case ViewFeatureStage::eTransparencyGrid:
                RegisterTransparency( graph, transparencyStage );
                break;
            case ViewFeatureStage::eRender:
                RegisterRenderPass( graph );
                break;
            case ViewFeatureStage::eAfterTransparencyResolve:
                RegisterAdditivePass( graph );
                break;
            case ViewFeatureStage::eAfterDepthOfField:
                RegisterAfterDepthOfField( graph );
                break;
        }
    }

    auto ParticleSimulationModule::GetSurfacePasses() const -> eastl::span<const cstr> {
        return { kSurfacePasses.data(), kSurfacePasses.size() };
    }

    auto ParticleSimulationModule::SetEnvironmentScale( const f32 scale ) -> void {
        mEnvironmentScale = scale;
    }

    auto ParticleSimulationModule::GetVisibleCount() const -> u32 {
        return as<u32>( mRenderData.size() );
    }

    auto ParticleSimulationModule::GetDroppedCount() const -> u32 {
        return mDroppedCount;
    }

    auto ParticleSimulationModule::PrepareWorldGraph() -> void {
        if ( !mWorldState || ( !mGpuWorld && !mScene->HasGpuParticleSimulators() ) ) {
            return;
        }

        auto *world{ &mWorldState->GetExtension<ParticleGpuWorld>() };
        mGpuWorld = world;

        mWorldState->GetRenderGraph().AddWork( "Particles",
            [world]( FrameGraph &graph ) {
                world->RegisterWorldGraph( graph );
            },
            [world]( FGResourcePreparationContext &context, Blackboard &blackboard ) {
                world->Prepare( context, blackboard );
            } );
    }

    auto ParticleSimulationModule::PrepareFrame( FrameGraph & ) -> void {
        MKT_BEGIN_PROFILER();

        u32 cpuParticles{};

        if ( mScene ) {
            for ( const auto [entity, simulator, tag]: mScene->GetRegistry().view<particles::ParticleSimulatorComponent, scene::TagComponent>().each() ) {
                for ( const auto &instance: simulator.GetInstances() ) {
                    cpuParticles += tag.IsActive() ? as<u32>( instance.GetParticles().size() ) : 0;
                }
            }
        }

        mGpuThreads = mGpuWorld ? mGpuWorld->GetLiveBound() : 0;

        // A power of two of at least one block, so every pass of the network divides evenly.
        const auto total{ eastl::min( cpuParticles + mGpuThreads, kMaxRenderedParticles ) };
        mSortSize = total == 0 ? 0u : eastl::max( std::bit_ceil( total ), kSortBlock );
        mPublishCollision = mGpuWorld && mCamera && mGpuWorld->ClaimCollision( this, RenderSystem::Get().GetFrameIndex() );
    }

    auto ParticleSimulationModule::GetDescriptor( TransferContext &context, const rhi::TextureHandle &texture ) -> u32 {
        if ( !texture ) {
            return kInvalidParticleTextureIndex;
        }

        const auto [entry, added]{ mDescriptors.try_emplace( texture.GetPtr() ) };

        if ( added ) {
            entry->second = context.GetExternalSRV( texture );
        }

        return entry->second;
    }

    auto ParticleSimulationModule::AddSprite( TransferContext &context, const ParticleEmitterInstance &instance ) -> u32 {
        if ( mSprites.size() == kMaxParticleSprites ) {
            return kInvalidGpuParticleSlot;
        }

        const auto &emitter{ *instance.GetEmitter() };
        const auto &sprite{ emitter.GetDescription().mSprite };
        const auto &material{ emitter.GetMaterial() };

        // Bloom and gradient follow the material live, so a material edit shows on every particle.
        const auto bloom{ material && material->IsBloomEnabled() ? material->GetBloomIntensity() : 0.0f };

        // Views without a pass after depth of field ( path tracing ) draw every emitter with the scene.
        const bool afterDepthOfField{ mAfterDepthOfField && sprite.mAfterDepthOfField };
        mDrawsAfterDepthOfField |= afterDepthOfField;
        mHasSixWayLight |= sprite.mSixWayLight;

        ParticleSpriteRecord record{
            .mTint = emitter.GetTint(),
            .mAxisAspect = { sprite.mAxis, sprite.mAspect },
            .mPivotSoftness = { sprite.mPivot, sprite.mSoftness, bloom },
            .mOptions = {
                static_cast<u32>( sprite.mFacing ),
                static_cast<u32>( sprite.mBlend ),
                as<u32>( mGraphBindings.size() ),
                static_cast<u32>( sprite.mFlipbookMode ) },
            .mFlipbook = { sprite.mFlipbookColumns, sprite.mFlipbookRows, std::bit_cast<u32>( sprite.mFlipbookCycles ), afterDepthOfField ? 1u : 0u },
            .mSixWay = { sprite.mSixWayLight ? 1.0f : 0.0f, LuminanceToShader( sprite.mFire ), 0.0f, 0.0f },
        };

        if ( material ) {
            record.mGradient = material->GetColorGradient();
        }

        const auto slots{ eastl::min( instance.GetTextureSlotCount(), ParticleEmitterInstance::kMaxGpuTextureSlots ) };

        for ( u32 slot{}; slot < slots; ++slot ) {
            record.mTextures[slot] = GetDescriptor( context, instance.GetParticleTexture( slot ) );
        }

        mGraphBindings.push_back( material ? mGraphPayload.Append( context, material->GetGraph()->GetProgram() ) : material::MaterialGraphBinding{} );
        mSprites.push_back( record );

        return as<u32>( mSprites.size() - 1 );
    }

    auto ParticleSimulationModule::GatherParticles( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER();

        mGraphPayload.Begin();
        mGraphBindings.clear();
        mRenderData.clear();
        mSprites.clear();
        mDescriptors.clear();
        mDroppedCount = 0;
        mDrawsAfterDepthOfField = false;
        mHasSixWayLight = false;
        mSlotSprites.assign( mGpuWorld ? mGpuWorld->GetSlotCount() : 0, kInvalidGpuParticleSlot );

        if ( !mScene || !mCamera ) {
            return;
        }

        for ( const auto [entity, simulator, tag]:
            mScene->GetRegistry().view<particles::ParticleSimulatorComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            for ( const auto &instance: simulator.GetInstances() ) {
                if ( !instance.GetEmitter() ) {
                    continue;
                }

                // GPU particles are read from the world simulation by the gather kernel.
                if ( instance.GetSimulationMode() == ParticleSimulationMode::eGpu ) {
                    const auto slot{ mGpuWorld ? mGpuWorld->GetSlot( instance.GetID() ) : kInvalidGpuParticleSlot };

                    if ( slot < mSlotSprites.size() ) {
                        mSlotSprites[slot] = AddSprite( context, instance );
                    }

                    continue;
                }

                if ( instance.GetParticles().empty() ) {
                    continue;
                }

                const auto sprite{ AddSprite( context, instance ) };

                if ( sprite == kInvalidGpuParticleSlot ) {
                    continue;
                }

                // Raw records: tint, gradient, flipbook cell and culling are finished on the GPU.
                for ( const auto &particle: instance.GetParticles() ) {
                    if ( mRenderData.size() == kMaxRenderedParticles ) {
                        ++mDroppedCount;
                        continue;
                    }

                    mRenderData.push_back( {
                        .mPositionSize = { particle.mPosition, particle.mSize },
                        .mColor = particle.mColor,
                        .mVelocityRotation = { particle.mVelocity, particle.mRotation },
                        .mData = {
                            GetDescriptor( context, instance.GetParticleTexture( particle.mTextureIndex ) ),
                            sprite,
                            std::bit_cast<u32>( particle.mRandom ),
                            std::bit_cast<u32>( particle.GetNormalizedAge() ) },
                    } );
                }
            }
        }
    }

    auto ParticleSimulationModule::UploadAppearance( TransferContext &context, FGBufferHandle buffer ) -> void {
        const auto bytes{ mGraphBindings.size() * sizeof( material::MaterialGraphBinding ) };
        const auto address{ mGraphPayload.Prepare( context, buffer, bytes ) };

        // Program offsets were relative to the payload; the payload follows the bindings.
        for ( auto &binding: mGraphBindings ) {
            if ( binding.mProgram != 0 ) {
                binding.mProgram += address - 1;
            }
        }

        if ( bytes != 0 ) {
            context.Upload( buffer, 0, mGraphBindings.data(), bytes );
        }

        mGraphPayload.Upload( context, buffer, bytes );
    }

    auto ParticleSimulationModule::ImportWorld( FrameGraph &graph, ParticleGpuStorage storage ) -> FGBufferHandle {
        const auto index{ static_cast<u32>( storage ) };

        return graph.ImportBuffer( GetParticleGpuStorageName( storage ), [this, storage, index] {
            return mGpuWorld ? mGpuWorld->GetStorage( storage ) : mPlaceholders[index];
        } );
    }

    auto ParticleSimulationModule::RegisterSimulationPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };

        info.mAppearanceBuffer = graph.Create( FGBufferDescription{}
            .SetName( "Particle_MaterialGraphs" )
            .SetSizeBytes( sizeof( material::MaterialGraphBinding ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        info.mRecords = CreateBuffer( graph, "ParticleSimulation_Records", kMaxRenderedParticles, sizeof( ParticleRenderData ) );
        info.mSprites = CreateBuffer( graph, "ParticleSimulation_Sprites", kMaxParticleSprites, sizeof( ParticleSpriteRecord ) );
        info.mSlotSprites = CreateBuffer( graph, "ParticleSimulation_SlotSprites", kMaxGpuParticleEmitters, sizeof( u32 ) );
        info.mLights = CreateBuffer( graph, "ParticleSimulation_Lights", 1, kParticleLightBytes );
        info.mAlphaKeys = CreateBuffer( graph, "ParticleSimulation_AlphaKeys", kMaxRenderedParticles, sizeof( uint2 ) );
        info.mAdditive = CreateBuffer( graph, "ParticleSimulation_Additive", kMaxRenderedParticles, sizeof( u32 ) );
        info.mArguments = CreateBuffer( graph, "ParticleSimulation_Arguments", kArgumentWords, sizeof( u32 ), rhi::BufferUsageFlagsBits::IndirectDraw );

        info.mPool = ImportWorld( graph, ParticleGpuStorage::ePool );
        info.mAliveLists = ImportWorld( graph, ParticleGpuStorage::eAliveLists );
        info.mCounters = ImportWorld( graph, ParticleGpuStorage::eCounters );
        info.mCollisionFrame = ImportWorld( graph, ParticleGpuStorage::eCollisionFrame );
        info.mCollisionDepth = ImportWorld( graph, ParticleGpuStorage::eCollisionDepth );

        graph.AddTask( FGTask::Transfer( "ParticleSimulation_Upload", kPassGroup )
            .CopyDestination( info.mRecords )
            .CopyDestination( info.mSprites )
            .CopyDestination( info.mSlotSprites )
            .CopyDestination( info.mLights )
            .CopyDestination( info.mArguments )
            .CopyDestination( info.mAppearanceBuffer )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<ParticleSimulationInfo>() };

                GatherParticles( context );

                if ( mHasSixWayLight ) {
                    (void)context.EnsureBufferCapacity( data.mLights, mSortSize * kParticleLightBytes );
                }

                UploadAppearance( context, data.mAppearanceBuffer );

                context.UploadArray( data.mRecords, 0, mRenderData );
                context.UploadArray( data.mSprites, 0, mSprites );
                context.UploadArray( data.mSlotSprites, 0, mSlotSprites );

                // Instance counts start at zero; the CPU records are already placed.
                eastl::array<u32, kArgumentWords> arguments{ kBillboardVertices, 0, 0, 0, kBillboardVertices, 0, 0, 0 };
                arguments[kRecordCountWord] = as<u32>( mRenderData.size() );
                context.UploadArray( data.mArguments, 0, arguments );
            } ) );
    }

    auto ParticleSimulationModule::RegisterGatherPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };
        info.mGatherPipeline = CreateComputePipeline( graph, "ParticleSimulation_GatherPipeline", "particles/ParticleGather_Comp.slang" );

        graph.AddTask( FGTask::Compute( "ParticleSimulation_Gather", kPassGroup )
            .Reads( info.mSprites )
            .Reads( info.mSlotSprites )
            .Reads( info.mPool )
            .Reads( info.mAliveLists )
            .Reads( info.mCounters )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .ReadsWrites( info.mRecords )
            .ReadsWrites( info.mArguments )
            .Writes( info.mAlphaKeys )
            .Writes( info.mAdditive )
            .RunsWhen( [this] { return mSortSize != 0; } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto threads{ as<u32>( mRenderData.size() ) + mGpuThreads };

                if ( threads == 0 || mSprites.empty() ) {
                    return;
                }

                const auto &data{ blackboard.Get<ParticleSimulationInfo>() };

                context.Bind( data.mGatherPipeline );
                context.SetParameters( GatherParameters{
                    .mRecords = context.GetAddress( data.mRecords ),
                    .mSprites = context.GetAddress( data.mSprites ),
                    .mSlotSprites = context.GetAddress( data.mSlotSprites ),
                    .mAlphaKeys = context.GetAddress( data.mAlphaKeys ),
                    .mAdditive = context.GetAddress( data.mAdditive ),
                    .mArguments = context.GetAddress( data.mArguments ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mPool = context.GetAddress( data.mPool ),
                    .mAliveLists = context.GetAddress( data.mAliveLists ),
                    .mCounters = context.GetAddress( data.mCounters ),
                    .mCpuCount = as<u32>( mRenderData.size() ),
                    .mGpuThreads = mGpuThreads,
                    .mSlotCount = as<u32>( mSlotSprites.size() ),
                    .mPoolCapacity = kGpuParticlePoolCapacity,
                    .mRecordCapacity = kMaxRenderedParticles,
                } );
                context.Dispatch( GetGroupCount( threads, kGpuParticleGroupSize ), 1, 1 );
            } ) );
    }

    auto ParticleSimulationModule::RegisterSortPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };
        info.mSortPipeline = CreateComputePipeline( graph, "ParticleSimulation_SortPipeline", "particles/ParticleSort_Comp.slang" );

        // Every pass is registered for the largest list; those above this frame's size do not run.
        const auto add{ [this, &graph, &info]( eastl::string name, SortMode mode, u32 stage, u32 stride ) {
            graph.AddTask( FGTask::Compute( name, kPassGroup )
                .Reads( info.mArguments )
                .ReadsWrites( info.mAlphaKeys )
                .RunsWhen( [this, stage] { return mSortSize >= eastl::max( stage, kSortBlock ); } )
                .Executes( [this, mode, stage, stride]( ComputeContext &context, Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<ParticleSimulationInfo>() };

                    // Block passes run a group per block; a global pass a thread per pair.
                    const auto groups{ mode == SortMode::eGlobal ? mSortSize / 2 / kSortThreads : mSortSize / kSortBlock };

                    context.Bind( data.mSortPipeline );
                    context.SetParameters( SortParameters{
                        .mKeys = context.GetAddress( data.mAlphaKeys ),
                        .mArguments = context.GetAddress( data.mArguments ),
                        .mMode = static_cast<u32>( mode ),
                        .mStage = stage,
                        .mStride = stride,
                    } );
                    context.Dispatch( groups, 1, 1 );
                } ) );
        } };

        add( "ParticleSimulation_SortLocal", SortMode::eLocal, kSortBlock, 0 );

        for ( u32 stage{ kSortBlock * 2 }; stage <= kMaxRenderedParticles; stage <<= 1 ) {
            for ( u32 stride{ stage >> 1 }; stride >= kSortBlock; stride >>= 1 ) {
                add( string::Format( "ParticleSimulation_Sort_{}_{}", stage, stride ), SortMode::eGlobal, stage, stride );
            }

            add( string::Format( "ParticleSimulation_SortMerge_{}", stage ), SortMode::eMerge, stage, 0 );
        }
    }

    auto ParticleSimulationModule::RegisterCollisionPasses( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };
        info.mCollisionPipeline = CreateComputePipeline( graph, "ParticleSimulation_CollisionPipeline", "particles/ParticleCollisionDepth_Comp.slang" );

        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };

        graph.AddTask( FGTask::Transfer( "ParticleSimulation_CollisionFrame", kPassGroup )
            .CopyDestination( info.mCollisionFrame )
            .RunsWhen( [this] { return mPublishCollision; } )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto viewProjection{ mCamera->GetViewProjection() };
                const auto &size{ kParticleCollisionDepthSize };

                context.UploadValue( blackboard.Get<ParticleSimulationInfo>().mCollisionFrame, 0, ParticleCollisionFrame{
                    .mViewProjection = viewProjection,
                    .mInverseViewProjection = glm::inverse( viewProjection ),
                    .mCamera = { mCamera->GetPosition(), 1.0f },
                    .mSize = { size.x, size.y, 0, 0 },
                } );
            } ) );

        graph.AddTask( FGTask::Compute( "ParticleSimulation_CollisionDepth", kPassGroup )
            .Reads( depth )
            .Writes( info.mCollisionDepth )
            .RunsWhen( [this] { return mPublishCollision; } )
            .Executes( [this, depth]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &size{ kParticleCollisionDepthSize };
                const auto [width, height]{ InferDimensions( mResolution ) };

                context.Bind( blackboard.Get<ParticleSimulationInfo>().mCollisionPipeline );
                context.SetParameters( CollisionDepthParameters{
                    .mOutput = context.GetAddress( blackboard.Get<ParticleSimulationInfo>().mCollisionDepth ),
                    .mSourceSize = { width, height },
                    .mOutputSize = size,
                    .mSource = context.GetSRV( depth ),
                } );
                context.Dispatch( GetGroupCount( size.x, kCollisionDepthGroupSize ), GetGroupCount( size.y, kCollisionDepthGroupSize ), 1 );
            } ) );
    }

    // After the shadows, the sky and the fog, right before the first billboard is drawn in color.
    auto ParticleSimulationModule::RegisterLightPass( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };
        info.mLightPipeline = CreateComputePipeline( graph, "ParticleSimulation_LightPipeline", "particles/ParticleLight_Comp.slang" );
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Compute( "ParticleSimulation_Light", kPassGroup ) };
        task.Reads( info.mRecords )
            .Reads( info.mSprites )
            .Reads( info.mArguments )
            .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( shadows.mRecordsBuffer )
            .Reads( graph.GetData<GeomShadingModuleInfo>().mIrradianceCubeRT )
            .Writes( info.mLights );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters ).Reads( atmosphere->mTransmittance );
        }

        ReadLights( task, graph );
        ReadAmbientLight( task, graph );
        ReadAirShadow( task, graph );

        for ( const auto map: shadows.mMaps ) {
            task.Reads( map );
        }

        graph.AddTask( task.RunsWhen( [this] { return mSortSize != 0; } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                if ( !mHasSixWayLight ) {
                    return;
                }

                struct Parameters {
                    u64 mRecords{};
                    u64 mSprites{};
                    u64 mArguments{};
                    u64 mLights{};
                    u64 mCamera{};
                    u64 mShadows{};
                    u32 mShadowCount{};
                    u32 mIrradiance{};
                    u32 mSampler{};
                    f32 mAmbientScale{};
                };
                const auto &data{ blackboard.Get<ParticleSimulationInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                context.Bind( data.mLightPipeline );
                context.SetParameters( Parameters{
                    .mRecords = context.GetAddress( data.mRecords ),
                    .mSprites = context.GetAddress( data.mSprites ),
                    .mArguments = context.GetAddress( data.mArguments ),
                    .mLights = context.GetAddress( data.mLights ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                    .mShadowCount = shadows.mRecordCount,
                    .mIrradiance = context.GetSRV( blackboard.Get<GeomShadingModuleInfo>().mIrradianceCubeRT ),
                    .mSampler = context.GetSampler( data.mSampler ),
                    .mAmbientScale = mEnvironmentScale,
                } );
                context.Dispatch( GetGroupCount( mSortSize, kLightGroupSize ), 1, 1 );
            } ) );
    }

    auto ParticleSimulationModule::RegisterPreparation( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };

        if ( info.mPrepared ) {
            return;
        }

        info.mPrepared = true;
        RegisterGatherPasses( graph );
        RegisterSortPasses( graph );
        RegisterCollisionPasses( graph );

        graph.GetOrCreate<ParticleSimulationInfo>().mSampler = graph.Create( FGSamplerDescription{}
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );
    }

    // Billboards' pipelines: what every pass shares.
    static auto GetBillboardPipeline( cstr name ) -> FGPipelineDescription {
        return FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( "particles/Particle_Vert.slang", FGStageType::eVertex )
            .PushShader( "particles/Particle_Frag.slang", FGStageType::ePixel );
    }

    // Declares what the billboard shaders read.
    static auto UseBillboards( FGTask &task, const FrameGraph &graph, const ParticleSimulationInfo &info ) -> void {
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        ReadAirLight( task, graph );
        task.IndirectArguments( info.mArguments )
            .Reads( FGPipelineStage::eVertexShader, info.mRecords )
            .Reads( FGPipelineStage::eVertexShader, info.mSprites )
            .Reads( FGPipelineStage::eVertexShader, info.mLights )
            .Reads( FGPipelineStage::eVertexShader, info.mAlphaKeys )
            .Reads( FGPipelineStage::eVertexShader, info.mAdditive )
            .Reads( info.mAppearanceBuffer )
            .Reads( FGPipelineStage::eVertexShader, camera )
            .Reads( camera );
    }

    auto ParticleSimulationModule::DrawBillboards( RasterContext &context, const Blackboard &blackboard, FGPipelineHandle pipeline,
        bool alpha, u32 stage ) const -> void {
        const auto &data{ blackboard.Get<ParticleSimulationInfo>() };

        context.Bind( pipeline );
        context.SetParameters( DrawParameters{
            .mRecords = context.GetAddress( data.mRecords ),
            .mSprites = context.GetAddress( data.mSprites ),
            .mList = context.GetAddress( alpha ? data.mAlphaKeys : data.mAdditive ),
            .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
            .mAppearance = context.GetAddress( data.mAppearanceBuffer ),
            .mSampler = context.GetSampler( data.mSampler ),
            .mListStride = alpha ? static_cast<u32>( sizeof( uint2 ) ) : static_cast<u32>( sizeof( u32 ) ),
            .mStage = stage,
            .mIsAdditive = alpha ? 0u : 1u,
            .mLights = context.GetAddress( data.mLights ),
        } );
        context.DrawIndirect( DrawIndirectState{}
            .SetBuffer( data.mArguments )
            .SetDrawCount( 1 )
            .SetFirstDraw( alpha ? kAlphaDraw : kAdditiveDraw ) );
    }

    auto ParticleSimulationModule::RegisterTransparency( FrameGraph &graph, u32 stage ) -> void {
        RegisterPreparation( graph );

        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };
        const auto &transparency{ graph.GetData<TransparencyModuleInfo>() };
        const bool occupancy{ stage == kTransparencyStageOccupancy };

        if ( !info.mGridPipeline.mHandle ) {
            info.mGridPipeline = graph.Create( GetBillboardPipeline( "ParticleSimulation_Grid" ).SetBlendEnable( false ) );
        }

        const auto &data{ graph.GetData<ParticleSimulationInfo>() };
        auto task{ FGTask::Raster( occupancy ? "ParticleSimulation_Occupancy" : "ParticleSimulation_Splat", kPassGroup ) };
        UseBillboards( task, graph, data );
        task.Reads( transparency.mFrame )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead );

        if ( occupancy ) {
            // Atomic ors and adds: the clients' passes overlap without barriers between them.
            task.WritesConcurrent( FGPipelineStage::ePixelShader, transparency.mOccupancy );
        }
        else {
            task.Reads( transparency.mWarp )
                .WritesConcurrent( FGPipelineStage::ePixelShader, transparency.mExtinction );
        }

        graph.AddTask( task.RunsWhen( [this] { return mSortSize != 0; } )
            .Executes( [this, stage]( RasterContext &context, Blackboard &blackboard ) {
            if ( mRenderData.empty() && mGpuThreads == 0 ) {
                return;
            }

            const auto [width, height]{ InferDimensions( mResolution ) };
            context.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
                .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
            context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );

            // Only alpha billboards block light; additive ones add it.
            DrawBillboards( context, blackboard, blackboard.Get<ParticleSimulationInfo>().mGridPipeline, true, stage );
            context.EndRender();
        } ) );
    }

    auto ParticleSimulationModule::RegisterRenderPass( FrameGraph &graph ) -> void {
        RegisterPreparation( graph );
        RegisterLightPass( graph );

        auto &info{ graph.GetOrCreate<ParticleSimulationInfo>() };
        const auto *transparency{ graph.TryGetData<TransparencyModuleInfo>() };
        const bool orderIndependent{ transparency && transparency->mOrderIndependent };

        // Additive light: SRC_ALPHA / ONE, so order does not matter.
        const rhi::BlendState additive{
            .mSrcColorFactor = rhi::BlendFactor::eSrcAlpha,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mColorOperation = rhi::BlendOperation::eAdd,
            .mSrcAlphaFactor = rhi::BlendFactor::eZero,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
            .mAlphaOperation = rhi::BlendOperation::eAdd,
        };

        const auto scenePipeline{ [&graph]( cstr name ) {
            return GetBillboardPipeline( name )
                .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                .AddColorFormat( rhi::Format::eRGBA16_FLOAT );
        } };

        info.mAlphaPipeline = graph.Create( scenePipeline( "ParticleSimulation_Billboards" ).SetBlendEnable( true ) );
        info.mAdditivePipeline = graph.Create( scenePipeline( "ParticleSimulation_AdditiveBillboards" ).SetAlphaBlendState( additive ) );

        const auto &data{ graph.GetData<ParticleSimulationInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto depth{ graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget };
        const auto color{ graph.GetData<GeomShadingModuleInfo>().mColorImage };
        const auto emissive{ graph.GetData<PrepassModuleInfo>().mGBufferEmissiveTarget };

        if ( !orderIndependent ) {
            auto task{ FGTask::Raster( "ParticleSimulation_Graphics", kPassGroup ) };
            UseBillboards( task, graph, data );

            graph.AddTask( task.DepthAttachment( depth, FGResourceAccess::eRead )
                .ColorAttachment( color )
                .ColorAttachment( emissive )
                .RunsWhen( [this] { return mSortSize != 0; } )
                .Executes( [this]( RasterContext &context, Blackboard &blackboard ) {
                    if ( mRenderData.empty() && mGpuThreads == 0 ) {
                        return;
                    }

                    BeginScenePass( context, blackboard, blackboard.Get<GeomShadingModuleInfo>().mColorImage );

                    // Alpha back to front from the sorted keys ( distance, record ), then additive in any order.
                    const auto &pipelines{ blackboard.Get<ParticleSimulationInfo>() };
                    DrawBillboards( context, blackboard, pipelines.mAlphaPipeline, true, kTransparencyStageShade );
                    DrawBillboards( context, blackboard, pipelines.mAdditivePipeline, false, kTransparencyStageShade );
                    context.EndRender();
                } ) );
            return;
        }

        // Order-independent: alpha billboards add weighted colour, emission and extinction.
        const rhi::BlendState accumulate{
            .mSrcColorFactor = rhi::BlendFactor::eOne,
            .mDstColorFactor = rhi::BlendFactor::eOne,
            .mSrcAlphaFactor = rhi::BlendFactor::eOne,
            .mDstAlphaFactor = rhi::BlendFactor::eOne,
        };

        info.mTransparencyPipeline = graph.Create( GetBillboardPipeline( "ParticleSimulation_TransparentBillboards" )
            .SetAlphaBlendState( accumulate )
            .AddColorFormat( kTransparencyAccumulationFormat )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .AddColorFormat( transparency->mExtinctionFormat ) );

        auto task{ FGTask::Raster( "ParticleSimulation_Transparency", kPassGroup ) };
        UseBillboards( task, graph, data );

        graph.AddTask( task.Reads( transparency->mFrame )
            .Reads( transparency->mWarp )
            .Reads( transparency->mTransmittance )
            .Reads( transparency->mOpaque )
            .DepthAttachment( depth, FGResourceAccess::eRead )
            .ColorAttachment( transparency->mAccumulation )
            .ColorAttachment( emissive )
            .ColorAttachment( transparency->mExtinctionTarget )
            .RunsWhen( [this] { return mSortSize != 0; } )
            .Executes( [this]( RasterContext &context, Blackboard &blackboard ) {
                if ( mRenderData.empty() && mGpuThreads == 0 ) {
                    return;
                }

                const auto &targets{ blackboard.Get<TransparencyModuleInfo>() };
                const auto [width, height]{ InferDimensions( mResolution ) };

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
                    .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad )
                    .AddRenderTarget( targets.mAccumulation, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddRenderTarget( blackboard.Get<PrepassModuleInfo>().mGBufferEmissiveTarget, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddRenderTarget( targets.mExtinctionTarget, rhi::Color{}, rhi::LoadOp::eLoad ) );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );

                DrawBillboards( context, blackboard, blackboard.Get<ParticleSimulationInfo>().mTransparencyPipeline, true, kParticleStageAccumulate );
                context.EndRender();
            } ) );
    }

    auto ParticleSimulationModule::RegisterAdditivePass( FrameGraph &graph ) -> void {
        const auto &data{ graph.GetData<ParticleSimulationInfo>() };
        const auto &transparency{ graph.GetData<TransparencyModuleInfo>() };

        auto task{ FGTask::Raster( "ParticleSimulation_Graphics", kPassGroup ) };
        UseBillboards( task, graph, data );

        graph.AddTask( task.Reads( transparency.mFrame )
            .Reads( transparency.mWarp )
            .Reads( transparency.mTransmittance )
            .Reads( transparency.mOpaque )
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( graph.GetData<GeomShadingModuleInfo>().mColorImage )
            .ColorAttachment( graph.GetData<PrepassModuleInfo>().mGBufferEmissiveTarget )
            .RunsWhen( [this] { return mSortSize != 0; } )
            .Executes( [this]( RasterContext &context, Blackboard &blackboard ) {
                if ( mRenderData.empty() && mGpuThreads == 0 ) {
                    return;
                }

                // After the resolve, dimmed by the transparency in front ( Particle_Frag ).
                BeginScenePass( context, blackboard, blackboard.Get<GeomShadingModuleInfo>().mColorImage );
                DrawBillboards( context, blackboard, blackboard.Get<ParticleSimulationInfo>().mAdditivePipeline, false, kParticleStageAdditive );
                context.EndRender();
            } ) );
    }

    auto ParticleSimulationModule::RegisterAfterDepthOfField( FrameGraph &graph ) -> void {
        mAfterDepthOfField = true;

        auto task{ FGTask::Raster( "ParticleSimulation_AfterDepthOfField", kPassGroup ) };
        UseBillboards( task, graph, graph.GetData<ParticleSimulationInfo>() );

        graph.AddTask( task.DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( graph.GetData<DepthOfFieldModuleInfo>().mColor )
            .ColorAttachment( graph.GetData<PrepassModuleInfo>().mGBufferEmissiveTarget )
            .RunsWhen( [this] { return mSortSize != 0; } )
            .Executes( [this]( RasterContext &context, Blackboard &blackboard ) {
                const auto &depthOfField{ blackboard.Get<DepthOfFieldModuleInfo>() };

                if ( !mDrawsAfterDepthOfField || depthOfField.mVisualized ) {
                    return;
                }

                // Sorted in either method: the order-independent grid was resolved before the blur.
                const auto &pipelines{ blackboard.Get<ParticleSimulationInfo>() };
                BeginScenePass( context, blackboard, depthOfField.mColor );
                DrawBillboards( context, blackboard, pipelines.mAlphaPipeline, true, kParticleStageAfterDepthOfField );
                DrawBillboards( context, blackboard, pipelines.mAdditivePipeline, false, kParticleStageAfterDepthOfField );
                context.EndRender();
            } ) );
    }

    auto ParticleSimulationModule::BeginScenePass( RasterContext &context, const Blackboard &blackboard, const FGTextureHandle color ) const -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };

        context.BeginRender( RenderBeginDescription{}
            .SetRenderArea( rhi::Rect{ static_cast<i32>( width ), static_cast<i32>( height ) } )
            .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad )
            .AddRenderTarget( color, rhi::Color{}, rhi::LoadOp::eLoad )
            .AddRenderTarget( blackboard.Get<PrepassModuleInfo>().mGBufferEmissiveTarget, rhi::Color{}, rhi::LoadOp::eLoad ) );
        context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( width, height ) ) );
    }

}// namespace mikoto::particles
