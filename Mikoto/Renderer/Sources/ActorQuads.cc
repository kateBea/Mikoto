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

#include <span>

#include <EASTL/sort.h>

#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/ActorQuads.hh>
#include <Renderer/Gui/Canvas.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/TilePictures.hh>
#include <Scene/World.hh>

#include <Text/TextLayout.hh>

#include <Ui/UiPanels.hh>

namespace mikoto::renderer {

    static constexpr core::usize kMaxTextGlyphs{ 16384 };
    static constexpr core::f32 kMinPixelsPerUnit{ 0.001f };

    auto GatherSpriteQuads( const scene::World &world, const scene::Camera &camera, eastl::vector<SpriteQuad> &sprites ) -> void {
        MKT_BEGIN_PROFILER();
        sprites.clear();
        const auto viewProjection{ camera.GetViewProjection() };

        // A sprite's corner lands between two of the picture's pixels, where its own pixels begin.
        const auto place{ [&]( core::float4x4 transform, const core::float2 &corner ) {
            const core::float3 position{ transform * core::float4{ corner, 0.0f, 1.0f } };
            transform[3] += core::float4{ camera.SnapToPixels( position ) - position, 0.0f };
            return transform;
        } };

        const auto distanceOf{ [&]( const core::float4x4 &transform, core::float2 point ) {
            const auto clip{ viewProjection * transform * core::float4{ point, 0.0f, 1.0f } };
            return clip.w;
        } };
        const auto &registry{ world.GetRegistry() };

        for ( const auto [entity, sprite, slot, playback, transform, tag]: registry.view<scene::SpriteRendererComponent, scene::SpriteSheetSlot, scene::SpritePlayback, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto &sheet{ slot.GetSheet() };
            const auto *frame{ tag.IsActive() && !sprite.mIsLit && sheet ? playback.GetFrame( sprite, *sheet ) : nullptr };
            const auto look{ sheet ? sprite.mLook.value_or( sheet->GetLook() ) : scene::SpriteLook::eSmooth };
            const auto texture{ frame ? sheet->GetTexture( look ) : rhi::TextureHandle{} };

            if ( !texture ) {
                continue;
            }

            // PixelsPerUnit pixels to a metre, around the pivot; flips swap the texture's edges.
            const auto size{ frame->mPixels / glm::max( sprite.mPixelsPerUnit, kMinPixelsPerUnit ) };
            const core::float2 lowerLeft{ -sprite.mPivot * size };
            auto uv{ frame->mUv };

            if ( sprite.mFlipX ) {
                eastl::swap( uv.x, uv.z );
            }

            if ( sprite.mFlipY ) {
                eastl::swap( uv.y, uv.w );
            }

            const auto placement{ place( transform.GetWorldTransform(), lowerLeft ) };
            const auto *faded{ registry.try_get<scene::FadedComponent>( entity ) };
            const core::f32 shown{ faded ? 1.0f - faded->mAmount : 1.0f };
            sprites.push_back( {
                .mEntity = entity,
                .mOrder = sprite.mSortingOrder,
                .mDistance = distanceOf( placement, lowerLeft + size * 0.5f ),
                .mWorld = placement,
                .mRect = { lowerLeft, lowerLeft + size },
                .mUv = uv,
                .mColor = { core::float3{ sprite.mColor }, sprite.mColor.a * shown },
                .mFlash = sprite.mFlash,
                .mTexture = texture,
                .mIsPixelArt = look == scene::SpriteLook::ePixels,
            } );
        }

        for ( const auto [entity, tilemap, slot, transform, tag]: registry.view<scene::TilemapComponent, scene::TilemapSheetSlot, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto sheet{ tag.IsActive() && !tilemap.mIsLit ? slot.GetSheet() : nullptr };
            const auto look{ sheet ? tilemap.mLook.value_or( sheet->GetLook() ) : scene::SpriteLook::eSmooth };
            const auto texture{ sheet ? sheet->GetTexture( look ) : rhi::TextureHandle{} };

            if ( !texture ) {
                continue;
            }

            const auto placement{ place( transform.GetWorldTransform(), {} ) };
            const auto cell{ tilemap.mCellSize };
            const auto first{ tilemap.mFirstCell };
            const core::int2 end{ first + core::int2{ tilemap.GetWidth(), tilemap.GetHeight() } };

            const scene::TilePictures pictures{ tilemap, *sheet };
            const auto time{ world.GetTime().mPreviewTime };

            for ( auto y{ first.y }; y < end.y; ++y ) {
                for ( auto x{ first.x }; x < end.x; ++x ) {
                    const auto [frame, tile, turn]{ pictures.Find( x, y ) };

                    if ( frame == nullptr ) {
                        continue;
                    }

                    const auto offset{ scene::GetMotionOffset( tile->mMotion, *frame, time ) };
                    auto uv{ frame->mUv + core::float4{ offset, offset } };

                    if ( turn.IsMirrored() ) {
                        eastl::swap( uv.x, uv.z );
                    }

                    const core::float2 lowerLeft{ static_cast<core::f32>( x ) * cell, static_cast<core::f32>( y ) * cell };
                    sprites.push_back( {
                        .mEntity = entity,
                        .mOrder = tilemap.mSortingOrder,
                        .mDistance = distanceOf( placement, lowerLeft + cell * 0.5f ),
                        .mWorld = placement,
                        .mRect = { lowerLeft, lowerLeft + cell },
                        .mUv = uv,
                        .mColor = tilemap.mColor,
                        .mTexture = texture,
                        .mIsPixelArt = look == scene::SpriteLook::ePixels,
                        .mQuarters = turn.GetQuarters(),
                    } );
                }
            }
        }

        eastl::sort( sprites.begin(), sprites.end(), []( const SpriteQuad &first, const SpriteQuad &second ) {
            return first.mOrder != second.mOrder ? first.mOrder < second.mOrder : first.mDistance > second.mDistance;
        } );
    }

    // A rectangle's corners through a transform, in ActorQuad's order for an upward Y.
    static auto TransformCorners( const core::float4x4 &transform, core::float2 lowerLeft, core::float2 upperRight, core::float4 ( &corners )[4] ) -> void {
        const core::float2 points[4]{ { lowerLeft.x, upperRight.y }, upperRight, { upperRight.x, lowerLeft.y }, lowerLeft };

        for ( core::u32 index{}; index < 4; ++index ) {
            corners[index] = transform * core::float4{ points[index], 0.0f, 1.0f };
        }
    }

    auto GetSpriteCorners( const SpriteQuad &sprite, const core::float4x4 &viewProjection, core::float4 ( &corners )[4] ) -> void {
        TransformCorners( viewProjection * sprite.mWorld, { sprite.mRect.x, sprite.mRect.y }, { sprite.mRect.z, sprite.mRect.w }, corners );

        // The corners go clockwise, so the picture turns when it starts at a later one.
        eastl::rotate( eastl::begin( corners ), eastl::begin( corners ) + sprite.mQuarters % 4, eastl::end( corners ) );
    }

    static auto PushRectangle( const core::float4x4 &transform, core::float2 minimum, core::float2 maximum, core::u32 value,
        eastl::vector<ActorQuad> &quads ) -> void {
        if ( maximum.x <= minimum.x || maximum.y <= minimum.y ) {
            return;
        }

        auto &quad{ quads.push_back() };
        quad.mValue = value;
        TransformCorners( transform, minimum, maximum, quad.mPositions );
    }

    auto GatherActorQuads( const scene::World &world, const scene::Camera &camera, const eastl::function<core::u32( entt::entity )> &getValue,
        const eastl::function<core::u32( const rhi::TextureHandle & )> &getTexture, eastl::vector<ActorQuad> &quads ) -> void {
        MKT_BEGIN_PROFILER();
        quads.clear();

        const auto viewProjection{ camera.GetViewProjection() };
        const auto &registry{ world.GetRegistry() };

        // Sprites and tiles.
        eastl::vector<SpriteQuad> sprites{};
        GatherSpriteQuads( world, camera, sprites );

        for ( const auto &sprite: sprites ) {
            const auto value{ getValue( sprite.mEntity ) };

            if ( value == 0 ) {
                continue;
            }

            auto &quad{ quads.push_back() };
            quad.mUv = sprite.mUv;
            quad.mValue = value;
            quad.mTexture = getTexture( sprite.mTexture );
            GetSpriteCorners( sprite, viewProjection, quad.mPositions );
        }

        // World text, by the block its glyphs fill. Thick letters are meshes.
        text::TextLayout layout{};

        for ( const auto [entity, text, transform, tag]: registry.view<scene::TextComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto value{ tag.IsActive() && text.HasFont() && text.IsWorldText() && !text.IsExtruded() ? getValue( entity ) : 0u };

            if ( value == 0 ) {
                continue;
            }

            const auto codepoints{ text.GetUnicodeContents().GetCodePoints() };
            text::LayoutTextInto( *text.GetFont(), std::span<const text::CodePoint>{ codepoints.data(), codepoints.size() }, text.GetLayoutOptions(), layout, kMaxTextGlyphs );
            const auto *view{ text.GetCamera() ? text.GetCamera() : &camera };
            PushRectangle( view->GetViewProjection() * transform.GetWorldTransform(), layout.mMinimum, layout.mMaximum, value, quads );
        }

        // World canvases; their Y grows down.
        for ( const auto [entity, component, transform, tag]: registry.view<scene::CanvasComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto &canvas{ component.GetCanvas() };
            const auto value{ tag.IsActive() && !canvas.IsOverlay() ? getValue( entity ) : 0u };

            if ( value == 0 ) {
                continue;
            }

            const auto [width, height]{ camera.GetViewPort() };
            const auto *view{ canvas.GetCamera() ? canvas.GetCamera() : &camera };
            const auto scale{ canvas.GetWorldScale() };
            PushRectangle( view->GetViewProjection() * transform.GetWorldTransform() * glm::scale( core::float4x4{ 1.0f }, core::float3{ scale, -scale, 1.0f } ),
                core::float2{ 0.0f }, canvas.GetLayoutSize( { width, height } ), value, quads );
        }

        // UI documents on world panels.
        for ( const auto [entity, component, transform, tag]: registry.view<scene::UiDocumentComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const bool shown{ component.mSpace == scene::UiDocumentSpace::eWorld && component.mVisible && tag.IsActive() };

            if ( const auto value{ shown ? getValue( entity ) : 0u }; value != 0 ) {
                PushRectangle( viewProjection * ui::GetPanelModel( component, transform.GetWorldTransform() ),
                    core::float2{ 0.0f }, core::float2{ component.mResolution }, value, quads );
            }
        }
    }
}// namespace mikoto::renderer
