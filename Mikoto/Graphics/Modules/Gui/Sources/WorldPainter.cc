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

#include <EASTL/sort.h>
#include <EASTL/vector.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/packing.hpp>

#include <Core/Profiler.hh>

#include <Graphics/Modules/Gui/WorldPainter.hh>
#include <Graphics/Modules/Overlays/OutlineSet.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/Components/ScreenContent.hh>
#include <Scene/Components/SpriteComponents.hh>
#include <Scene/World.hh>

#include <Text/Utility.hh>

namespace mikoto::graphics {
    using namespace mikoto::core;

    auto WorldPainter::HasWorldQuads( const scene::World &world ) -> bool {
        return world.HasAny<scene::CanvasComponent>() || world.HasAny<scene::SpriteRendererComponent>() || world.HasAny<scene::TilemapComponent>();
    }

    // Sprites and tile maps are quads on their actors' XY planes.
    static auto PaintSprites( ICanvasSink &sink, const scene::World &world, const scene::Camera &camera ) -> void {
        const auto viewProjection{ camera.GetViewProjection() };
        eastl::vector<SpriteQuad> sprites{};
        GatherSpriteQuads( world, camera, sprites );

        for ( const auto &sprite: sprites ) {
            CanvasQuad quad{};
            GetSpriteCorners( sprite, viewProjection, quad.mPositions );
            quad.mColor = sprite.mColor;
            quad.mUV = sprite.mUv;
            quad.mSize = { sprite.mRect.z - sprite.mRect.x, sprite.mRect.w - sprite.mRect.y };
            quad.mKind = sprite.mIsPixelArt ? CanvasQuadKind::ePixelSprite : CanvasQuadKind::eSprite;
            quad.mGlyph = glm::packUnorm4x8( sprite.mFlash );

            if ( !sink.AddQuad( quad, sprite.mTexture ) ) {
                return;
            }
        }
    }

    auto WorldPainter::PaintWorld( ICanvasSink &sink, const scene::World &world, const scene::Camera &camera ) -> void {
        MKT_BEGIN_PROFILER();

        const auto [width, height]{ camera.GetViewPort() };
        PaintSprites( sink, world, camera );
        PaintCanvases( sink, world, &camera, { width, height }, false );
    }

    auto WorldPainter::PaintScreen( ICanvasSink &sink, const scene::World &world, const float2 &size ) -> void {
        MKT_BEGIN_PROFILER();
        PaintCanvases( sink, world, nullptr, size, true );
    }

    auto WorldPainter::PaintCanvases( ICanvasSink &sink, const scene::World &world, const scene::Camera *camera, const float2 &size, const bool isOverlay ) -> void {
        struct Item {
            const Canvas *mCanvas{};
            const scene::TransformComponent *mTransform{};
            u64 mId{};
        };

        eastl::vector<Item> items{};

        for ( const auto [entity, component, transform, tag]:
            world.GetRegistry().view<scene::CanvasComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( tag.IsActive() && component.GetCanvas().IsOverlay() == isOverlay ) {
                items.push_back( { &component.GetCanvas(), &transform, tag.GetGuid() } );
            }
        }

        eastl::sort( items.begin(), items.end(), []( const Item &first, const Item &second ) {
            const auto firstOrder{ first.mCanvas->GetSortOrder() };
            const auto secondOrder{ second.mCanvas->GetSortOrder() };
            return firstOrder != secondOrder ? firstOrder < secondOrder : first.mId < second.mId;
        } );

        // What a screen shows, once there is something.
        const CanvasPainter::PictureFinder findPicture{ [&world]( const u64 id ) {
            const auto *actor{ world.FindByID( id ) };
            const auto content{ actor ? scene::FindScreenContent( world.GetRegistry(), actor->Get() ) : eastl::nullopt };
            return content && content->mPicture && content->mPicture->HasPicture() ? content->mPicture->GetTexture() : rhi::TextureHandle{};
        } };

        for ( const auto &item: items ) {
            const auto &canvas{ *item.mCanvas };
            const auto rootSize{ canvas.GetLayoutSize( size ) };

            if ( isOverlay ) {
                mPainter.Paint( sink, canvas, text::ScreenTextProjection( rootSize.x, rootSize.y ), rootSize, findPicture );
                continue;
            }

            // A world canvas's Y grows down.
            const auto *view{ canvas.GetCamera() ? canvas.GetCamera() : camera };
            const auto scale{ glm::scale( float4x4{ 1.0f }, float3{ canvas.GetWorldScale(), -canvas.GetWorldScale(), 1.0f } ) };
            mPainter.Paint( sink, canvas, view->GetViewProjection() * item.mTransform->GetWorldTransform() * scale, rootSize, findPicture );
        }
    }
}// namespace mikoto::graphics
