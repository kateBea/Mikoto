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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_IMPOSTOR_MODULE_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_IMPOSTOR_MODULE_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/ForwardRenderer/Passes/FarGroveWorld.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

    class GeometryModule;

    /** Matches ImpostorDrawParameters in base/ImpostorCard_Helpers.slang. */
    struct ImpostorDrawParameters {
        core::u64 mScene{};
        core::u64 mEntries{};
        core::u64 mRecords{};
        core::u64 mCamera{};
        core::u32 mSampler{};

        // What lights them in the Forward path.
        core::u32 mShadowCount{};
        core::u64 mShadows{};
        core::u32 mIrradiance{ ~core::u32{} };
        core::u32 mIrradianceSampler{};
        core::f32 mAmbient{};

        // Where their layers go in the deferred one.
        core::u32 mLayerCapacity{};
        core::u64 mLayers{};
        core::u64 mLayerCount{};

        // Cards of far cells instead of the scene's.
        core::u64 mFarCards{};
        core::u64 mFarOrigins{};
        core::u32 mFarFirstPicture{};
        core::u32 mPadding{};
    };

    /**
     * Draws models that are small on the screen as cards with pictures of them ( asset::Impostor ).
     * The geometry culling chooses which ( GeometryViewInfo::mImpostors ); what stands in cells of the world that
     * aren't loaded comes from FarGroveWorld. They write their real depth, so that they cut into hills and each other.
     */
    class ImpostorModule final {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Impostors" };

        explicit ImpostorModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetGeometryManager( const GeometryModule &geometry ) -> void;

        /** Chooses this frame's cards of far cells. After SetScene. */
        auto SetCamera( const scene::Camera *camera ) -> void;

        /** Into the packed surface of the deferred path, after the ground's. */
        auto RegisterSurface( FrameGraph &graph ) -> void;

        /** Lit while they are drawn: after the terrain's color, before fog and the sky's haze. */
        auto RegisterPasses( FrameGraph &graph ) -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasSceneCards() const -> bool;
        MKT_NODISCARD auto HasCards() const -> bool;
        auto RegisterResources( FrameGraph &graph ) -> void;
        auto DeclareCardReads( FrameGraph &graph, FGTask &task ) const -> void;
        auto Upload( TransferContext &context ) -> void;
        auto UploadFarCards( TransferContext &context ) -> void;

        /** The scene's cards, then those of far cells. @p parameters has all but whose they are. */
        auto DrawCards( RasterContext &context, const core::Blackboard &blackboard, ImpostorDrawParameters parameters ) const -> void;

    private:
        rhi::RenderResolution mResolution{};
        const scene::World *mScene{};
        const GeometryModule *mGeometry{};

        // The world's cells that aren't loaded.
        FarGroveWorld *mFarGroves{};
        FarGroveView mFarView{};
        core::u64 mUploadedFarCards{};

        FGBufferHandle mRecords{};
        FGBufferHandle mRows{};
        FGBufferHandle mFarCards{};
        FGBufferHandle mFarOrigins{};
        FGBufferHandle mFarEntries{};
        FGSamplerHandle mSampler{};

        /** Which pictures the rows belong to, as they were uploaded. */
        eastl::vector<const void *> mUploadedRows{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_IMPOSTOR_MODULE_HH
