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
// The world's strand hair on the GPU, simulated once a frame in the world's own
// graph ( WorldRenderGraph ) and read by every view: raster strands ( HairModule ) and traced
// DOTS strips ( RayTracingModule, RaySurfaceKind::eHair ).
//
// Per frame:
//   1. Upload: groom records ( pose, optics, simulation ), skinned root frames, and after a
//      layout change the rest pose, strand records and guide list.
//   2. HairSimulate_Comp: one thread per guide strand; Verlet integration under gravity and
//      wind drag, then global-shape, local-shape, follow-the-leader length ( Mueller et al.
//      2012 ) and sphere collision constraints.
//   3. HairFollow_Comp: every other strand takes its guide's displacement from the pose.
//   4. HairLook_Comp: each point's color and roughness, when its material changed.
//   5. HairDensity_Comp: each groom's projected strand area splatted into a grid, which the
//      raster shading marches toward the light for self-shadowing.
// =================================================

#ifndef MIKOTO_RENDERER_HAIR_HAIR_WORLD_HH
#define MIKOTO_RENDERER_HAIR_HAIR_WORLD_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Assets/AssetMaterial.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/Groom.hh>
#include <Assets/GroomCards.hh>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/FrameGraphTypes.hh>
#include <Renderer/Core/MaterialGraphPayload.hh>
#include <Renderer/Core/MeshMaterialInfo.hh>
#include <Renderer/Hair/HairTypes.hh>

namespace mikoto::asset {
    class MeshNode;
}// namespace mikoto::asset

namespace mikoto::scene {
    class World;
    struct GroomAppearance;
}// namespace mikoto::scene

namespace mikoto::renderer {
    class FrameGraph;
    class FGResourcePreparationContext;
    class TransferContext;

    /** The simulation's buffers. */
    enum class HairStorage : core::u32 {
        eRest,     /**< float4 per point: groom-space position, radius */
        ePositions, /**< float4 per point: world position ( relative to the origin ), radius */
        ePrevious, /**< float4 per point: last step's position ( guides only ) */
        eStrands,  /**< HairStrandRecord per strand */
        eGuides,   /**< u32 per guide: its global strand index */
        eGrooms,   /**< HairGroomRecord per groom */
        eFrames,   /**< float4x4 per skinned guide root */
        eDensity,  /**< per groom kHairDensityWords u32: its measured box, then its density cells */
        ePreviousFrame, /**< float4 per point: where it was when the last frame ended */
        eLooks,    /**< uint2 per point: color and roughness ( HairLook in base/Hair_Types.slang ) */
        eMaterials, /**< the grooms' materials and their graphs */
        eCards,    /**< HairCardRecord per card */
        eCardRest, /**< two float4 per point of a card: groom-space position and half width, the way across */
        eCardPositions, /**< float4 per point: world position, half width */
        eCardSides, /**< float4 per point: the way across, in the world */
        eCardLooks, /**< uint2 per point */
        eCount
    };

    inline constexpr core::u32 kHairStorageCount{ static_cast<core::u32>( HairStorage::eCount ) };
    inline constexpr eastl::array<core::cstr, kHairStorageCount> kHairStorageNames{ "Hair_Rest", "Hair_Positions", "Hair_Previous", "Hair_Strands",
        "Hair_Guides", "Hair_Grooms", "Hair_Frames", "Hair_Density", "Hair_PreviousFrame", "Hair_Looks", "Hair_Materials",
        "Hair_Cards", "Hair_CardRest", "Hair_CardPositions", "Hair_CardSides", "Hair_CardLooks" };

    /** A groom's fibre optics, from its appearance. */
    struct HairOptics {
        core::float3 mAbsorption{}; /**< sigma_a per unit fibre radius */
        core::float3 mColor{};     /**< raster single-pass colour exp( -4 sigma_a ) */
        core::float4 mTrace{};     /**< eta, beta_m, beta_n, cuticle tilt ( radians ): the traced material's optics */
    };

    /** sigma_a from melanin ( d'Eon et al. 2011 ) or from a target colour ( Chiang et al. 2016 ),
     * as PBRT v4's HairBxDF::SigmaAFromConcentration and SigmaAFromReflectance.
     */
    MKT_NODISCARD auto ComputeHairOptics( const scene::GroomAppearance &appearance ) -> HairOptics;

    /** The simulation's buffers and pipelines in the world's frame graph. */
    struct HairWorldInfo {
        eastl::array<FGBufferHandle, kHairStorageCount> mBuffers{};
        FGPipelineHandle mSimulatePipeline{};
        FGPipelineHandle mFollowPipeline{};
        FGPipelineHandle mDensityPipeline{};
        FGPipelineHandle mLookPipeline{};
        FGPipelineHandle mCardPipeline{};
        FGSamplerHandle mSampler{};

        MKT_NODISCARD auto Get( HairStorage storage ) const -> FGBufferHandle {
            return mBuffers[static_cast<core::u32>( storage )];
        }
    };

    /** A world's hair on the graphics card, simulated once a frame before any view draws it. */
    class HairWorld {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Hair" };

        /** One groom of the world this frame, in record order. */
        struct Groom {
            entt::entity mEntity{ entt::null };
            asset::GroomHandle mSource{};

            // Its ranges in the shared buffers.
            core::u32 mFirstStrand{};
            core::u32 mStrandCount{};
            core::u32 mPointsPerStrand{};
            core::u32 mFirstPoint{};
            core::u32 mGuideCount{};
            core::u32 mFirstFrame{};       /**< its skinned root frames, if any */
            core::u32 mFrameCount{};
            core::u32 mFirstCapsule{};     /**< its body capsules, if skinned */
            core::u32 mCapsuleCount{};

            core::f32 mRootRadius{};       /**< groom space, the widest root */
            core::f32 mWorldRootRadius{};  /**< the same in world units */
            core::f32 mReach{};            /**< groom space, the farthest point from its root */

            core::float3 mMinimum{};       /**< world box of every reachable point */
            core::float3 mMaximum{};

            // Level of detail.
            core::f32 mStrandPixels{};     /**< LOD: projected width below which strands are dropped, 0 for no LOD */
            core::f32 mMinimumFraction{ 1.0f };

            // Cards, once there are any.
            asset::GroomCardsHandle mCards{};
            core::u32 mFirstCard{};
            core::u32 mFirstCardPoint{};
            core::f32 mCardScreenSize{};   /**< the height on screen below which they take over, as a share of it */
            core::f32 mHeight{};           /**< the groom's longest side in the world, without its reach */

            // For ray tracing.
            core::float4 mTraceMaterial{}; /**< eta, beta_m, beta_n, alpha for the traced material */
            core::float3 mAbsorption{};    /**< sigma_a */
            core::float3 mColor{};         /**< the raster colour, exp( -4 sigma_a ) */

            bool mHasMaterial{};           /**< its points have looks of their own ( HairStorage::eLooks ) */
            core::u32 mLookRevision{};     /**< grows whenever its points are worked out again */
            bool mIsReset{};               /**< it started anew this frame: it has no motion */
            bool mMoving{ true };          /**< its strands may have moved this frame ( traced strips are rewritten ) */
        };

        explicit HairWorld( const scene::World *world );

        auto RegisterWorldGraph( FrameGraph &graph ) -> void;
        auto Prepare( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;

        /** Restarts every groom from its pose: after a world reset or an origin shift. */
        auto Invalidate() -> void;

        MKT_NODISCARD auto GetPointCount() const -> core::u32;
        MKT_NODISCARD auto GetGuideCount() const -> core::u32;
        MKT_NODISCARD auto GetStrandCount() const -> core::u32;
        MKT_NODISCARD auto GetGrooms() const -> const eastl::vector<Groom> &;
        MKT_NODISCARD auto FindGroom( core::u32 entity ) const -> const Groom *;
        MKT_NODISCARD auto GetStorage( HairStorage storage ) const -> const eastl::shared_ptr<FGSharedBufferStorage> &;

    private:
        // [Internal types]

        // A skinned guide root: the four strongest joints of the nearest skinned vertex.
        struct RootBinding {
            core::uint4 mJoints{};
            core::float4 mWeights{};
        };

        struct Layout {
            entt::entity mEntity{ entt::null };
            asset::GroomHandle mSource{};
            bool mSkinned{};
        };

        // The material of a groom, by its record's index.
        struct Material {
            filesystem::Path mPath{};
            asset::AssetHandle<asset::Material> mAsset{};
            material::SurfaceMaterialHandle mSource{};
        };

        // A body capsule in the mesh's rest space, carried by one skinning joint.
        struct Capsule {
            core::u32 mJoint{};// palette index
            core::float3 mA{};
            core::float3 mB{};
            core::f32 mRadius{};
        };

    private:
        // [Internal usage]
        auto BuildLayout( const eastl::vector<Layout> &layout, eastl::span<const asset::MeshNode *const> meshes ) -> void;

        /** Binds the roots of frames [ firstFrame, end ) to the mesh's nearest skinned vertices. */
        auto BindRoots( core::u32 firstFrame, const asset::MeshNode &mesh ) -> void;

        /** Fits a capsule to the skin each joint carries and keeps those the groom can reach. */
        auto BuildCapsules( Groom &groom, const asset::MeshNode &mesh ) -> void;

        /** Gathers the grooms' cards after any of them changed. */
        auto BuildCards() -> void;

        /** The material a groom names, once it is loaded; nothing for any other kind. */
        auto FollowMaterial( core::u32 groom, const filesystem::Path &path ) -> const material::SurfaceMaterial *;
        /** Uploads the materials, and finds the grooms whose points need another look. */
        auto UploadMaterials( TransferContext &context, const HairWorldInfo &info ) -> void;

    private:
        const scene::World *mWorld{};
        eastl::array<eastl::shared_ptr<FGSharedBufferStorage>, kHairStorageCount> mStorages{};

        // Layout, rebuilt when the set of grooms changes.
        eastl::vector<Layout> mLayout{};
        eastl::vector<Groom> mGrooms{};

        // Rest pose of the strands.
        eastl::vector<core::float4> mRest{};
        eastl::vector<HairStrandRecord> mStrands{};
        eastl::vector<core::u32> mGuides{};

        // Cards of all grooms.
        eastl::vector<HairCardRecord> mCards{};
        eastl::vector<core::float4> mCardRest{};
        bool mUploadCards{};

        // Skinned grooms.
        eastl::vector<RootBinding> mBindings{};      // per skinned frame
        eastl::vector<core::float3> mBindingRoots{}; // per skinned frame: its guide's root, groom space
        eastl::vector<Capsule> mCapsules{};          // per skinned groom: its body capsules

        // Where the grooms were a step ago.
        eastl::vector<core::float3> mPreviousTranslations{};
        eastl::vector<core::float4x4> mPreviousTransforms{};
        eastl::vector<core::u32> mSettleFrames{};// per groom: frames left until its strands come to rest
        core::f64 mPreviousSimulationTime{};

        // This frame.
        eastl::vector<HairGroomRecord> mRecords{};
        eastl::vector<core::float4x4> mFrames{};

        // What the strands look like.
        eastl::vector<Material> mMaterials{};
        eastl::vector<MeshMaterialInfo> mMaterialRows{};
        eastl::vector<MeshMaterialInfo> mUploadedRows{};
        MaterialGraphPayload mGraphPayload{};
        eastl::vector<core::u64> mLookInputs{}; // per groom: what its points were worked out from
        eastl::vector<bool> mIsLookDirty{};

        core::u32 mDensityGrooms{};
        core::f32 mPreviousStep{};

        core::double3 mOrigin{};
        bool mUploadLayout{};
        bool mReset{ true };
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_HAIR_HAIR_WORLD_HH
