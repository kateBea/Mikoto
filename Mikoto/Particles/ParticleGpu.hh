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

// =================================================
// GPU particle simulation, owned by the world and run once a frame in its render graph
// ( WorldRenderGraph ), whatever the number of views.
//
// Memory is one pool shared by every GPU emitter, managed with a dead list ( free particle
// indices ) and two alive lists that swap each frame:
//   1. frame:    flips the alive lists and empties the next one;
//   2. simulate: every live particle takes its emitter's steps; survivors go to the next
//                alive list, the dead back to the dead list;
//   3. spawn:    new particles pop the dead list and join the next alive list.
// Emitters take particles from the pool as they spawn instead of reserving their capacity.
//
// Module stacks are lowered to records ( a type, then its parameters ) that one spawn and
// one simulate kernel walk; each module type is one Slang function mirroring its CPU
// evaluator ( particles/ParticleGpu.slang ).
//
// References: Tardif, "GPU Particles" ( https://alextardif.com/Particles.html );
// Wicked Engine, "GPU-based particle simulation"; AMD GPUParticles11.
// =================================================

#ifndef MIKOTO_PARTICLES_PARTICLE_GPU_HH
#define MIKOTO_PARTICLES_PARTICLE_GPU_HH

#include <EASTL/array.h>
#include <EASTL/hash_map.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/WorldRenderExtension.hh>
#include <Particles/ParticleMeshSampling.hh>
#include <Particles/ParticleModules.hh>
#include <Particles/ParticleTypes.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {
    class FrameGraph;
    class FGResourcePreparationContext;
    class WorldRenderState;
}

namespace mikoto::particles {

    /** Particles all GPU emitters of a world share; 96 bytes each ( 24 MiB ). */
    inline constexpr core::u32 kGpuParticlePoolCapacity{ 1u << 18 };
    inline constexpr core::u32 kMaxGpuParticleEmitters{ 4096 };
    inline constexpr core::u32 kGpuParticleGroupSize{ 256 };

    /** Lowered module stacks: float4 rows of module records, and curves. */
    inline constexpr core::u32 kMaxGpuParticleModuleRows{ 1u << 16 };
    inline constexpr core::u32 kMaxGpuParticleCurves{ 4096 };

    /** A module record: a header row ( its type ), then one row per parameter. */
    inline constexpr core::u32 kGpuParticleModuleRows{ 1 + ParticleModule::kMaxParameters };

    /** A curve: a header row ( key count ), two rows of key times, then one row per key value. */
    inline constexpr core::u32 kGpuParticleCurveRows{ 3 + ParticleCurve::kMaxKeys };

    /**
     * Sampling tables as float4 rows ( ParticleGpuMesh ): two a triangle, two a vertex, and four
     * more for a skinned vertex.
     */
    inline constexpr core::u32 kGpuParticleMeshTriangleRows{ 2 };
    inline constexpr core::u32 kGpuParticleMeshVertexRows{ 2 };
    inline constexpr core::u32 kGpuParticleMeshSkinRows{ 4 };

    /** The main view's depth, copied each frame at this size for collisions one frame later. */
    inline constexpr core::uint2 kParticleCollisionDepthSize{ 480, 270 };

    inline constexpr core::u32 kInvalidGpuParticleSlot{ 0xffffffffu };

    // =================================================
    // GPU layouts, mirrored in particles/ParticleGpu.slang
    // =================================================

    /** A particle as shaders store it. */
    struct ParticleGpuState {
        core::float4 mPositionAge{};
        core::float4 mVelocityLifetime{};
        core::float4 mBaseColor{};
        core::float4 mColor{};
        core::float4 mSizes{};  /**< Base size, size, rotation, random. */
        core::uint4 mIdentity{}; /**< Emitter slot, emitter generation, texture slot, 0. */
    };

    /** An emitter as shaders read it. */
    struct ParticleGpuEmitter {
        core::float4x4 mWorld{ 1.0f };

        core::u32 mGeneration{}; /**< The instance's restart revision: particles of an older one die. */
        core::u32 mCapacity{};
        core::u32 mSteps{};     /**< Fixed steps to integrate this frame. */
        core::u32 mActive{};    /**< 0 for a slot whose instance is gone: its particles die. */

        /** Rows into the module data: spawn stack, then update stack; counts are modules. */
        core::u32 mSpawnFirst{};
        core::u32 mSpawnCount{};
        core::u32 mUpdateFirst{};
        core::u32 mUpdateCount{};

        core::f32 mStep{}; /**< Seconds per fixed step. */
        core::u32 mSeed{};
        core::u32 mMesh{}; /**< Record of the mesh it emits from + 1; 0 without one. */
        core::u32 mPadding0{};
    };

    /** The mesh one simulator emits from this frame: its placement, and where its table's rows start. */
    struct ParticleGpuMesh {
        core::float4x4 mToEmitter{ 1.0f };
        core::float4x4 mNormalToEmitter{ 1.0f };

        core::u32 mTriangleFirst{};
        core::u32 mTriangleCount{};
        core::u32 mVertexFirst{};
        core::u32 mVertexCount{};

        core::u32 mSkinFirst{};
        core::u32 mPaletteFirst{};
        core::u32 mPaletteCount{}; /**< 0 for a mesh in its rest pose. */
        core::u32 mPadding0{};
    };

    /** Particles to add to an emitter this frame. */
    struct ParticleGpuSpawnRequest {
        core::u32 mSlot{};
        core::u32 mFirst{}; /**< Spawns before this request, so a thread finds its request by search. */
        core::u32 mCount{};
        core::u32 mSeed{};

        core::u32 mTextureSlot{ kInvalidParticleTextureIndex };
        core::u32 mSpawnBase{}; /**< Particles the instance spawned before: offsets the random streams. */
        core::u32 mPadding0{};
        core::u32 mPadding1{};
    };

    /** Dead count, alive counts of both lists, and which list is current. */
    struct ParticleGpuCounters {
        core::u32 mDead{};
        core::u32 mAlive[2]{};
        core::u32 mParity{};
    };

    /** The view whose depth particles collide with, as it was when that depth was copied. */
    struct ParticleCollisionFrame {
        core::float4x4 mViewProjection{ 1.0f };
        core::float4x4 mInverseViewProjection{ 1.0f };
        core::float4 mCamera{}; /**< World position. */
        core::uint4 mSize{};   /**< Depth width, height. */
    };

    // =================================================
    // World simulation
    // =================================================

    /** The simulation's buffers. */
    enum class ParticleGpuStorage : core::u32 {
        ePool,
        eDeadList,
        eAliveLists,
        eCounters,
        eLiveCounts, /**< Per emitter slot: live particles ( the capacity ), then dropped spawns. */
        eEmitters,
        eModules,
        eCurves,
        eSpawns,
        eCollisionFrame,
        eCollisionDepth,
        eMeshes,  /**< Per simulator that emits from a mesh. */
        eMeshData, /**< The sampling tables; grows with the meshes in use. */
        ePalettes, /**< Skinning palettes of the animated ones, uploaded each frame. */

        eCount
    };

    inline constexpr core::u32 kParticleGpuStorageCount{ static_cast<core::u32>( ParticleGpuStorage::eCount ) };

    /** What the GPU last reported for one emitter, a frame or two late ( no stall ). */
    struct ParticleGpuStatistics {
        core::u32 mLive{};
        core::u32 mDropped{}; /**< Spawns refused by the capacity or a full pool, since the slot was taken. */
        bool mValid{};
    };

    /** The simulation's buffers and pipelines in the world's frame graph. */
    struct ParticleGpuWorldInfo {
        eastl::array<renderer::FGBufferHandle, kParticleGpuStorageCount> mBuffers{};
        renderer::FGBufferHandle mStatisticsReadback{};

        renderer::FGPipelineHandle mFramePipeline{};
        renderer::FGPipelineHandle mSimulatePipeline{};
        renderer::FGPipelineHandle mSpawnPipeline{};

        MKT_NODISCARD auto Get( ParticleGpuStorage storage ) const -> renderer::FGBufferHandle {
            return mBuffers[static_cast<core::u32>( storage )];
        }
    };

    /** Buffer names by ParticleGpuStorage, for the world's graph and the views that import them. */
    MKT_NODISCARD auto GetParticleGpuStorageName( ParticleGpuStorage storage ) -> core::cstr;

    /** A world's particles on the graphics card, simulated once a frame before any view draws them. */
    class ParticleGpuWorld final : public renderer::IWorldRenderExtension, public core::INonCopyable, public core::INonMoveable {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Particles" };

        /** Its key among the world's render extensions ( renderer::WorldRenderState::GetExtension ). */
        static constexpr char kExtensionKey{};

        explicit ParticleGpuWorld( renderer::WorldRenderState &state );
        explicit ParticleGpuWorld( const scene::World *world );

        /** The pool starts empty again at the next frame ( world reset ). */
        auto Invalidate() -> void override;

        /** World graph work ( "Particles" ). */
        auto RegisterWorldGraph( renderer::FrameGraph &graph ) -> void;

        auto Prepare( renderer::FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;

        /** Emitter slots in use this frame, including slots draining their last particles. */
        MKT_NODISCARD auto GetSlotCount() const -> core::u32;

        /** At most this many particles are alive: the emitters' capacities, bounded by the pool. */
        MKT_NODISCARD auto GetLiveBound() const -> core::u32;

        /** The emitter slot of an instance this frame, or kInvalidGpuParticleSlot. */
        MKT_NODISCARD auto GetSlot( core::u64 instanceID ) const -> core::u32;

        /** Whether @p view publishes the collision depth in @p frame; one view does, the first to ask. */
        MKT_NODISCARD auto ClaimCollision( const void *view, core::u64 frame ) -> bool;

        /** The counts the GPU last reported for an instance; not valid before the first readback. */
        MKT_NODISCARD auto GetStatistics( core::u64 instanceID ) const -> ParticleGpuStatistics;

        /** For views. */
        MKT_NODISCARD auto GetStorage( ParticleGpuStorage storage ) const -> const eastl::shared_ptr<renderer::FGSharedBufferStorage> &;

    private:
        // [Internal types]
        enum class SlotState : core::u8 {
            eFree,
            eUsed,
            eDraining,// Uploaded inactive for one frame so its particles die, then free.
        };

        struct Slot {
            core::u64 mInstance{};
            SlotState mState{ SlotState::eFree };
            bool mSeen{};
        };

        // Where a table's rows are in the mesh data; holding the table keeps its address its own.
        struct PackedTable {
            ParticleMeshTableHandle mTable{};
            core::u32 mTriangleFirst{};
            core::u32 mVertexFirst{};
            core::u32 mSkinFirst{};
        };

    private:
        // [Internal usage]
        auto AllocateSlot( core::u64 instance ) -> core::u32;
        auto LowerCurve( const ParticleCurve &curve ) -> core::u32;
        auto LowerStack( const eastl::vector<ParticleModule> &stack ) -> core::u32;

        // Adds this frame's record for a mesh; returns its number + 1 ( ParticleGpuEmitter::mMesh ).
        auto AddMesh( const ParticleMeshPose &pose ) -> core::u32;

        // Packs the tables this frame's records use, unless they are already on the GPU, points the
        // records at them and sizes the buffers.
        auto PackMeshes( renderer::FGResourcePreparationContext &context, const ParticleGpuWorldInfo &info ) -> void;
        auto PackTable( const ParticleMeshTable &table ) -> void;

    private:
        const scene::World *mWorld{};
        eastl::array<eastl::shared_ptr<renderer::FGSharedBufferStorage>, kParticleGpuStorageCount> mStorages{};

        eastl::vector<Slot> mSlots{};
        eastl::hash_map<core::u64, core::u32> mSlotByInstance{};

        // This frame's uploads.
        eastl::vector<ParticleGpuEmitter> mEmitters{};
        eastl::vector<core::float4> mModules{};
        eastl::vector<core::float4> mCurves{};
        eastl::vector<ParticleGpuSpawnRequest> mSpawns{};

        // Meshes emitted from.
        eastl::vector<ParticleGpuMesh> mMeshes{};
        eastl::vector<core::float4x4> mPalettes{};

        core::u32 mSpawnTotal{};
        core::u32 mLiveBound{};

        eastl::vector<ParticleMeshTableHandle> mMeshTables{};// Per record of mMeshes.
        eastl::vector<PackedTable> mPackedTables{};
        eastl::vector<core::float4> mMeshData{};// Rows waiting for upload; emptied by it.
        bool mCollisionUsed{};

        // Live particles are positioned relative to the world's origin: when it moves, the
        // simulate pass moves them back by the shift before stepping.
        core::double3 mOrigin{};
        core::float3 mOriginShift{};

        // The pool's dead list is filled by the first frame pass after creation or a reset.
        bool mInitialized{};

        // Live and dropped counts per slot, as last read back; dropped counts run on per slot,
        // so each slot remembers where its current instance started.
        eastl::vector<core::u32> mReadback{};
        eastl::vector<core::u32> mDroppedBase{};

        const void *mCollisionView{};
        core::u64 mCollisionFrame{};
        core::u64 mPreparedFrame{};
    };

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_GPU_HH
