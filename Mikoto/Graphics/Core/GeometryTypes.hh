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

// GPU records of the scene geometry. Every struct here is mirrored field for field by
// base/Geometry_Types.slang.
//
//   GeometrySceneRecord      one per frame: the addresses of every table below
//   GeometryMeshRecord       one per resident mesh: arena streams, index range, meshlets, LODs
//   GeometryInstanceRecord   one per instance slot: mesh, material, flags, world bounds
//   float3x4                 one per instance slot: object-to-world rows (separate stream)
//   GeometryDrawRecord       one per draw of a draw set: index range and instance-list range
//
// Views cull instances into per-view instance lists; a draw's indirect command addresses
// its own range of that list through firstInstance.

#ifndef MIKOTO_GRAPHICS_CORE_GEOMETRY_TYPES_HH
#define MIKOTO_GRAPHICS_CORE_GEOMETRY_TYPES_HH

#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::graphics {

    /** Capacities. Instance and mesh slots are reused, so these bound live objects only. */
    inline constexpr core::u32 kGeometryMaxInstances{ 700'000 };
    inline constexpr core::u32 kGeometryMaxMeshes{ 100'000 };
    inline constexpr core::u32 kGeometryMaxMaterials{ 700'000 };

    /**
     * A draw entry holds the instance slot in its low bits and the level of detail the view's
     * cull chose in the top bits; a shadow vertex shader offsets a simplified caster by that
     * level's error. kGeometryMaxInstances fits below the shift, and the number of levels
     * MeshRenderData builds fits the remaining bits.
     */
    inline constexpr core::u32 kGeometryDrawLodShift{ 29 };
    inline constexpr core::u32 kGeometryDrawSlotMask{ ( 1u << kGeometryDrawLodShift ) - 1 };
    inline constexpr core::u32 kGeometryInvalidIndex{ ~core::u32{} };

    /**
     * Arena budgets. 48-byte mesh starts keep every float4 stream 16-byte aligned and
     * every float3 position base a multiple of its 12-byte stride.
     */
    inline constexpr core::usize kGeometryAttributeBudget{ 1024ull * 1024 * 1024 };
    inline constexpr core::usize kGeometryIndexBudget{ 1024ull * 1024 * 1024 };
    inline constexpr core::usize kGeometryAttributeAlignment{ 48 };
    inline constexpr core::usize kGeometryMeshletAlignment{ 16 };
    inline constexpr core::usize kGeometryDeformationBudget{ 768ull * 1024 * 1024 };

    inline constexpr core::usize kGeometryStaticPositionStride{ sizeof( core::float3 ) };
    inline constexpr core::usize kGeometryCachedPositionStride{ sizeof( core::float4 ) };

    /**
     * GeometryInstanceRecord::mFlags. The low byte keeps the face-flag layout every
     * geometry shader tests (MaterialFrontFacing, MaterialBackfaceDiscard).
     */
    inline constexpr core::u32 kGeometryDoubleSidedBit{ 1u << 0 };
    inline constexpr core::u32 kGeometryMirroredBit{ 1u << 1 };
    inline constexpr core::u32 kGeometryDebugShift{ 2 };// 2 bits: culling-camera diagnostics
    inline constexpr core::u32 kGeometryDebugMask{ 3u << kGeometryDebugShift };
    inline constexpr core::u32 kGeometryCoverageAttributesBit{ 1u << 4 };// opacity graph reads normals/tangents/RGB
    inline constexpr core::u32 kGeometryFadeShift{ 5 };// 3 bits: how much of it has faded for the camera ( scene::FadedComponent ), all of it at 7
    inline constexpr core::u32 kGeometryFadeMask{ 7u << kGeometryFadeShift };
    inline constexpr core::u32 kGeometryFaceFlagsMask{ 0xFFu };
    inline constexpr core::u32 kGeometryAlphaShift{ 8 };// 2 bits: material::AlphaMode
    inline constexpr core::u32 kGeometryAlphaMask{ 3u << kGeometryAlphaShift };
    inline constexpr core::u32 kGeometryUnpickableBit{ 1u << 10 };// clicks in the editor go through it ( TagComponent::IsPickable )
    inline constexpr core::u32 kGeometryCullableBit{ 1u << 11 };// bounds contain every pose
    inline constexpr core::u32 kGeometryStaticBit{ 1u << 12 };  // arena positions are final: position-only fast path
    inline constexpr core::u32 kGeometryWindBit{ 1u << 13 };    // foliage wind deforms the vertices
    inline constexpr core::u32 kGeometryLodBit{ 1u << 27 };     // the vertices are the mesh's own, but for wind and joints: takes a level of detail
    inline constexpr core::u32 kGeometryLiveBit{ 1u << 14 };    // the slot holds an instance
    inline constexpr core::u32 kGeometryDecalMeshBit{ 1u << 15 };// a mesh decal: blended over the surface beneath, casts no shadow
    inline constexpr core::u32 kGeometryDecalLayerShift{ 16 };  // 8 bits: the decal layers received ( scene::kDecalLayer* )
    inline constexpr core::u32 kGeometryDecalLayerMask{ 0xFFu };// a DBuffer mesh decal receives none: they hold the channels it writes
    inline constexpr core::u32 kGeometryDecalBufferBit{ 1u << 24 };// a mesh decal drawn into the DBuffer, not by the camera passes
    inline constexpr core::u32 kGeometryActorStaticBit{ 1u << 25 };// the actor is marked Static ( TagComponent::IsStatic )
    inline constexpr core::u32 kGeometryShadowOnlyBit{ 1u << 26 }; // only light views draw it ( MeshComponent::IsShadowOnly )

    inline constexpr core::u32 kGeometryVirtualBit{ 1u << 28 };    // may be drawn as clusters ( VirtualGeometryTypes.hh ) once its mesh has them in memory
    inline constexpr core::u32 kGeometryMovingBit{ 1u << 29 };     // was somewhere else a moment ago: shadow maps that are kept leave it out

    /** The fade bits of an instance. @param faded From 0 to 1. */
    MKT_NODISCARD constexpr auto GetGeometryFadeBits( const core::f32 faded ) -> core::u32 {
        constexpr core::u32 kGone{ kGeometryFadeMask >> kGeometryFadeShift };
        const auto steps{ faded <= 0.0f ? 0u : faded >= 1.0f ? kGone : static_cast<core::u32>( faded * static_cast<core::f32>( kGone ) + 0.5f ) };
        return steps << kGeometryFadeShift;
    }

    /** Alpha classes, in the order of a view's draw segments. */
    enum class GeometryClass : core::u32 {
        eOpaque = 0,
        eMask = 1,
        eBlend = 2,
        eCount = 3,
    };
    inline constexpr core::u32 kGeometryClassCount{ core::as<core::u32>( GeometryClass::eCount ) };

    /** Addresses of the scene tables, uploaded once per frame (storage can move when it grows). */
    struct alignas( 16 ) GeometrySceneRecord {
        // Instances and meshes.
        core::u64 mInstances{};      /**< GeometryInstanceRecord[slot] */
        core::u64 mTransforms{};     /**< float3x4[slot], rows */
        core::u64 mMeshes{};         /**< GeometryMeshRecord[mesh] */

        // Geometry arenas.
        core::u64 mAttributes{};     /**< attribute arena: offsets in mesh records are bytes into it */
        core::u64 mIndices{};        /**< index arena: mesh-local u32 indices */
        core::u64 mMeshlets{};       /**< meshlet arena: offsets in mesh records are bytes into it */

        // Materials.
        core::u64 mMaterials{};      /**< MeshMaterialInfo[material] */
        core::u64 mMaterialDeforms{}; /**< GeometryMaterialDeform[material] */

        // Deformation.
        core::u64 mPalettes{};       /**< float4x4: every palette packed, a range per skin */
        core::u64 mDeformation{};    /**< float4 positions then normals per deformation job */
        core::u64 mWind{};           /**< float4 per wind slot: sampled velocity, scene time */

        core::u64 mLods{};     /**< GeometryLod[] */

        core::u32 mInstanceCount{};  /**< slot capacity in use */
        core::u32 mFrame{};          /**< counts the view's frames */

        core::u64 mPartitions{};     /**< GeometryInstancePartition[] */
        core::u64 mPartitionSlots{}; /**< kGeometryPartitionSize instance slots for each */

        core::u64 mImpostors{}; /**< GeometryImpostorPlacement[] */

        // Virtual geometry.
        core::u64 mVirtualMeshes{}; /**< VirtualMeshRecord[] */
        core::u64 mVirtualNodes{};  /**< VirtualNode[] */
        core::u64 mVirtualGroups{}; /**< VirtualGroup[] */
        core::u64 mVirtualPages{};
        core::u64 mVirtualParts{}; /**< VirtualPart[], and which of them their groups belong to */
        core::u64 mPadding{};
    };

    /** One resident mesh. Stream offsets are bytes into the attribute arena; an absent
     * joint stream is zero. Meshlet offsets are bytes into the meshlet arena. */
    struct alignas( 16 ) GeometryMeshRecord {
        core::float3 mCenter{};      /**< local bounds */
        core::u32 mVertexCount{};
        core::float3 mExtent{};

        // Where its streams start in the arenas.
        core::u32 mFirstIndex{};     /**< in the index arena */
        core::u32 mIndexCount{};
        core::u32 mPositionOffset{};
        core::u32 mNormalOffset{};
        core::u32 mColorOffset{};
        core::u32 mUv0Offset{};
        core::u32 mUv1Offset{};
        core::u32 mJoints0Offset{};
        core::u32 mWeights0Offset{};
        core::u32 mJoints1Offset{};
        core::u32 mWeights1Offset{};

        // Meshlets.
        core::u32 mMeshletCount{};
        core::u32 mMeshletDescriptions{};
        core::u32 mMeshletVertices{};
        core::u32 mMeshletTriangles{};

        core::u32 mLodOffset{}; /**< first GeometryLod */
        core::u32 mLodCount{};
        core::u32 mMeshletTriangleIds{}; /**< meshlet of each original triangle ( meshlet debug view ) */

        core::u32 mVirtualMesh{}; /**< VirtualMeshRecord + 1; 0 without, or while its coarsest clusters aren't in memory */

        core::u32 mFullTriangles{}; /**< of the whole mesh, whichever version of it is here ( MeshDetail ) */
        core::u32 mMorphOffset{};   /**< its MorphTargets, behind its streams; 0 without */
    };

    /** One level of detail of a mesh; level 0 is the full mesh. */
    struct GeometryLod {
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::f32 mError{};        /**< how far the surface or its texture may be off, in mesh units */
        core::f32 mScreenHeight{}; /**< drawn below this share of the view's height; 0 follows the error */
        core::u32 mFirstMeshlet{}; /**< in the mesh's meshlet descriptions */
        core::u32 mMeshletCount{};
    };

    /** One instance slot. Bounds are world space; mScale is the largest axis scale. */
    struct alignas( 16 ) GeometryInstanceRecord {
        core::u32 mMesh{};       /**< GeometryMeshRecord index */
        core::u32 mMaterial{};
        core::u32 mObjectID{};
        core::u32 mFlags{};

        // Deformation, if any.
        core::u32 mPalette{};    /**< first palette matrix + 1; 0 = bind pose */
        core::u32 mDeformation{}; /**< first float4 of cached positions + 1; normals follow vertexCount later */
        core::u32 mWind{};       /**< wind slot + 1 */

        core::u32 mCameraDraw{}; /**< draw of the camera set ( but blended ones: the first of one per level of detail ) */

        // World bounds, and the light set's draw.
        core::float3 mCenter{};
        core::u32 mLightDraw{};  /**< first draw of the light set ( one per level of detail ) */
        core::float3 mExtent{};
        core::f32 mScale{};

        core::u32 mImpostor{}; /**< GeometryImpostorPlacement + 1; 0 without */

        /** A drawn face's head ( animation::HeadBinding ): its matrix in the palette + 1, 0 = still, and two octahedral directions. */
        core::u32 mHead{};
        core::u32 mHeadForward{};
        core::u32 mHeadUp{};
    };

    /**
     * How a mesh stands in the model whose pictures replace it far away ( asset::Impostor ). Every mesh
     * of a model goes at the same moment, since all measure the model; one of them, the carrier, brings
     * the card.
     */
    struct alignas( 16 ) GeometryImpostorPlacement {
        core::float3 mCenter{}; /**< the sphere around the model, in the mesh's space */
        core::f32 mRadius{};
        core::float4 mRotation{}; /**< from the mesh to its model */

        core::u32 mImpostor{}; /**< in GeometryWorld::GetImpostors */
        core::u32 mIsCarrier{};
        core::f32 mScreenHeight{}; /**< of the view's height: below it there is only the card */
        core::u32 mPadding{};
    };

    /** A view's list of cards starts with the arguments of its one draw. */
    inline constexpr core::usize kGeometryImpostorHeaderBytes{ 16 };
    inline constexpr core::u32 kGeometryImpostorFadeSteps{ 8 };

    /** Two triangles for each of eight rows ( base/Impostor_Helpers.slang ). */
    inline constexpr core::u32 kImpostorCardVertices{ 48 };

    /** Per-material deformation controls, indexed like the material table. */
    struct GeometryMaterialDeform {
        core::float4 mFoliageMotion{}; /**< height, trunk bend, branch motion, leaf flutter */
        core::float4 mFoliageShape{}; /**< local root height, frequency */
    };

    /** One draw of a draw set: what its indirect command draws, and where its instances go.
     * The command template is { mIndexCount, 0, mFirstIndex, mVertexOffset, mFirstInstance }. */
    /** A draw of one mesh by itself, for passes that need few: the arena range of its mesh ( mesh-local vertex indices ). */
    struct GeometryMeshDraw {
        core::u32 mSlot{};
        core::u32 mIndexCount{};
        core::u32 mFirstIndex{};
    };

    /** What culling needs to write a draw: the mesh's range and the room for its instances. */
    struct GeometryDrawRecord {
        // Indirect draw arguments.
        core::u32 mIndexCount{};
        core::u32 mFirstIndex{};
        core::i32 mVertexOffset{};
        core::u32 mFirstInstance{}; /**< base of this draw's range in the view's instance list */

        core::u32 mCapacity{};     /**< instances that may land here */
        core::u32 mClass{};        /**< GeometryClass */

        core::u32 mMesh{};
        core::u32 mPadding{};
    };

    /** Views per light-view batch dispatch (shadow faces, cloud shadows, water captures). */
    inline constexpr core::u32 kGeometryMaxLightViews{ 128 };// views per batch: shadow maps, cloud casters, captures
    inline constexpr core::u32 kGeometryCullGroupSize{ 64 };

    /** Camera culling counters, in the order of kGeometryCullStatistic* in base/Geometry_Types.slang. */
    enum class GeometryCullStatistic : core::u32 {
        eCandidates, /**< live instances tested */
        eInside,    /**< inside the view frustum */
        eOccluded,  /**< inside, hidden by the Hi-Z */
        eVisible,   /**< drawn */
        eTriangles, /**< of what is drawn, at its levels of detail */
        eFullTriangles, /**< the same with full meshes */
        eCount
    };
    inline constexpr core::u32 kGeometryCullStatisticCount{ core::as<core::u32>( GeometryCullStatistic::eCount ) };

    // GeometryCullView::mFlags.
    inline constexpr core::u32 kGeometryCullFrustumBit{ 1u << 0 };
    inline constexpr core::u32 kGeometryCullClipPlaneBit{ 1u << 1 };
    inline constexpr core::u32 kGeometryCullPositionOnlyBit{ 1u << 2 };// skip non-static instances
    inline constexpr core::u32 kGeometryCullLodBit{ 1u << 3 };         // instances take a level of detail
    inline constexpr core::u32 kGeometryCullOcclusionBit{ 1u << 4 };
    inline constexpr core::u32 kGeometryCullHistoryBit{ 1u << 5 };     // seed from last frame's visibility
    inline constexpr core::u32 kGeometryCullOpaqueOnlyBit{ 1u << 6 };  // light views: blend casts no shadow
    inline constexpr core::u32 kGeometryCullStaticActorsBit{ 1u << 7 };// camera views: only actors marked Static ( baked probe captures )
    inline constexpr core::u32 kGeometryCullVirtualBit{ 1u << 8 };     // leaves out what the view draws as clusters
    inline constexpr core::u32 kGeometryCullPlantsBit{ 1u << 9 };      // draws what sways in the wind as clusters, too
    inline constexpr core::u32 kGeometryCullCardsBit{ 1u << 10 };      // draws far models as cards
    inline constexpr core::u32 kGeometryCullStillBit{ 1u << 11 };      // light views: only what stands still, for maps that are kept
    inline constexpr core::u32 kGeometryCullMovingBit{ 1u << 12 };     // light views: only the rest
    inline constexpr core::u32 kGeometryCullLevelShift{ 16 };          // from here on: the level of mShadowPages

    /** One culling view. Light views use the same record, one per batch entry. */
    struct alignas( 16 ) GeometryCullView {
        eastl::array<core::float4, 7> mPlanes{}; /**< inward planes; [6] is the optional clip plane */
        core::float4x4 mViewProjection{ 1.0f };

        core::u32 mFlags{};

        // Levels of detail, with kGeometryCullLodBit.
        core::u32 mWidth{};                     /**< pixels or texels across the view */
        core::u32 mHeight{};
        core::f32 mLodError{};                  /**< the largest error allowed, in those pixels */

        core::u64 mHiZFrame{};                  /**< GeometryHiZFrame, 0 without occlusion */
        core::u64 mShadowPages{};               /**< ShadowPagesFrame, for a level of the sun's virtual shadow map */
        core::u64 mHistory{};                   /**< a camera's: a u32 per slot, in which frame it was last visible and its level of detail then */
        core::u32 mLeftOutObject{};             /**< light views: the actor that casts no shadow, a lamp's own; 0 for none */
        core::u32 mForcedLevel{};               /**< with kGeometryCullLodBit: one more than the level of detail that all take; 0 lets them choose */
    };

    /** Up to kGeometryPartitionSize instances that stand near each other, so that a view can leave out all of them at once. */
    struct alignas( 16 ) GeometryInstancePartition {
        core::float3 mCenter{};
        core::u32 mCount{};
        core::float3 mExtent{};
        core::u32 mFlags{};
    };
    inline constexpr core::u32 kGeometryPartitionSize{ 64 };
    inline constexpr core::u32 kGeometryPartitionUnboundedBit{ 1u << 0 };// some instance's bounds don't hold every pose
    inline constexpr core::usize kGeometryPartitionHeaderBytes{ 16 };    // of a view's list of partitions: indirect arguments, then how many

    /** The depth pyramid for occlusion tests. */
    struct alignas( 16 ) GeometryHiZFrame {
        core::float4x4 mViewProjection{ 1.0f };
        core::uint2 mDimensions{};
        core::u32 mLevelCount{};
        core::u32 mEnabled{};
        core::u32 mPyramid{};/**< its descriptor, a mip per level */
        core::u32 mPadding[3]{};
    };

    /** A mesh-shader job: one visible instance and its first meshlet. */
    struct GeometryMeshletJob {
        core::u32 mInstance{}; /**< a draw entry: slot and level of detail */
        core::u32 mFirstMeshlet{};
    };

    /** Head of a class region of meshlet jobs: task dispatch arguments, then culling inputs. */
    struct GeometryJobHeader {
        // Dispatch arguments.
        core::u32 mGroupsX{};
        core::u32 mGroupsY{};
        core::u32 mGroupsZ{};

        core::u32 mJobCount{};
        core::u64 mCullView{};
        core::u32 mFlags{};

        core::u32 mPadding{};
    };
    inline constexpr core::u32 kGeometryJobHiZBit{ 1u << 0 };

    inline constexpr auto GetGeometryJobRegionBytes( core::u32 capacity ) -> core::usize {
        return sizeof( GeometryJobHeader ) + core::usize{ capacity } * sizeof( GeometryMeshletJob );
    }

    /** Meshlets per task-shader group (and per job when task shaders cull). */
    inline constexpr core::u32 kGeometryTaskMeshlets{ 32 };
    inline constexpr core::u32 kGeometryMaxDispatchGroups{ 65'535 };

    /**
     * Visibility-buffer identity: x = instance slot; y = index-buffer triangle, or with
     * the high bit set ( meshlet << 7 ) | meshlet-local triangle from the mesh-shader path.
     */
    inline constexpr core::u32 kGeometryVisibilityMeshletBit{ 1u << 31 };
    inline constexpr core::u32 kGeometryVisibilityTriangleBits{ 7 };
}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_CORE_GEOMETRY_TYPES_HH
