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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_HAIR_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_HAIR_MODULE_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/ActorMask.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Hair/HairWorld.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    class WorldRenderState;

    class HairModule;
    struct HairRasterParameters;

    /** The hair's resources in the graph. */
    struct HairModuleInfo {
        /** The world's hair storages ( HairWorld ), imported into this view's graph. */
        eastl::array<FGBufferHandle, kHairStorageCount> mBuffers{};
        const HairModule *mModule{};

        /**
         * Strands accumulate into the view's transparency targets ( TransparencyModule ), then
         * write depth; with the order-independent grid they also take its occupancy and splat.
         */
        FGPipelineHandle mRenderPipeline{};
        FGPipelineHandle mDepthPipeline{};
        FGPipelineHandle mGridPipeline{};
        FGPipelineHandle mShadePipeline{};
        FGPipelineHandle mMotionPipeline{};
        FGSamplerHandle mSampler{};
        FGBufferHandle mLight{}; /**< the lit points of the strands this view draws, RGB9E5 */

        MKT_NODISCARD auto Get( HairStorage storage ) const -> FGBufferHandle {
            return mBuffers[static_cast<core::u32>( storage )];
        }
    };

    /** A view of the world's strand hair: the simulation's storages imported into
     * the view's graph, read by the traced hair surfaces, and the raster strands.
     *
     * Raster strands are camera-facing ribbons, one quad per segment. Their points are lit once each
     * ( Hair_Shade ) with Karis' far-field approximation of the Marschner model ( "Physically Based
     * Hair Shading in Unreal", 2016 ), dual scattering ( Zinke et al. 2008 ) through the groom's
     * density grid, and the lights' shadow maps.
     *
     * Level of detail ( Huang et al. 2025, "Real-time Level-of-Detail Strand Hair"; UE5 groom
     * LOD ): once a strand projects thinner than the groom's strand pixels, only a fraction f of
     * the strands is drawn, picked by a stride coprime with the count so they spread over the
     * whole groom, each 1 / f wider, which keeps the projected coverage. Strands thinner than a
     * pixel are drawn a pixel wide with their true coverage as opacity.
     *
     * Transparency without sorting: every strand fragment adds its weighted colour and
     * -ln( 1 - coverage ) to the view's transparency targets ( Hair_Render ), which the
     * TransparencyModule resolves over the scene, and where the hair ends up mostly opaque its
     * nearest fragment writes depth for later passes ( Hair_Depth ). The weight is McGuire and
     * Bavoil's depth function ( 2013, weighted blended OIT ) with sorted scene transparency, and
     * coverage times the grid's transmittance with the order-independent grid,
     * whose occupancy and splat passes the strands then join ( Hair_Occupancy, Hair_Splat ).
     */
    /** Hair's opacity shadow maps for the first shadowed sun ( base/HairOpacityShadow_Helpers ):
     * per cascade, the nearest strand depth and the summed optical depth, plus the record
     * receivers find them through ( CameraInfo::mHairShadow ). */
    struct HairOpacityInfo {
        static constexpr core::u32 kMaxCascades{ 4 }; /**< kHairOpacityMaxCascades. */
        static constexpr core::u32 kResolution{ 1024 }; /**< Texels per cascade side. */

        eastl::array<FGTextureHandle, kMaxCascades> mOpticalDepth{};
        eastl::array<FGTextureHandle, kMaxCascades> mDepth{};
        FGBufferHandle mRecord{};

        /** Every opacity map, for receivers to declare their reads. */
        template<typename Task>
        auto DeclareReads( Task &task ) const -> void {
            for ( core::u32 cascade{}; cascade < kMaxCascades; ++cascade ) {
                task.Reads( mOpticalDepth[cascade] ).Reads( mDepth[cascade] );
            }

            task.Reads( mRecord );
        }
    };

    /** Draws a world's hair in a view, with its shadows. */
    class HairModule final : public IActorDrawer {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Hair" };

        explicit HairModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** Adds the world's hair simulation to the world's graph once the scene has a groom. */
        auto PrepareWorldGraph() -> void;

        /** Imports the hair storages; both the raster and the path-traced pipelines. */
        auto RegisterHairPreparation( FrameGraph &graph ) -> void;

        /** The strands in the order-independent grid: stage kTransparencyStageOccupancy or Splat. */
        auto RegisterTransparency( FrameGraph &graph, core::u32 stage ) -> void;

        /** Lights the points of the strands the view draws, once shadows and sky are there. */
        auto RegisterHairShading( FrameGraph &graph ) -> void;

        /** Adds the strands' own motion to the picture's ( TemporalModuleInfo::mMotion ). */
        auto RegisterHairMotion( FrameGraph &graph ) -> void;

        /** The raster strands into the transparency targets, after the opaque scene. */
        auto RegisterHair( FrameGraph &graph ) -> void;

        /** Hair depth, after the strands accumulated. */
        auto RegisterHairDepth( FrameGraph &graph ) -> void;

        /** The strands into the sun's opacity shadow maps ( HairOpacityInfo ), after the casters. */
        auto RegisterHairShadows( FrameGraph &graph ) -> void;
        /** Draws the hair into the maps of point and spot lights, after the meshes. */
        auto RegisterHairLocalShadows( FrameGraph &graph ) -> void;

        MKT_NODISCARD auto CanDrawActors( FrameGraph &graph ) const -> bool override;
        auto SetActorShaders( FGPipelineDescription &pipeline ) const -> void override;
        auto DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void override;
        auto DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void override;

        /** The world's hair, or null while the scene has none. */
        MKT_NODISCARD auto GetWorld() const -> const HairWorld *;

        /** Strands this view drew last frame, over every groom. */
        MKT_NODISCARD auto GetDrawnStrandCount() const -> core::u32;

    private:
        // [Internal types]
        struct HairDraw {
            core::u32 mGroom{};
            core::u32 mDrawn{};
            core::u32 mStride{ 1 };
            core::f32 mWidthScale{ 1.0f };
            core::u32 mVertexCount{};
            core::u32 mPoints{};
            core::u32 mFirstLight{};
            bool mIsCards{};
            core::f32 mFade{ 1.0f }; /**< strands and cards change over to each other */
        };

    private:
        // [Internal usage]

        /** Whether the world has hair, or last frame's draws have to be dropped. */
        MKT_NODISCARD auto HasHair() const -> bool;

        /** Picks this frame's draws: @p shadows keeps grooms outside the camera's view too. */
        auto SelectDraws( eastl::vector<HairDraw> &draws, bool shadows ) const -> core::u32;
        auto SelectDraws() -> void;

        /** Draws every selected groom with @p parameters, filling in each draw's own fields. */
        auto DrawStrands( RasterContext &ctx, const core::Blackboard &blackboard, HairRasterParameters parameters ) const -> void;
        auto DrawStrands( RasterContext &ctx, const core::Blackboard &blackboard, HairRasterParameters parameters, const HairDraw &draw ) const -> void;

    private:
        // The view.
        const scene::World *mScene{};
        const scene::Camera *mCamera{};

        // The world's hair, or stand-ins without any.
        WorldRenderState *mWorldState{};
        HairWorld *mWorld{};
        eastl::array<eastl::shared_ptr<FGSharedBufferStorage>, kHairStorageCount> mPlaceholders{};

        // Grooms to draw.
        eastl::vector<HairDraw> mDraws{};
        eastl::vector<HairDraw> mShadowDraws{};
        core::u32 mDrawnStrands{};

        rhi::RenderResolution mResolution{ rhi::RenderResolution::e1080P };
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_HAIR_MODULE_HH
