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

#ifndef MIKOTO_GRAPHICS_OUTLINE_SET_HH
#define MIKOTO_GRAPHICS_OUTLINE_SET_HH

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>
#include <FrameGraph/FrameGraph.hh>

#include <Rhi/Texture.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    // =================================================
    // A mask
    // =================================================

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

    // =================================================
    // Quads
    // =================================================

    /** One quad of an actor in an actor mask. Matches ActorQuad in base/ActorMask_Helpers.slang. */
    struct ActorQuad {
        static constexpr core::u32 kNoTexture{ ~0u };

        core::float4 mPositions[4]{}; /**< clip space: top left, top right, bottom right, bottom left */
        core::float4 mUv{ 0.0f, 0.0f, 1.0f, 1.0f };
        core::u32 mValue{};
        core::u32 mTexture{ kNoTexture }; /**< transparent texels are left out */
        core::u32 mPadding[2]{};
    };

    /** A sprite or one tile of a tile map: a textured quad in its actor's XY plane. */
    struct SpriteQuad {
        entt::entity mEntity{ entt::null };
        core::i32 mOrder{};
        core::f32 mDistance{};
        core::float4x4 mWorld{ 1.0f };
        core::float4 mRect{}; /**< left, bottom, right, top in the actor's space */
        core::float4 mUv{};
        core::float4 mColor{ 1.0f };
        core::float4 mFlash{}; /**< added to it, as much as its alpha says */
        rhi::TextureHandle mTexture{};
        bool mIsPixelArt{}; /**< hard edges between its pixels */
        core::u32 mQuarters{}; /**< quarter turns of its picture, clockwise */
    };

    /** The world's sprites and tiles whose textures are ready, by sorting order, then far to near. Lit ones are meshes instead
     * ( scene::SpriteMeshSystem ). A camera for pixel art places them on its pixels. */
    auto GatherSpriteQuads( const scene::World &world, const scene::Camera &camera, eastl::vector<SpriteQuad> &sprites ) -> void;

    /** The sprite's corners in clip space, in ActorQuad's order. */
    auto GetSpriteCorners( const SpriteQuad &sprite, const core::float4x4 &viewProjection, core::float4 ( &corners )[4] ) -> void;

    /**
     * Quads of every flat thing standing in the world: sprites and tiles by their texture, world
     * text, canvases and UI documents by their rectangle.
     * @param getValue the number an actor is drawn as; 0 leaves it out.
     * @param getTexture makes a sprite's texture readable by the shaders.
     */
    auto GatherActorQuads( const scene::World &world, const scene::Camera &camera, const eastl::function<core::u32( entt::entity )> &getValue,
        const eastl::function<core::u32( const rhi::TextureHandle & )> &getTexture, eastl::vector<ActorQuad> &quads ) -> void;

    // =================================================
    // Outlined actors
    // =================================================

    /** Outline widths are in pixels of the rendered image. */
    inline constexpr core::f32 kMinOutlineWidth{ 1.0f };
    inline constexpr core::f32 kMaxOutlineWidth{ 1000.0f };

    /** Groups and styles fit the outline mask's half floats, which hold integers up to 2048. */
    inline constexpr core::u32 kMaxOutlineGroups{ 2048 };
    inline constexpr core::u32 kMaxOutlineStyles{ 2048 };

    /** How one outline looks. Matches OutlineStyle in base/Outline_Helpers.slang. */
    struct OutlineStyle {
        core::float4 mColor{ 1.0f };
        core::f32 mWidth{ kMinOutlineWidth };
        core::f32 mBehindObjects{ 1.0f }; /**< how much of the line's opacity stays where something is in front */
        core::f32 mFade{};                /**< how much of its opacity is gone where the line ends */
        core::f32 mPadding{};

        auto operator==( const OutlineStyle &other ) const -> bool = default;
    };

    /** Actors with one outline around all of them and everything below them. */
    struct ActorHighlight {
        eastl::vector<core::u64> mActors{}; /**< by GUID */
        OutlineStyle mStyle{};

        auto operator==( const ActorHighlight &other ) const -> bool = default;
    };

    /**
     * The actors one outline pass draws around, and how. Actors of one group share a single
     * outline around all of them; where two groups touch, the higher group's line is drawn
     * over the lower one. Each stretch of a group's outline takes the style of its nearest actor.
     */
    class OutlineSet {
    public:
        /** An outlined actor and the look of its outline. */
        struct Item {
            core::u32 mGroup{}; /**< from 1; 0 is the background */
            core::u32 mStyle{}; /**< index in GetStyles() */
        };

        /** Each of @p highlights as a group of its own. An actor in several belongs to the first. */
        auto SetHighlights( const scene::World *world, eastl::span<const ActorHighlight> highlights ) -> void;

        /** Every active OutlineComponent of @p world. One on an actor covers the actors below it,
         * except those with an OutlineComponent of their own.
         */
        auto SetComponents( const scene::World *world ) -> void;

        auto Clear() -> void;

        MKT_NODISCARD auto IsEmpty() const -> bool;

        /** Whether some line looks different behind objects, so what is visible has to be known. */
        MKT_NODISCARD auto DependsOnVisibility() const -> bool;

        MKT_NODISCARD auto GetMaxWidth() const -> core::f32;
        MKT_NODISCARD auto Find( entt::entity entity ) const -> const Item *;
        MKT_NODISCARD auto GetStyles() const -> const eastl::vector<OutlineStyle> &;
        MKT_NODISCARD auto GetItems() const -> const ankerl::unordered_dense::map<entt::entity, Item> &;

    private:
        // [Internal usage]
        auto AddStyle( const OutlineStyle &style ) -> core::u32;

    private:
        ankerl::unordered_dense::map<entt::entity, Item> mItems{};
        eastl::vector<OutlineStyle> mStyles{};

        // What the highlights were gathered from; the walk runs again only when it changes.
        const scene::World *mWorld{};
        core::u64 mHierarchyRevision{};
        eastl::vector<ActorHighlight> mHighlights{};

        // Scratch, kept to avoid allocating every frame.
        eastl::vector<core::u64> mPending{};
        eastl::vector<core::u32> mGroups{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_OUTLINE_SET_HH
