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

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphResourceManager.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleGpu.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::particles {

    using namespace mikoto::core;
    using namespace mikoto::renderer;

    // A view that stopped publishing its depth for this many frames no longer drives collisions.
    static constexpr u64 kCollisionStaleFrames{ 2 };

    // Counts per slot: live particles, then dropped spawns ( ParticleGpuStorage::eLiveCounts ).
    static constexpr u32 kGpuParticleCountWords{ kMaxGpuParticleEmitters * 2 };

    // Pipeline parameters, mirrored in the kernels.
    enum class ParticleFrameMode : u32 {
        eInitialize,// Fill the dead list with every particle and empty the alive lists.
        eBegin,     // Flip the alive lists and empty the next one.
    };

    struct FrameParameters {
        u64 mDeadList{};
        u64 mLiveCounts{};
        u64 mCounters{};
        u32 mMode{};
        u32 mCapacity{};
        u32 mEmitterCapacity{};
    };

    struct SimulateParameters {
        u64 mPool{};
        u64 mDeadList{};
        u64 mAliveLists{};
        u64 mCounters{};
        u64 mLiveCounts{};
        u64 mEmitters{};
        u64 mModules{};
        u64 mCurves{};
        u64 mCollisionFrame{};
        u64 mCollisionDepth{};
        float4 mOriginShift{};// xyz: how far the world's origin moved since the last frame.
        u32 mCapacity{};
        u32 mCollision{};// The collision depth is current.
        u32 mEmitterCount{};
    };

    struct SpawnParameters {
        u64 mMeshes{};
        u64 mMeshData{};
        u64 mPalettes{};
        u64 mPool{};
        u64 mDeadList{};
        u64 mAliveLists{};
        u64 mCounters{};
        u64 mLiveCounts{};
        u64 mEmitters{};
        u64 mModules{};
        u64 mCurves{};
        u64 mSpawns{};
        u32 mCapacity{};
        u32 mRequestCount{};
        u32 mSpawnTotal{};
    };

    static constexpr core::cstr kStorageNames[kParticleGpuStorageCount]{
        "ParticleGpu_Pool", "ParticleGpu_DeadList", "ParticleGpu_AliveLists", "ParticleGpu_Counters", "ParticleGpu_LiveCounts",
        "ParticleGpu_Emitters", "ParticleGpu_Modules", "ParticleGpu_Curves", "ParticleGpu_Spawns",
        "ParticleGpu_CollisionFrame", "ParticleGpu_CollisionDepth",
        "ParticleGpu_Meshes", "ParticleGpu_MeshData", "ParticleGpu_Palettes"
    };

    auto GetParticleGpuStorageName( const ParticleGpuStorage storage ) -> core::cstr {
        return kStorageNames[static_cast<u32>( storage )];
    }

    static auto GetGroupCount( u32 count, u32 groupSize ) -> u32 {
        return ( count + groupSize - 1 ) / groupSize;
    }

    static auto CreateStorage( core::cstr name, usize bytes ) -> eastl::shared_ptr<FGSharedBufferStorage> {
        auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
        storage->mDescription = rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( bytes )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
        return storage;
    }

    static auto CreatePipeline( FrameGraph &graph, eastl::string_view name, eastl::string_view shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    static auto AsRow( u32 x, u32 y = 0, u32 z = 0, u32 w = 0 ) -> float4 {
        return float4{ std::bit_cast<f32>( x ), std::bit_cast<f32>( y ), std::bit_cast<f32>( z ), std::bit_cast<f32>( w ) };
    }

    ParticleGpuWorld::ParticleGpuWorld( WorldRenderState &state )
        : ParticleGpuWorld( state.GetGeometry().mGraphWorld ) {
    }

    ParticleGpuWorld::ParticleGpuWorld( const scene::World *world )
        : mWorld{ world } {
        const auto &size{ kParticleCollisionDepthSize };

        const auto set{ [this]( ParticleGpuStorage storage, usize bytes ) {
            mStorages[static_cast<u32>( storage )] = CreateStorage( GetParticleGpuStorageName( storage ), bytes );
        } };

        set( ParticleGpuStorage::ePool, usize{ kGpuParticlePoolCapacity } * sizeof( ParticleGpuState ) );
        set( ParticleGpuStorage::eDeadList, usize{ kGpuParticlePoolCapacity } * sizeof( u32 ) );
        set( ParticleGpuStorage::eAliveLists, usize{ kGpuParticlePoolCapacity } * 2 * sizeof( u32 ) );
        set( ParticleGpuStorage::eCounters, sizeof( ParticleGpuCounters ) );
        set( ParticleGpuStorage::eLiveCounts, usize{ kGpuParticleCountWords } * sizeof( u32 ) );
        set( ParticleGpuStorage::eEmitters, usize{ kMaxGpuParticleEmitters } * sizeof( ParticleGpuEmitter ) );
        set( ParticleGpuStorage::eModules, usize{ kMaxGpuParticleModuleRows } * sizeof( float4 ) );
        set( ParticleGpuStorage::eCurves, usize{ kMaxGpuParticleCurves } * kGpuParticleCurveRows * sizeof( float4 ) );
        set( ParticleGpuStorage::eSpawns, usize{ kMaxGpuParticleEmitters } * sizeof( ParticleGpuSpawnRequest ) );
        set( ParticleGpuStorage::eCollisionFrame, sizeof( ParticleCollisionFrame ) );
        set( ParticleGpuStorage::eCollisionDepth, usize{ size.x } * size.y * sizeof( f32 ) );

        // Sized as meshes are used ( PackMeshes ).
        set( ParticleGpuStorage::eMeshes, sizeof( ParticleGpuMesh ) );
        set( ParticleGpuStorage::eMeshData, sizeof( float4 ) );
        set( ParticleGpuStorage::ePalettes, sizeof( float4x4 ) );
    }

    auto ParticleGpuWorld::GetStorage( ParticleGpuStorage storage ) const -> const eastl::shared_ptr<FGSharedBufferStorage> & {
        return mStorages[static_cast<u32>( storage )];
    }

    auto ParticleGpuWorld::GetSlot( u64 instanceID ) const -> u32 {
        const auto found{ mSlotByInstance.find( instanceID ) };
        return found != mSlotByInstance.end() ? found->second : kInvalidGpuParticleSlot;
    }

    auto ParticleGpuWorld::GetSlotCount() const -> u32 {
        return as<u32>( mEmitters.size() );
    }

    auto ParticleGpuWorld::GetLiveBound() const -> u32 {
        return mLiveBound;
    }

    auto ParticleGpuWorld::GetStatistics( u64 instanceID ) const -> ParticleGpuStatistics {
        const auto slot{ GetSlot( instanceID ) };

        if ( slot == kInvalidGpuParticleSlot || mReadback.empty() ) {
            return {};
        }

        const auto dropped{ mReadback[kMaxGpuParticleEmitters + slot] };
        const auto base{ slot < mDroppedBase.size() ? mDroppedBase[slot] : 0u };

        return { .mLive = mReadback[slot], .mDropped = dropped >= base ? dropped - base : 0u, .mValid = true };
    }

    auto ParticleGpuWorld::ClaimCollision( const void *view, u64 frame ) -> bool {
        const bool stale{ mCollisionView == nullptr || mCollisionFrame + kCollisionStaleFrames < frame };

        if ( mCollisionView != view && !stale ) {
            return false;
        }

        mCollisionView = view;
        mCollisionFrame = frame;
        return true;
    }

    auto ParticleGpuWorld::Invalidate() -> void {
        mInitialized = false;
        mReadback.clear();
        mDroppedBase.clear();
        mSlots.clear();
        mSlotByInstance.clear();
        mCollisionView = nullptr;
    }

    auto ParticleGpuWorld::AllocateSlot( u64 instance ) -> u32 {
        auto slot{ kInvalidGpuParticleSlot };

        for ( u32 index{}; index < mSlots.size() && slot == kInvalidGpuParticleSlot; ++index ) {
            if ( mSlots[index].mState == SlotState::eFree ) {
                slot = index;
            }
        }

        if ( slot == kInvalidGpuParticleSlot ) {
            if ( mSlots.size() == kMaxGpuParticleEmitters ) {
                return kInvalidGpuParticleSlot;
            }

            slot = as<u32>( mSlots.size() );
            mSlots.emplace_back();
        }

        mSlots[slot] = { .mInstance = instance, .mState = SlotState::eUsed };

        // Dropped spawns are counted from here for the new instance.
        mDroppedBase.resize( kMaxGpuParticleEmitters );
        mDroppedBase[slot] = mReadback.empty() ? 0u : mReadback[kMaxGpuParticleEmitters + slot];

        return slot;
    }

    auto ParticleGpuWorld::LowerCurve( const ParticleCurve &curve ) -> u32 {
        const auto index{ as<u32>( mCurves.size() / kGpuParticleCurveRows ) };

        mCurves.push_back( AsRow( curve.mCount ) );
        mCurves.push_back( float4{ curve.mTimes[0], curve.mTimes[1], curve.mTimes[2], curve.mTimes[3] } );
        mCurves.push_back( float4{ curve.mTimes[4], curve.mTimes[5], curve.mTimes[6], curve.mTimes[7] } );
        mCurves.insert( mCurves.end(), curve.mValues.begin(), curve.mValues.end() );

        return index;
    }

    // One record per enabled module: the type, then each parameter as a row. A curve
    // parameter's row holds the curve's index instead.
    auto ParticleGpuWorld::LowerStack( const eastl::vector<ParticleModule> &stack ) -> u32 {
        u32 count{};

        for ( const auto &module: stack ) {
            if ( !module.mEnabled ) {
                continue;
            }

            const auto &descriptor{ module.GetDescriptor() };
            mModules.push_back( AsRow( static_cast<u32>( module.mType ) ) );

            for ( u32 index{}; index < ParticleModule::kMaxParameters; ++index ) {
                if ( index >= descriptor.mParameters.size() ) {
                    mModules.push_back( float4{ 0.0f } );
                    continue;
                }

                const auto kind{ descriptor.mParameters[index].mKind };
                const bool curve{ kind == ParticleParameterKind::eCurve || kind == ParticleParameterKind::eColorCurve };
                const auto &parameter{ module.mParameters[index] };

                mModules.push_back( curve ? AsRow( LowerCurve( parameter.mCurve ) ) : parameter.mValue );
            }

            ++count;
        }

        return count;
    }

    auto ParticleGpuWorld::AddMesh( const ParticleMeshPose &pose ) -> u32 {
        mMeshes.push_back( {
            .mToEmitter = pose.mToEmitter,
            .mNormalToEmitter = pose.mNormalToEmitter,
            .mPaletteFirst = as<u32>( mPalettes.size() ),
            .mPaletteCount = as<u32>( pose.mPalette.size() ),
        } );

        mMeshTables.push_back( pose.mTable );
        mPalettes.insert( mPalettes.end(), pose.mPalette.begin(), pose.mPalette.end() );

        return as<u32>( mMeshes.size() );
    }

    auto ParticleGpuWorld::PackTable( const ParticleMeshTable &table ) -> void {
        const auto &positions{ table.GetMesh().GetCollisionVertices() };
        const auto normals{ table.GetNormals() };

        for ( const auto &triangle: table.GetTriangles() ) {
            mMeshData.push_back( AsRow( triangle.mVertices.x, triangle.mVertices.y, triangle.mVertices.z, triangle.mAlias ) );
            mMeshData.push_back( float4{ triangle.mThreshold, 0.0f, 0.0f, 0.0f } );
        }

        for ( usize index{}; index < normals.size(); ++index ) {
            mMeshData.push_back( float4{ positions[index], 1.0f } );
            mMeshData.push_back( float4{ normals[index], 0.0f } );
        }

        if ( !table.IsSkinned() ) {
            return;
        }

        for ( const auto &skin: table.GetMesh().GetSkinningVertices() ) {
            mMeshData.push_back( AsRow( skin.mJoints0.x, skin.mJoints0.y, skin.mJoints0.z, skin.mJoints0.w ) );
            mMeshData.push_back( skin.mWeights0 );
            mMeshData.push_back( AsRow( skin.mJoints1.x, skin.mJoints1.y, skin.mJoints1.z, skin.mJoints1.w ) );
            mMeshData.push_back( skin.mWeights1 );
        }
    }

    auto ParticleGpuWorld::PackMeshes( FGResourcePreparationContext &context, const ParticleGpuWorldInfo &info ) -> void {
        if ( mMeshes.empty() ) {
            return;
        }

        const auto find{ [this]( const ParticleMeshTableHandle &table ) {
            return eastl::find_if( mPackedTables.begin(), mPackedTables.end(), [&table]( const PackedTable &packed ) { return packed.mTable == table; } );
        } };

        const bool packed{ eastl::all_of( mMeshTables.begin(), mMeshTables.end(), [&]( const auto &table ) { return find( table ) != mPackedTables.end(); } ) };

        // A mesh joined: pack the tables in use now, which drops the ones no longer used.
        if ( !packed ) {
            mPackedTables.clear();
            mMeshData.clear();

            for ( const auto &table: mMeshTables ) {
                if ( find( table ) != mPackedTables.end() ) {
                    continue;
                }

                const auto first{ as<u32>( mMeshData.size() ) };
                const auto vertices{ first + as<u32>( table->GetTriangles().size() ) * kGpuParticleMeshTriangleRows };

                mPackedTables.push_back( {
                    .mTable = table,
                    .mTriangleFirst = first,
                    .mVertexFirst = vertices,
                    .mSkinFirst = vertices + as<u32>( table->GetNormals().size() ) * kGpuParticleMeshVertexRows,
                } );

                PackTable( *table );
            }

            ( void )context.EnsureBufferCapacity( info.Get( ParticleGpuStorage::eMeshData ), mMeshData.size() * sizeof( float4 ) );
        }

        for ( usize index{}; index < mMeshes.size(); ++index ) {
            const auto &table{ *find( mMeshTables[index] ) };
            auto &mesh{ mMeshes[index] };
            mesh.mTriangleFirst = table.mTriangleFirst;
            mesh.mTriangleCount = as<u32>( table.mTable->GetTriangles().size() );
            mesh.mVertexFirst = table.mVertexFirst;
            mesh.mVertexCount = as<u32>( table.mTable->GetNormals().size() );
            mesh.mSkinFirst = table.mSkinFirst;
        }

        ( void )context.EnsureBufferCapacity( info.Get( ParticleGpuStorage::eMeshes ), mMeshes.size() * sizeof( ParticleGpuMesh ) );
        ( void )context.EnsureBufferCapacity( info.Get( ParticleGpuStorage::ePalettes ), eastl::max<usize>( mPalettes.size(), 1 ) * sizeof( float4x4 ) );
    }

    auto ParticleGpuWorld::Prepare( FGResourcePreparationContext &context, Blackboard &blackboard ) -> void {
        MKT_BEGIN_PROFILER();

        mEmitters.clear();
        mModules.clear();
        mCurves.clear();
        mSpawns.clear();
        mMeshes.clear();
        mMeshTables.clear();
        mPalettes.clear();
        mSpawnTotal = 0;
        mLiveBound = 0;
        mCollisionUsed = false;
        mPreparedFrame = RenderSystem::Get().GetFrameIndex();

        // A slot drained last frame is free again; the others must be seen again this frame.
        for ( auto &slot: mSlots ) {
            if ( slot.mState == SlotState::eDraining ) {
                slot = {};
            }

            slot.mSeen = false;
        }

        if ( !mWorld ) {
            return;
        }

        const auto &origin{ mWorld->GetOrigin() };
        mOriginShift = float3{ origin - mOrigin };
        mOrigin = origin;

        mEmitters.resize( mSlots.size() );

        for ( const auto [entity, simulator, tag]: mWorld->GetRegistry().view<particles::ParticleSimulatorComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            u32 mesh{};// The simulator's record, added by its first emitter that needs it.

            for ( const auto &instance: simulator.GetInstances() ) {
                if ( !instance.GetEmitter() || instance.GetSimulationMode() != ParticleSimulationMode::eGpu ||
                     instance.GetPlayback() == ParticlePlayback::eStopped ) {
                    continue;
                }

                auto slot{ GetSlot( instance.GetID() ) };

                if ( slot == kInvalidGpuParticleSlot ) {
                    slot = AllocateSlot( instance.GetID() );

                    if ( slot == kInvalidGpuParticleSlot ) {
                        continue;
                    }

                    mSlotByInstance[instance.GetID()] = slot;
                    mEmitters.resize( mSlots.size() );
                }

                const auto &description{ instance.GetEmitter()->GetDescription() };
                const auto work{ instance.TakeGpuWork() };

                // Rows a lowered emitter can need at most: the uploads are fixed in size.
                const auto rows{ ( description.GetStack( ParticleStage::eParticleSpawn ).size() +
                                     description.GetStack( ParticleStage::eParticleUpdate ).size() ) * kGpuParticleModuleRows };
                const auto curves{ ( description.GetStack( ParticleStage::eParticleUpdate ).size() ) * ParticleModule::kMaxParameters };

                if ( mModules.size() + rows > kMaxGpuParticleModuleRows ||
                     mCurves.size() / kGpuParticleCurveRows + curves > kMaxGpuParticleCurves ) {
                    MKT_CORE_LOGGER_ERROR( "GPU particle module storage is full; an emitter is skipped this frame." );
                    continue;
                }

                mSlots[slot].mSeen = true;

                auto &emitter{ mEmitters[slot] };
                emitter = {
                    .mWorld = work.mWorld,
                    .mGeneration = as<u32>( instance.GetRestartRevision() ),
                    .mCapacity = description.mCapacity,
                    .mSteps = work.mSteps,
                    .mActive = 1,
                    .mSpawnFirst = as<u32>( mModules.size() ),
                };

                emitter.mSpawnCount = LowerStack( description.GetStack( ParticleStage::eParticleSpawn ) );
                emitter.mUpdateFirst = as<u32>( mModules.size() );
                emitter.mUpdateCount = LowerStack( description.GetStack( ParticleStage::eParticleUpdate ) );
                emitter.mStep = static_cast<f32>( ParticleEmitterInstance::kFixedStep );
                emitter.mSeed = instance.GetAppliedSeed();

                if ( work.mSpawns > 0 && description.UsesMesh() && simulator.GetMeshPose().IsValid() ) {
                    mesh = mesh != 0 ? mesh : AddMesh( simulator.GetMeshPose() );
                    emitter.mMesh = mesh;
                }

                if ( work.mSpawns > 0 ) {
                    mSpawns.push_back( {
                        .mSlot = slot,
                        .mFirst = mSpawnTotal,
                        .mCount = work.mSpawns,
                        .mSeed = instance.GetAppliedSeed(),
                        .mTextureSlot = work.mTextureSlot,
                        .mSpawnBase = work.mSpawnBase,
                    } );

                    mSpawnTotal += work.mSpawns;
                }

                mLiveBound += description.mCapacity;
                mCollisionUsed |= description.UsesCollision();
            }
        }

        // Unseen slots upload inactive once, so the simulation kills their particles.
        for ( u32 index{}; index < mSlots.size(); ++index ) {
            auto &slot{ mSlots[index] };

            if ( slot.mState == SlotState::eUsed && !slot.mSeen ) {
                mSlotByInstance.erase( slot.mInstance );
                slot.mState = SlotState::eDraining;
                mEmitters[index] = ParticleGpuEmitter{};
            }
        }

        // Trailing free slots need no upload.
        while ( !mSlots.empty() && mSlots.back().mState == SlotState::eFree ) {
            mSlots.pop_back();
        }

        mEmitters.resize( mSlots.size() );
        mLiveBound = eastl::min( mLiveBound, kGpuParticlePoolCapacity );

        PackMeshes( context, blackboard.Get<ParticleGpuWorldInfo>() );
    }

    auto ParticleGpuWorld::RegisterWorldGraph( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<ParticleGpuWorldInfo>() };

        for ( u32 index{}; index < kParticleGpuStorageCount; ++index ) {
            info.mBuffers[index] = graph.ImportBuffer( kStorageNames[index], [this, index] {
                return mStorages[index];
            } );
        }

        info.mFramePipeline = CreatePipeline( graph, "ParticleGpu_FramePipeline", "particles/ParticleFrame_Comp.slang" );
        info.mSimulatePipeline = CreatePipeline( graph, "ParticleGpu_SimulatePipeline", "particles/ParticleSimulate_Comp.slang" );
        info.mSpawnPipeline = CreatePipeline( graph, "ParticleGpu_SpawnPipeline", "particles/ParticleSpawn_Comp.slang" );

        using enum ParticleGpuStorage;

        graph.AddTask( FGTask::Transfer( "ParticleGpu_Upload", kPassGroup )
            .CopyDestination( info.Get( eEmitters ) )
            .CopyDestination( info.Get( eModules ) )
            .CopyDestination( info.Get( eCurves ) )
            .CopyDestination( info.Get( eSpawns ) )
            .CopyDestination( info.Get( eMeshes ) )
            .CopyDestination( info.Get( eMeshData ) )
            .CopyDestination( info.Get( ePalettes ) )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<ParticleGpuWorldInfo>() };

                context.UploadArray( data.Get( eEmitters ), 0, mEmitters );
                context.UploadArray( data.Get( eModules ), 0, mModules );
                context.UploadArray( data.Get( eCurves ), 0, mCurves );
                context.UploadArray( data.Get( eSpawns ), 0, mSpawns );
                context.UploadArray( data.Get( eMeshes ), 0, mMeshes );
                context.UploadArray( data.Get( ePalettes ), 0, mPalettes );

                // Tables stay on the GPU until another mesh joins.
                context.UploadArray( data.Get( eMeshData ), 0, mMeshData );
                mMeshData = {};
            } ) );

        graph.AddTask( FGTask::Compute( "ParticleGpu_Frame", kPassGroup )
            .ReadsWrites( info.Get( eDeadList ) )
            .ReadsWrites( info.Get( eLiveCounts ) )
            .ReadsWrites( info.Get( eCounters ) )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<ParticleGpuWorldInfo>() };
                const auto mode{ mInitialized ? ParticleFrameMode::eBegin : ParticleFrameMode::eInitialize };

                context.Bind( data.mFramePipeline );
                context.SetParameters( FrameParameters{
                    .mDeadList = context.GetAddress( data.Get( eDeadList ) ),
                    .mLiveCounts = context.GetAddress( data.Get( eLiveCounts ) ),
                    .mCounters = context.GetAddress( data.Get( eCounters ) ),
                    .mMode = static_cast<u32>( mode ),
                    .mCapacity = kGpuParticlePoolCapacity,
                    .mEmitterCapacity = kGpuParticleCountWords,
                } );

                // Initialisation writes every index; beginning a frame is one thread.
                const auto threads{ mInitialized ? 1u : eastl::max( kGpuParticlePoolCapacity, kGpuParticleCountWords ) };
                context.Dispatch( GetGroupCount( threads, kGpuParticleGroupSize ), 1, 1 );
                mInitialized = true;
            } ) );

        graph.AddTask( FGTask::Compute( "ParticleGpu_Simulate", kPassGroup )
            .Reads( info.Get( eEmitters ) )
            .Reads( info.Get( eModules ) )
            .Reads( info.Get( eCurves ) )
            .Reads( info.Get( eCollisionFrame ) )
            .Reads( info.Get( eCollisionDepth ) )
            .ReadsWrites( info.Get( ePool ) )
            .ReadsWrites( info.Get( eDeadList ) )
            .ReadsWrites( info.Get( eAliveLists ) )
            .ReadsWrites( info.Get( eCounters ) )
            .ReadsWrites( info.Get( eLiveCounts ) )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<ParticleGpuWorldInfo>() };
                // The depth copy is last frame's: after an origin shift it is in the old space.
                const bool shifted{ mOriginShift != float3{ 0.0f } };
                const bool collision{ mCollisionUsed && mCollisionView && mCollisionFrame + kCollisionStaleFrames >= mPreparedFrame && !shifted };

                context.Bind( data.mSimulatePipeline );
                context.SetParameters( SimulateParameters{
                    .mPool = context.GetAddress( data.Get( ePool ) ),
                    .mDeadList = context.GetAddress( data.Get( eDeadList ) ),
                    .mAliveLists = context.GetAddress( data.Get( eAliveLists ) ),
                    .mCounters = context.GetAddress( data.Get( eCounters ) ),
                    .mLiveCounts = context.GetAddress( data.Get( eLiveCounts ) ),
                    .mEmitters = context.GetAddress( data.Get( eEmitters ) ),
                    .mModules = context.GetAddress( data.Get( eModules ) ),
                    .mCurves = context.GetAddress( data.Get( eCurves ) ),
                    .mCollisionFrame = context.GetAddress( data.Get( eCollisionFrame ) ),
                    .mCollisionDepth = context.GetAddress( data.Get( eCollisionDepth ) ),
                    .mOriginShift = float4{ mOriginShift, 0.0f },
                    .mCapacity = kGpuParticlePoolCapacity,
                    .mCollision = collision ? 1u : 0u,
                    .mEmitterCount = as<u32>( mEmitters.size() ),
                } );

                // Threads past the current alive count return at once: the count stays on the GPU.
                context.Dispatch( GetGroupCount( kGpuParticlePoolCapacity, kGpuParticleGroupSize ), 1, 1 );
            } ) );

        // Statistics: the counts are copied every frame and read once that copy completed.
        info.mStatisticsReadback = graph.Create( FGBufferDescription{}
            .SetName( "ParticleGpu_StatisticsReadback" )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( usize{ kGpuParticleCountWords } * sizeof( u32 ) )
            .SetHeapType( rhi::HeapType::eReadback ) );

        graph.RegisterReadback( [this]( Blackboard &blackboard, const FGResourceManager &manager ) {
            const auto *address{ manager.GetBufferMappedAddress( blackboard.Get<ParticleGpuWorldInfo>().mStatisticsReadback ) };

            if ( address && mInitialized ) {
                mReadback.resize( kGpuParticleCountWords );
                std::memcpy( mReadback.data(), address, mReadback.size() * sizeof( u32 ) );
            }
        }, true );

        graph.AddTask( FGTask::Compute( "ParticleGpu_Spawn", kPassGroup )
            .Reads( info.Get( eEmitters ) )
            .Reads( info.Get( eModules ) )
            .Reads( info.Get( eCurves ) )
            .Reads( info.Get( eSpawns ) )
            .Reads( info.Get( eMeshes ) )
            .Reads( info.Get( eMeshData ) )
            .Reads( info.Get( ePalettes ) )
            .ReadsWrites( info.Get( ePool ) )
            .ReadsWrites( info.Get( eDeadList ) )
            .ReadsWrites( info.Get( eAliveLists ) )
            .ReadsWrites( info.Get( eCounters ) )
            .ReadsWrites( info.Get( eLiveCounts ) )
            .RunsWhen( [this] { return mSpawnTotal != 0; } )
            .Executes( [this]( ComputeContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<ParticleGpuWorldInfo>() };

                context.Bind( data.mSpawnPipeline );
                context.SetParameters( SpawnParameters{
                    .mMeshes = context.GetAddress( data.Get( eMeshes ) ),
                    .mMeshData = context.GetAddress( data.Get( eMeshData ) ),
                    .mPalettes = context.GetAddress( data.Get( ePalettes ) ),
                    .mPool = context.GetAddress( data.Get( ePool ) ),
                    .mDeadList = context.GetAddress( data.Get( eDeadList ) ),
                    .mAliveLists = context.GetAddress( data.Get( eAliveLists ) ),
                    .mCounters = context.GetAddress( data.Get( eCounters ) ),
                    .mLiveCounts = context.GetAddress( data.Get( eLiveCounts ) ),
                    .mEmitters = context.GetAddress( data.Get( eEmitters ) ),
                    .mModules = context.GetAddress( data.Get( eModules ) ),
                    .mCurves = context.GetAddress( data.Get( eCurves ) ),
                    .mSpawns = context.GetAddress( data.Get( eSpawns ) ),
                    .mCapacity = kGpuParticlePoolCapacity,
                    .mRequestCount = as<u32>( mSpawns.size() ),
                    .mSpawnTotal = mSpawnTotal,
                } );

                context.Dispatch( GetGroupCount( mSpawnTotal, kGpuParticleGroupSize ), 1, 1 );
            } ) );

        graph.AddTask( FGTask::Transfer( "ParticleGpu_Statistics", kPassGroup )
            .CopySource( info.Get( eLiveCounts ) )
            .CopyDestination( info.mStatisticsReadback )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<ParticleGpuWorldInfo>() };
                context.CopyBuffer( data.Get( eLiveCounts ), data.mStatisticsReadback );
            } ) );
    }

}// namespace mikoto::particles
