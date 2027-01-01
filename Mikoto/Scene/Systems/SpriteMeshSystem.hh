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

#ifndef MIKOTO_SCENE_SYSTEMS_SPRITE_MESH_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_SPRITE_MESH_SYSTEM_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <glm/ext/vector_bool2.hpp>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/SurfaceMaterial.hh>

#include <Renderer/Rhi/Texture.hh>

#include <Scene/Components/SpriteComponents.hh>
#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    /**
     * Makes lit sprites and tile maps part of the lit world: flat meshes with their picture as a cut-out material, so lamps, sun,
     * shadows and fog reach them like everything else. Each is a render part of its actor ( World::CreateRenderPart ). All
     * sprites share one mesh; the part's size and the material's UVs choose the frame. Tile maps are cut into blocks, so that
     * painting a tile only makes one of them again.
     *
     * It also makes the walls of ShadowCaster2DComponent, which only lights see.
     */
    class SpriteMeshSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        auto OnClear( World &world ) -> void override;
        auto OnActorDestroying( World &world, Actor &actor ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        // [Internal types]

        /** What a material shows of a sheet. */
        struct Surface {
            renderer::rhi::TextureHandle mTexture{};
            renderer::rhi::TextureHandle mNormals{};
            core::float4 mColor{ 1.0f };
            core::float4 mFlash{};
            core::float4 mUvTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
            SpriteLook mLook{};

            auto operator==( const Surface & ) const -> bool = default;
        };

        struct LitSprite {
            entt::entity mPart{ entt::null };
            core::Ref<material::SurfaceMaterial> mMaterial{};
            Surface mSurface{};
            core::float4 mRectangle{}; /**< left, bottom, right, top in the actor's space */
            core::i32 mOrder{};
        };

        /** The tiles of a map that move alike, or stand still: they share a material, which shows the next picture. */
        struct TileLayer {
            TileMotion mMotion{};
            core::Ref<material::SurfaceMaterial> mMaterial{};
            Surface mSurface{};
        };

        /** A square of a tile map. */
        struct TileBlock {
            core::int2 mPlace{};
            eastl::vector<core::u32> mCells{}; /**< frame, layer and turn of each, to tell whether it changed */
            eastl::vector<entt::entity> mParts{}; /**< one for each layer it has tiles of */
        };

        /** What all tiles of a map were made from. */
        struct TileSource {
            eastl::shared_ptr<const SpriteSheet> mSheet{};
            eastl::vector<TileLegendEntry> mLegend{};
            core::f32 mCellSize{};
            core::i32 mOrder{};

            auto operator==( const TileSource & ) const -> bool = default;
        };

        struct LitMap {
            eastl::vector<TileLayer> mLayers{};
            TileSource mSource{};
            core::u64 mRevision{};
            eastl::vector<TileBlock> mBlocks{};
        };

        /** What a shadow caster's walls were made from. */
        struct CasterSource {
            eastl::shared_ptr<const SpriteSheet> mSheet{};
            const SpriteFrame *mFrame{};
            core::float4 mRectangle{};
            glm::bvec2 mFlip{};

            const void *mShape{}; /**< the tile map or collider */
            core::u64 mRevision{};
            core::f32 mHeight{};

            auto operator==( const CasterSource & ) const -> bool = default;
        };

        struct Caster {
            entt::entity mPart{ entt::null };
            CasterSource mSource{};
        };

        struct FrameKey {
            const SpriteFrame *mFrame{};
            core::u32 mFlip{};

            auto operator==( const FrameKey & ) const -> bool = default;
        };

        struct FrameKeyHash {
            MKT_NODISCARD auto operator()( const FrameKey &key ) const -> core::u64;
        };

        /** The walls of one frame, which every sprite that shows it can use. */
        struct FrameWalls {
            eastl::shared_ptr<const SpriteSheet> mSheet{}; /**< keeps the key's frame alive */
            asset::ModelHandle mModel{};
        };

    private:
        // [Internal usage]
        auto UpdateSprites( World &world ) -> void;
        auto UpdateMaps( World &world ) -> void;
        auto UpdateCasters( World &world ) -> void;

        auto ShowSprite( World &world, entt::entity owner, const LitSprite &wanted ) -> void;
        auto ShowMap( World &world, entt::entity owner, const Surface &surface, const TileSource &source ) -> void;
        auto BuildBlocks( World &world, entt::entity owner, LitMap &map ) -> void;
        auto ShowCaster( World &world, entt::entity owner, const CasterSource &source ) -> void;

        /** A render part with a mesh in front of its actor, as far as its sorting order says. */
        MKT_NODISCARD auto AddPart( World &world, entt::entity owner, const asset::ModelHandle &model, const material::MaterialHandle &material,
            const core::float2 &position, const core::float3 &size, core::i32 order ) -> entt::entity;

        MKT_NODISCARD auto GetFrameWalls( const CasterSource &source ) -> asset::ModelHandle;

        /** The outline of a tile map's solid cells or a 2D collider in the actor's space; empty for an actor with neither. */
        MKT_NODISCARD static auto FindShape( const entt::registry &registry, entt::entity owner ) -> eastl::vector<OutlineEdge>;

        static auto ApplySurface( material::SurfaceMaterial &material, const Surface &surface ) -> void;

    private:
        ankerl::unordered_dense::map<entt::entity, LitSprite> mSprites{};
        ankerl::unordered_dense::map<entt::entity, LitMap> mMaps{};
        ankerl::unordered_dense::map<entt::entity, Caster> mCasters{};

        asset::ModelHandle mQuad{};
        material::MaterialHandle mWallMaterial{};
        ankerl::unordered_dense::map<FrameKey, FrameWalls, FrameKeyHash> mFrameWalls{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_SPRITE_MESH_SYSTEM_HH
