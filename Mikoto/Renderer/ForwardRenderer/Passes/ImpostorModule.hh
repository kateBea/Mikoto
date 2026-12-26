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

namespace mikoto::scene {
    class World;
}

namespace mikoto::renderer {

    class GeometryModule;

    /**
     * Draws models that are small on the screen as cards with pictures of them ( asset::Impostor ).
     * The geometry culling chooses which ( GeometryViewInfo::mImpostors ). They write their real depth, so
     * that they cut into hills and each other.
     */
    class ImpostorModule final {
    public:
        explicit ImpostorModule( rhi::RenderResolution resolution );

        auto SetScene( const scene::World *scene ) -> void;
        auto SetGeometryManager( const GeometryModule &geometry ) -> void;

        /** Into the packed surface of the deferred path, after the ground's. */
        auto RegisterSurface( FrameGraph &graph ) -> void;

        /** Lit while they are drawn: after the terrain's color, before fog and the sky's haze. */
        auto RegisterPasses( FrameGraph &graph ) -> void;

    private:
        // [Internal usage]
        MKT_NODISCARD auto HasCards() const -> bool;
        auto RegisterResources( FrameGraph &graph ) -> void;
        auto DeclareCardReads( FrameGraph &graph, FGTask &task ) const -> void;
        auto Upload( TransferContext &context ) -> void;

    private:
        rhi::RenderResolution mResolution{};
        const scene::World *mScene{};
        const GeometryModule *mGeometry{};

        FGBufferHandle mRecords{};
        FGBufferHandle mRows{};
        FGSamplerHandle mSampler{};

        /** Which pictures the rows belong to, as they were uploaded. */
        eastl::vector<const void *> mUploadedRows{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_IMPOSTOR_MODULE_HH
