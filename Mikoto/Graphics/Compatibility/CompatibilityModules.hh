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

#ifndef MIKOTO_GRAPHICS_COMPATIBILITY_MODULES_HH
#define MIKOTO_GRAPHICS_COMPATIBILITY_MODULES_HH

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Types.hh>

#include <FrameGraph/FGDescriptions.hh>
#include <FrameGraph/FGTypes.hh>

#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>
#include <Graphics/Modules/Gui/GameUiBinder.hh>
#include <Graphics/Modules/Gui/SceneTexts.hh>
#include <Graphics/Modules/Gui/WorldPainter.hh>
#include <Graphics/Modules/Lighting/ProbeVolumes.hh>
#include <Graphics/Modules/PostProcessing/EffectSettings.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Material/PostProcessMaterial.hh>

#include <Rhi/Pipeline.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::material {
    class SkyboxMaterial;
}// namespace mikoto::material

namespace mikoto::graphics {

    struct CompatibilityFrameConstants;
    struct CompatibilityTargets;
    class FGTask;
    class FrameGraph;
    class RasterContext;
    class ShaderContext;
    enum class CompatibilityAtmosphereStage : core::u32;

    // =================================================
    // The atmosphere
    // =================================================

    /** The atmosphere's sky, drawn as a panorama only when the air or the sun changes
     * ( on-wake passes ). The haze between the camera and the scene is left out.
     */
    class CompatibilityAtmosphereModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Atmosphere" };

        static constexpr eastl::string_view kTransmittancePass{ "Compatibility.AtmosphereTransmittance" };
        static constexpr eastl::string_view kScatteringPass{ "Compatibility.AtmosphereScattering" };
        static constexpr eastl::string_view kSkyPass{ "Compatibility.AtmosphereSky" };

        /** Creates the lookup tables and the panorama; the graph must hold the fallback texture. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Reads the world's atmosphere and sun and wakes the passes whose inputs changed. */
        auto Prepare( FrameGraph &graph, const scene::World *world ) -> void;

        MKT_NODISCARD auto IsEnabled() const -> bool { return mEnabled; }

        /** Counts the panorama's changes; zero without an atmosphere. */
        MKT_NODISCARD auto GetRevision() const -> core::u64 { return mEnabled ? mRevision : 0; }

        /** The directional light whose rays cross the air ( World::FindSunLight ). */
        MKT_NODISCARD auto GetSunLight() const -> const eastl::optional<core::u32> & { return mSunLight; }
        /** The part of that light that reaches the ground, per channel. */
        MKT_NODISCARD auto GetSunTransmittance() const -> const core::float3 & { return mSunTransmittance; }

        /** Direction toward the sun, angular radius in radians. */
        MKT_NODISCARD auto GetSun() const -> const core::float4 & { return mData.mSunDirection; }
        /** Radiance of the sun's disk seen from the ground. */
        MKT_NODISCARD auto GetSunRadiance() const -> core::float3;

    private:
        // [Internal usage]
        auto RegisterPass( FrameGraph &graph, const CompatibilityTargets &targets, eastl::string_view name, FGTextureHandle output,
            CompatibilityAtmosphereStage stage ) -> void;

    private:
        AtmosphereSettings mSettings{};
        AtmosphereData mData{};
        eastl::optional<core::u32> mSunLight{};
        core::float3 mSunTransmittance{ 1.0f };

        core::u64 mRevision{};
        bool mEnabled{};
        bool mReady{};// The graph's tables hold mSettings and mData.

        FGPipelineHandle mPipeline{};
    };

    // =================================================
    // Light of the sky
    // =================================================

    /** The sky this frame: the atmosphere, or a panorama or six faces read straight from the skybox material. */
    struct CompatibilityEnvironment {
        static constexpr core::usize kSourceCount{ 7 }; /**< Panorama, then the six faces. */

        eastl::array<rhi::TextureHandle, kSourceCount> mSources{};
        core::float4 mParameters{}; /**< Strength, sky blur, last source mip, source kind ( CompatibilityFrame.slang ). */
        bool mHasSky{};
        bool mIsAtmosphere{}; /**< The panorama is the atmosphere's. */
        bool mLit{}; /**< The filtered lighting atlas holds this sky. */
    };

    /** The sky, its image-based lighting atlas and the BRDF table. The atlas is baked
     * only when the sky changes ( an on-wake pass ).
     */
    class CompatibilityEnvironmentModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Sky light" };

        static constexpr eastl::string_view kBakePass{ "Compatibility.EnvironmentBake" };

        /** Creates the environment targets in the graph and registers the bake passes. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Resolves this frame's sky and wakes the bake when it changed. The world's atmosphere, when it
         * lights the scene, goes before @p skybox.
         */
        auto Prepare( FrameGraph &graph, const scene::World *world, const material::SkyboxMaterial *skybox, core::f32 strength, core::f32 blur ) -> void;

        auto BindSources( ShaderContext &context, const CompatibilityTargets &targets ) const -> void;
        auto BindLighting( ShaderContext &context, const CompatibilityTargets &targets ) const -> void;

        MKT_NODISCARD auto GetAtmosphere() const -> const CompatibilityAtmosphereModule & { return mAtmosphere; }

        /** Draws the sky behind the scene, inside the scene pass. */
        auto DrawSkybox( RasterContext &context, const CompatibilityTargets &targets, const CompatibilityFrameConstants &frame ) const -> void;

        MKT_NODISCARD auto GetEnvironment() const -> const CompatibilityEnvironment & { return mEnvironment; }

        /** The baked light the camera stands in, or nearest to it: one volume is all these pipelines have room for. */
        auto PrepareProbes( const scene::World *world, const core::float3 &eye, bool isEnabled ) -> void;
        MKT_NODISCARD auto GetProbes() const -> const ProbeVolumeShape & { return mProbes.mShape; }

        /** Fixed slots of the sky sources ( CompatibilityEnvironment.slang ) and of the lighting atlas and BRDF table. */
        static auto AddSourceBindings( FGPipelineDescription &pipeline ) -> void;
        static auto AddLightingBindings( FGPipelineDescription &pipeline ) -> void;

        /** Declares the graph textures the bindings below may read. */
        static auto DeclareReads( FGTask &task, const CompatibilityTargets &targets ) -> void;

    private:
        CompatibilityEnvironment mEnvironment{};
        CompatibilityAtmosphereModule mAtmosphere{};
        eastl::array<rhi::TextureHandle, CompatibilityEnvironment::kSourceCount> mBakedSources{};
        core::u64 mBakedAtmosphere{};// CompatibilityAtmosphereModule::GetRevision

        PlacedProbeVolume mProbes{};
        rhi::TextureHandle mNoProbes{}; // stands in where there is no volume
        bool mBaked{};

        FGPipelineHandle mSkyboxPipeline{};
        FGPipelineHandle mBakePipeline{};
        FGPipelineHandle mBrdfPipeline{};
    };

    // =================================================
    // Bloom
    // =================================================

    /** The light around bright things: the forward renderer's pyramid, down and up again, in fragment shaders. */
    class CompatibilityBloomModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Bloom" };

        /** Adds the passes between the scene and tone mapping, and names their result in the targets. */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        /** Wakes the passes, if these settings spread any light. */
        auto Prepare( FrameGraph &graph, const BloomSettings &settings, core::f32 exposure ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kLevels{ 7 };

        // [Internal types]
        struct Level {
            rhi::Extent2D mSize{};
            FGTextureHandle mImage{};
            FGTextureHandle mResult{}; // with the light of the smaller levels; the smallest is its own
        };

    private:
        eastl::fixed_vector<Level, kLevels> mLevels{};
        eastl::fixed_vector<eastl::string, 2 * kLevels> mPasses{};
        FGPipelineHandle mDownPipeline{};
        FGPipelineHandle mUpPipeline{};

        BloomSettings mSettings{};
        core::f32 mExposure{ 1.0f };
    };

    // =================================================
    // The finished picture
    // =================================================

    /** Tone mapping into the display format, then optional anti-aliasing ( SMAA ) and chromatic aberration. */
    class CompatibilityPostProcessModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Post processing" };

        /** What the compatibility renderer does to the finished picture. */
        struct Settings {
            rhi::Color mClearColor{}; /**< Shown where the scene left alpha zero. */

            // Tone mapping.
            core::f32 mExposure{ 1.0f };
            core::i32 mToneMapper{};

            // Bloom.
            core::f32 mBloomStrength{};
            core::f32 mBloomRemainder{ 1.0f };

            // Chromatic aberration.
            core::f32 mAberrationIntensity{};
            core::f32 mAberrationStartOffset{};
        };

        /** Creates the display targets and registers the passes; SMAA and chromatic aberration only
         * when the targets say they are enabled.
         */
        auto Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

        auto SetSettings( const Settings &settings ) -> void { mSettings = settings; }

        /** The image the editor overlays draw over: the last post effect's output. */
        MKT_NODISCARD static auto GetDisplay( const CompatibilityTargets &targets ) -> FGTextureHandle;

    private:
        // [Internal usage]
        auto RegisterSmaa( FrameGraph &graph, CompatibilityTargets &targets ) -> void;
        auto RegisterAberration( FrameGraph &graph, CompatibilityTargets &targets ) -> void;

    private:
        Settings mSettings{};
        FGPipelineHandle mToneMapPipeline{};
        FGPipelineHandle mSmaaEdgePipeline{};
        FGPipelineHandle mSmaaWeightPipeline{};
        FGPipelineHandle mSmaaBlendPipeline{};
        FGPipelineHandle mAberrationPipeline{};
    };

    // =================================================
    // Shaders of the project
    // =================================================

    /** The draws and screen effects of a project's shaders. What computes needs the forward renderer. */
    class CompatibilityUserShaderModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Project shaders" };

        /** The upload; before the scene. */
        auto Register( FrameGraph &graph ) -> void;

        /** The effects of a stage, on its picture. */
        auto RegisterEffects( FrameGraph &graph, const CompatibilityTargets &targets, material::PostProcessStage stage, FGTextureHandle color, rhi::Format format ) -> void;

        /** What DrawScene reads, for the scene pass. */
        auto DeclareReads( FGTask &task ) const -> void;

        /** Gathers the frame's work. */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, core::uint2 size, core::f32 exposure ) -> void;

        /** What scripts draw, over the scene's meshes and against their depth. */
        auto DrawScene( RasterContext &context, const CompatibilityTargets &targets ) const -> void;

    private:
        // [Internal types]
        struct Item {
            rhi::PipelineHandle mPipeline{};
            UserSlotCall mCall{};
            eastl::array<rhi::TextureHandle, kUserTextureSlots> mImages{};
            core::u32 mVertexCount{};
            core::u32 mInstanceCount{ 1 };
        };

        // A buffer that is among this frame's words.
        struct PlacedBuffer {
            const UserBuffer *mBuffer{};
            core::u32 mFirst{};
        };

        struct Stage {
            eastl::vector<Item> mEffects{};
            FGTextureHandle mOther{}; // effects draw from one picture into the other, back and forth
            FGPipelineHandle mCopyPipeline{};
            rhi::Format mFormat{};
        };

    private:
        // [Internal usage]
        auto GatherDraws( const UserShaderWorld &world, const scene::Camera &camera ) -> void;
        auto GatherEffects( const scene::World &world, const scene::Camera &camera, material::PostProcessStage stage ) -> void;

        // Puts the parameters and the buffers they name among the words, and the images into slots from a first one on. False when there are
        // more than slots.
        MKT_NODISCARD auto Place( const UserCallMemory &memory, const UserCallParameters &parameters, core::u32 firstTexture, Item &item ) -> bool;
        MKT_NODISCARD auto PlaceBuffer( const UserBuffer &buffer ) -> core::u32;
        MKT_NODISCARD auto PlaceBytes( eastl::span<const core::ubyte> bytes ) -> core::u32;

        auto RunEffects( RasterContext &context, const CompatibilityTargets &targets, const Stage &stage, FGTextureHandle color ) const -> void;
        auto Bind( RasterContext &context, const CompatibilityTargets &targets, const Item &item ) const -> void;

    private:
        eastl::vector<Item> mDraws{};
        eastl::array<Stage, 2> mStages{};// by PostProcessStage
        UserSlotCall mFrame{};// what every call of the frame shares

        // The texture of whole numbers.
        FGTextureHandle mWords{};
        eastl::vector<core::ubyte> mBytes{};
        eastl::vector<PlacedBuffer> mPlaced{};
        core::u32 mRows{ 1 };

        UserCallMemory mEffectMemory{};
        ScreenEffects mScreenEffects{};
    };

    // =================================================
    // Text
    // =================================================

    /**
     * The scene's text components: text in the world inside the scene pass, screen text over the display
     * image. The material graphs of texts are left out; their constant colours show.
     */
    class CompatibilityTextModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Text" };

        static constexpr eastl::string_view kScreenPass{ "Compatibility.ScreenText" };

        /** Creates the pipelines and the quads' buffer with its upload pass, which must come before the scene pass. */
        auto Register( FrameGraph &graph, const CompatibilityTargets &targets ) -> void;

        /** Registers the pass that draws screen text over @p display. */
        auto RegisterScreenText( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

        /** Declares what DrawWorldText reads. */
        auto DeclareReads( FGTask &task ) const -> void;

        /** Lays out this frame's texts and wakes the passes they need. */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, rhi::Extent2D size ) -> void;

        /** Draws the world's text into the running scene pass. */
        auto DrawWorldText( RasterContext &context, const CompatibilityTargets &targets ) const -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 16384 };

    private:
        // [Internal usage]
        auto AddScreenTexts( const scene::Camera *camera, rhi::Extent2D size ) -> void;

    private:
        SceneTexts mTexts{};

        // This frame's quads.
        FixedCanvasStream mStream{ kMaxQuads };
        FixedCanvasPart mWorld{};
        FixedCanvasPart mScreen{};

        FixedCanvasPipelines mWorldPipelines{};
        FixedCanvasPipelines mScreenPipelines{};
    };

    // =================================================
    // The canvas
    // =================================================

    /** Over the finished image: sprites, tile maps and canvases in the world, then the picture's large pixels, then the canvases on
     * the screen. What GuiModule is for the forward renderer. */
    class CompatibilityCanvasModule {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Interface" };

        auto Register( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

        /** Gathers this frame's quads and wakes the passes they need. */
        auto Prepare( FrameGraph &graph, const scene::World *world, const scene::Camera *camera, const CompatibilityTargets &targets ) -> void;

    private:
        // [Internal constants]
        static constexpr core::usize kMaxQuads{ 65536 };
        static constexpr eastl::string_view kWorldPass{ "Compatibility.WorldCanvas" };
        static constexpr eastl::string_view kScreenPass{ "Compatibility.ScreenCanvas" };
        static constexpr eastl::string_view kPixelCopyPass{ "Compatibility.PixelArtCopy" };
        static constexpr eastl::string_view kPixelPass{ "Compatibility.PixelArt" };

    private:
        // [Internal usage]
        auto RegisterPixelArt( FrameGraph &graph, const CompatibilityTargets &targets, FGTextureHandle display ) -> void;

    private:
        WorldPainter mPainter{};

        // This frame's quads.
        FixedCanvasStream mStream{ kMaxQuads };
        FixedCanvasPart mWorld{};
        FixedCanvasPart mScreen{};

        FixedCanvasPipelines mWorldPipelines{};
        FixedCanvasPipelines mScreenPipelines{};

        // Large pixels.
        FGTextureHandle mPixelCopy{};
        FGPipelineHandle mPixelPipeline{};
        core::f32 mPixelBlock{};// A large pixel's side, in the image's pixels.
    };

    // =================================================
    // Interfaces of the game
    // =================================================

    /** Vertex and index buffers, and the constants and textures of each draw in fixed slots. */
    class CompatibilityGameUiBinder final : public GameUiBinder {
    public:
        auto CreateBuffers( FrameGraph &graph ) -> void override;
        auto DeclareUpload( FGTask &task ) const -> void override;
        auto DeclareReads( FGTask &task ) const -> void override;

        auto Upload( TransferContext &context, const GameUiFrame &frame ) -> void override;
        auto DrawTriangles( RasterContext &context, GameUiPipeline pipeline, core::u32 record, FGTextureHandle clipMask ) -> void override;
        auto DrawFilter( RasterContext &context, GameUiPipeline pipeline, GameUiFilterParameters parameters, FGTextureHandle source, FGTextureHandle second ) -> void override;

    private:
        // [Internal usage]
        auto Describe( FGPipelineDescription &description, ShaderKind kind ) const -> void override;
        auto BindOptional( RasterContext &context, core::u32 slot, FGTextureHandle texture ) const -> void;

    private:
        const GameUiFrame *mFrame{};
        FGTextureHandle mFallback{};// what a slot holds that a draw doesn't read
        bool mHasFallback{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_COMPATIBILITY_MODULES_HH
