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

#ifndef MIKOTO_GRAPHICS_INDIRECT_LIGHTING_MODULE_HH
#define MIKOTO_GRAPHICS_INDIRECT_LIGHTING_MODULE_HH

#include <glm/vec3.hpp>

#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Graphics/Modules/Lighting/ProbeVolumes.hh>

#include <Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class AmbientLightModule;
    class TemporalModule;
    struct ViewFrame;

    // =================================================
    // Light of the sky
    // =================================================

    // Mirrored by base/AmbientLight.slang.
    inline constexpr core::u32 kAmbientCascadeCount{ 4 };
    inline constexpr core::u32 kAmbientCells{ 32 };
    /** Three for the colors, one for how much of a cell is outside of walls. */
    inline constexpr core::u32 kAmbientTextureCount{ 4 };

    /** One box of the live volume. */
    struct AmbientCascade {
        glm::ivec3 mOrigin{}; /**< its first cell, counted from the world's origin */
        core::f32 mCellSize{};
        glm::ivec3 mPreviousOrigin{};
        core::u32 mIsFilled{};

        core::uint4 mTextures{};
        core::uint4 mImages{};
    };

    /** A box of baked light. */
    struct ProbeVolumeRecord {
        ProbeVolumeShape mShape{};
        core::uint4 mColors{}; /**< textures: red, green, blue, the sky's share */
        core::u32 mValidity{};
        core::u32 mIndex{};
        core::uint2 mPadding{};
    };

    /** A place that the sky reaches less than the open. */
    struct SkyShelter {
        eastl::array<core::float4, 3> mToLocal{}; /**< rows, from the world to a box or ball whose sides are one away from its middle */

        core::float3 mHalfExtents{ 1.0f }; /**< meters */
        core::f32 mFade{};                 /**< meters over which it begins */
        core::f32 mReach{};                /**< meters it reaches past its sides */
        core::f32 mVisibility{ 1.0f };     /**< the part of the sky's light that comes in */
        core::u32 mIsBall{};
        core::u32 mPadding{};
    };

    /** The light around every point of a view, as shaders read it. */
    struct AmbientLightFrame {
        eastl::array<AmbientCascade, kAmbientCascadeCount> mCascades{};

        core::u64 mProbeVolumes{};
        core::u32 mProbeVolumeCount{};
        core::u32 mCascadeCount{};

        core::u32 mSampler{};
        core::u32 mAtlasSampler{};
        core::u32 mUpdatedCascade{};
        core::u32 mFrameIndex{};

        core::u64 mShelters{};
        core::u32 mShelterCount{};
        core::u32 mPadding{};
    };

    /** The volume's place in the graph. */
    struct AmbientLightInfo {
        AmbientLightModule *mModule{};

        FGBufferHandle mFrame{};  /**< AmbientLightFrame; CameraData::mAmbientLight points at it */
        FGBufferHandle mVolumes{}; /**< ProbeVolumeRecord per volume */
        FGBufferHandle mShelters{}; /**< SkyShelter per room */

        /** By cascade, then kAmbientTextureCount each. Invalid without a live volume. */
        eastl::array<FGTextureHandle, kAmbientCascadeCount * kAmbientTextureCount> mTextures{};
    };

    /** Declares that a task shades with the light around its points: it then runs after the volume's update. */
    auto ReadAmbientLight( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /**
     * The light that reaches a point from all around it, for whatever finds none by itself: glass, particles,
     * hair, water, fog, and with fast quality every surface. Boxes of cells around the camera are filled by
     * rays ( RayTracingModule::RegisterAmbientVolumePass ); baked probe volumes answer beyond them, or alone
     * where nothing traces rays. base/AmbientLight.slang reads both.
     */
    class AmbientLightModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Indirect light" };

        auto Prepare( const scene::World *world, const scene::Camera *camera ) -> void;

        /**
         * The textures and this frame's record. Before the camera, which hands the record to shading.
         * @param isLive whether rays fill the boxes around the camera.
         */
        auto RegisterResources( FrameGraph &graph, bool isLive ) -> void;

        /** The rays of this frame's box are recorded. */
        auto FinishUpdate() -> void;

        /** Whether this frame has a box to fill. */
        MKT_NODISCARD auto HasUpdate() const -> bool;

    private:
        auto Upload( TransferContext &context, const AmbientLightInfo &info ) -> void;
        auto UploadShelters( TransferContext &context, const AmbientLightInfo &info ) -> void;
        auto UploadProbeVolumes( TransferContext &context, const AmbientLightInfo &info ) -> void;
        auto MoveCascade( core::float3 eye ) -> void;

    private:
        const scene::World *mWorld{};
        const scene::Camera *mCamera{};

        bool mIsLive{};
        AmbientLightFrame mFrame{};
        const scene::World *mFilledWorld{};
        bool mIsUpdateMissing{}; /**< a box has moved, and its rays are not recorded yet */

        FGSamplerHandle mSampler{};
        FGSamplerHandle mAtlasSampler{};
    };

    // =================================================
    // Reflection probes
    // =================================================

    // ReflectionProbeRecord::mFlags. Mirrored by base/ReflectionProbe_Helpers.slang.
    inline constexpr core::u32 kReflectionProbeSphereBit{ 1u << 0 };
    inline constexpr core::u32 kReflectionProbeBoxProjectionBit{ 1u << 1 };

    /**
     * The most probes a view shades with: those beyond are left out, lowest priority first. A
     * cluster keeps a bit for each ( base/ReflectionProbe_Helpers.slang ).
     */
    inline constexpr core::u32 kMaxReflectionProbes{ 64 };

    /** What the probes' debug overlay replaces the image with ( ReflectionProbeDebug_Frag ). */
    enum class ReflectionProbeDebugView : core::u32 {
        eNone,
        eReflections,
        eCoverage,
    };

    /** The float4s lead: glm's float4 aligns to 4 bytes, std430 to 16, so they sit where both agree. */
    struct alignas( 16 ) ReflectionProbeRecord {
        // Box or sphere the probe acts in.
        core::float4 mInfluenceRows[3]{}; /**< world to the influence frame: rotation rows, w the translation */
        core::float4 mInfluenceExtents{}; /**< half extents in metres; w the sphere radius */

        // Box its reflections are corrected to.
        core::float4 mProxyRows[3]{};
        core::float4 mProxyExtents{};

        core::float4 mCapture{};         /**< the capture position; w the intensity */

        core::u32 mCube{};               /**< bindless index of the prefiltered cube */
        core::u32 mMipCount{};
        core::u32 mFlags{};

        core::f32 mBlendDistance{};
    };

    /** A view's probes as shaders read them. */
    struct alignas( 16 ) ReflectionProbeFrame {
        core::uint4 mGrid{}; /**< the view's clusters across, down and in depth, and all of them; 0 without a grid */

        // Buffer addresses.
        core::u64 mRecords{};
        core::u64 mClusters{};

        core::u32 mCount{};
        core::u32 mPadding[3]{};
    };

    /** The probes' buffers in the graph. */
    struct ReflectionProbeModuleInfo {
        FGBufferHandle mFrame{};  /**< ReflectionProbeFrame; CameraData::mReflectionProbes points at it */
        FGBufferHandle mRecords{}; /**< ReflectionProbeRecord per probe, in priority order */
        FGBufferHandle mClusters{}; /**< a mask of kMaxReflectionProbes bits per view cluster */
    };

    /** Declares that a task reads the reflection probes: it then runs after their upload. */
    auto ReadReflectionProbes( FGTask &task, const FrameGraph &graph ) -> FGTask &;

    /**
     * A view's reflection probes: each captured probe of the world ( ReflectionProbeWorld ) becomes a
     * record with its influence and proxy frames, sorted by priority, then by volume, smaller first.
     * Shading applies them through base/ReflectionProbe_Helpers.slang.
     */
    class ReflectionProbeModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Reflection probes" };

        explicit ReflectionProbeModule( rhi::RenderResolution resolution );

        auto Prepare( const ViewFrame &frame ) -> void;

        /** The records' buffers and their upload. Before the camera, which hands the frame to shading. */
        auto RegisterResources( FrameGraph &graph ) -> void;

        /** Which probes each view cluster touches. After the clusters are built. */
        auto RegisterCulling( FrameGraph &graph ) -> void;

        /** The debug overlay, over the presented image. */
        auto RegisterDebugOverlay( FrameGraph &graph ) -> void;

    private:
        // [Internal types]
        struct MirrorBall {
            core::float3 mCenter{};
            core::u32 mCube{};// bindless index
        };

        struct Gathered {
            ReflectionProbeRecord mRecord{};
            core::i32 mPriority{};
            core::f32 mVolume{};
        };

    private:
        // [Internal usage]
        auto Gather( TransferContext &ctx ) -> void;

    private:
        rhi::RenderResolution mResolution{};
        const scene::World *mScene{};

        // The debug overlay.
        ReflectionProbeDebugView mDebugView{};
        core::u64 mBallProbe{};
        eastl::optional<MirrorBall> mBall{};

        eastl::vector<Gathered> mGathered{};
        eastl::vector<ReflectionProbeRecord> mRecords{};
    };

    // =================================================
    // Light from the picture itself
    // =================================================

    /** How reflections are found in the picture itself. */
    struct ScreenSpaceReflectionSettings {
        bool mEnabled{};
        bool mHalfResolution{ true };

        core::u32 mMaxSteps{ 96 };
        core::u32 mSpatialSamples{ 8 };

        core::f32 mMaxDistance{ 80.0f }; /**< Metres along the reflected ray. */
        core::f32 mThickness{ 0.15f }; /**< View-space acceptance band, in metres. */
        core::f32 mMaxRoughness{ 0.85f };
        core::f32 mHistoryWeight{ 0.9f };
        core::f32 mSamplingBias{ 0.3f };
        core::f32 mIntensity{ 1.0f };

        auto operator==( const ScreenSpaceReflectionSettings& other ) const -> bool = default;
    };

    /** What reflections need to know about surfaces, in the graph. */
    struct IndirectLightingModuleInfo {
        /**
         * PBR writes its actual integrated specular response and environment lobe.
         * Composition replaces that lobe only where the screen-space hit is valid.
         */
        FGTextureHandle mSurfaceResponse{};
        FGTextureHandle mEnvironmentSpecular{};
        FGTextureHandle mRasterSurfaceResponse{};
        FGTextureHandle mRasterEnvironmentSpecular{};
    };

    /** Owns stochastic reflection tracing, spatial reconstruction and per-view temporal history. */
    class IndirectLightingModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Reflections" };

        explicit IndirectLightingModule( rhi::RenderResolution resolution );

        auto SetSettings( const ScreenSpaceReflectionSettings& settings ) -> void;

        /** Allocates the auxiliary PBR targets before opaque shading is registered. */
        auto RegisterSurfaceTargets( FrameGraph& graph, rhi::Multisampling samples ) -> void;

        /** Registers the HDR reflection chain after the final opaque/MSAA scene resolve. */
        auto RegisterPasses( FrameGraph& graph, rhi::Multisampling samples ) -> void;

        /** Selects this view's scene and invalidates history on cuts, lens changes or RT replacement. */
        auto Prepare( const ViewFrame &frame, const TemporalModule &temporal ) -> void;

        auto ResetHistory() -> void;

    private:
        const scene::Camera* mCamera{};
        const scene::World* mHistoryScene{};
        const scene::Camera* mHistoryCamera{};

        ScreenSpaceReflectionSettings mSettings{};
        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };

        core::float4x4 mFilmShift{ 1.0f };
        core::float4x4 mPreviousViewProjection{ 1.0f };
        core::float4x4 mPreviousView{ 1.0f };
        core::float4x4 mPreviousProjection{ 1.0f };
        core::float3 mPreviousCameraPosition{};

        core::u32 mFrameIndex{};
        bool mCanRenderReflections{};
        bool mReflectionHistoryValid{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_INDIRECT_LIGHTING_MODULE_HH
