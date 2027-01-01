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

#ifndef MIKOTO_RENDERER_ACTOR_QUADS_HH
#define MIKOTO_RENDERER_ACTOR_QUADS_HH

#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Texture.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}

namespace mikoto::renderer {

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
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_ACTOR_QUADS_HH
