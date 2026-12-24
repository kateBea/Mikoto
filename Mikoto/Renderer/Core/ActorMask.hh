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

#ifndef MIKOTO_RENDERER_ACTOR_MASK_HH
#define MIKOTO_RENDERER_ACTOR_MASK_HH

#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /** Actors drawn as numbers: one unsigned integer per pixel or sample. */
    inline constexpr rhi::Format kActorMaskFormat{ rhi::Format::eR32_UINT };

    /** What one frame of an actor mask draws; without a function it draws nothing. */
    struct ActorMask {
        /** The number an actor is drawn as; 0 leaves it out. */
        eastl::function<core::u32( entt::entity )> mGetValue{};

        /** The actors whose meshes may be drawn. Everything else asks mGetValue for each actor. */
        eastl::vector<entt::entity> mMeshes{};

        auto Clear() -> void;

        MKT_NODISCARD auto IsEmpty() const -> bool;
    };

    /**
     * Something that draws actors other than through mesh instances and flat quads, and can draw
     * them into an actor mask: terrain, water, hair. The mask pass sets the target and viewport,
     * binds the drawer's pipeline and calls Draw; the drawer's shaders write the actor's number.
     */
    class IActorDrawer {
    public:
        /** Whether the view's graph has what this drawer reads; without it nothing is registered. */
        MKT_NODISCARD virtual auto CanDrawActors( FrameGraph &graph ) const -> bool = 0;

        /** Adds the drawer's shaders to a pipeline that has the mask's target, depth and samples. */
        virtual auto SetActorShaders( FGPipelineDescription &pipeline ) const -> void = 0;

        /** Declares what the draws read. */
        virtual auto DeclareActorReads( FrameGraph &graph, FGTask &task ) const -> void = 0;

        virtual auto DrawActors( RasterContext &context, core::Blackboard &blackboard, const ActorMask &mask ) const -> void = 0;

        virtual ~IActorDrawer() = default;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_ACTOR_MASK_HH
