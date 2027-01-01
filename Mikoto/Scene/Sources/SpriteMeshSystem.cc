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

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/utility.h>

#include <glm/common.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Importer.hh>
#include <Assets/MeshFactory.hh>

#include <Core/Profiler.hh>

#include <Renderer/Core/LightUnits.hh>
#include <Renderer/Core/RenderSystem.hh>

#include <Scene/Component.hh>
#include <Scene/SpriteOutline.hh>
#include <Scene/Systems/RenderParts.hh>
#include <Scene/Systems/SpriteMeshSystem.hh>
#include <Scene/TilePictures.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    using namespace core;

    static constexpr f32 kLeastPixelsPerUnit{ 0.001f };

    // Sprites that lie in one plane are drawn by their depth, so each sorting order is a little in front of the one before.
    static constexpr f32 kOrderDistance{ 0.002f };

    // The edge of a frame belongs to its neighbor on the sheet as much as to itself. So many texels further in, it is its own.
    static constexpr f32 kTexelInset{ 0.01f };

    static constexpr i32 kBlockCells{ 32 };

    // Walls that nothing shows any more stay ready up to this many, for animations.
    static constexpr usize kMaxFrameWalls{ 256 };

    static constexpr i32 kCircleCorners{ 24 };
    static constexpr i32 kCapCorners{ 12 };

    auto SpriteMeshSystem::FrameKeyHash::operator()( const FrameKey &key ) const -> u64 {
        return ankerl::unordered_dense::hash<u64>{}( ankerl::unordered_dense::hash<const SpriteFrame *>{}( key.mFrame ) ^ key.mFlip );
    }

    auto SpriteMeshSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    auto SpriteMeshSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        // A server shows nothing.
        const auto *rendering{ renderer::RenderSystem::GetPtr() };

        if ( !rendering || !rendering->GetGpuDevice() ) {
            return;
        }

        UpdateSprites( frame.mWorld );
        UpdateMaps( frame.mWorld );
        UpdateCasters( frame.mWorld );
    }

    auto SpriteMeshSystem::OnClear( World & ) -> void {
        mSprites.clear();
        mMaps.clear();
        mCasters.clear();
        mFrameWalls.clear();
    }

    static auto RemoveParts( World &world, const auto &item ) -> void {
        if constexpr ( requires { item.mBlocks; } ) {
            for ( const auto &block: item.mBlocks ) {
                for ( const auto part: block.mParts ) {
                    world.DestroyRenderPart( part );
                }
            }
        }
        else {
            world.DestroyRenderPart( item.mPart );
        }
    }

    auto SpriteMeshSystem::OnActorDestroying( World &world, Actor &actor ) -> void {
        const auto remove{ [&]( auto &items ) {
            if ( const auto found{ items.find( actor.Get() ) }; found != items.end() ) {
                RemoveParts( world, found->second );
                items.erase( found );
            }
        } };

        remove( mSprites );
        remove( mMaps );
        remove( mCasters );
    }

    // Takes away what its actor no longer asks for.
    template<typename Items, typename Wanted>
    static auto RemoveUnwanted( World &world, Items &items, const Wanted &wanted ) -> void {
        for ( auto entry{ items.begin() }; entry != items.end(); ) {
            if ( world.GetRegistry().valid( entry->first ) && wanted.contains( entry->first ) ) {
                ++entry;
                continue;
            }

            RemoveParts( world, entry->second );
            entry = items.erase( entry );
        }
    }

    // Where a frame is on the sheet, for UVs from 0 to 1 with V down.
    static auto GetFrameUvs( const SpriteFrame &frame ) -> float4 {
        const auto inset{ float2{ frame.mUv.z - frame.mUv.x, frame.mUv.w - frame.mUv.y } / glm::max( frame.mPixels, float2{ 1.0f } ) * kTexelInset };
        return { frame.mUv.x + inset.x, frame.mUv.y + inset.y, frame.mUv.z - inset.x, frame.mUv.w - inset.y };
    }

    static auto GetSpriteRectangle( const SpriteRendererComponent &sprite, const SpriteFrame &frame ) -> float4 {
        const auto size{ frame.mPixels / glm::max( sprite.mPixelsPerUnit, kLeastPixelsPerUnit ) };
        const auto corner{ -sprite.mPivot * size };
        return { corner, corner + size };
    }

    // =================================================
    // Sprites
    // =================================================

    auto SpriteMeshSystem::UpdateSprites( World &world ) -> void {
        auto &registry{ world.GetRegistry() };

        // Collected first: parts are added to the storages that this view walks.
        ankerl::unordered_dense::map<entt::entity, LitSprite> wanted{};

        for ( const auto [entity, sprite, slot, playback]: registry.view<SpriteRendererComponent, SpriteSheetSlot, SpritePlayback>().each() ) {
            const auto &sheet{ slot.GetSheet() };
            const auto *frame{ sprite.mIsLit && sheet ? playback.GetFrame( sprite, *sheet ) : nullptr };
            const auto look{ sheet ? sprite.mLook.value_or( sheet->GetLook() ) : SpriteLook::eSmooth };
            const auto texture{ frame ? sheet->GetTexture( look ) : renderer::rhi::TextureHandle{} };

            if ( !texture ) {
                continue;
            }

            auto uvs{ GetFrameUvs( *frame ) };

            if ( sprite.mFlipX ) {
                eastl::swap( uvs.x, uvs.z );
            }

            if ( sprite.mFlipY ) {
                eastl::swap( uvs.y, uvs.w );
            }

            wanted[entity] = LitSprite{
                .mSurface = {
                    .mTexture = texture,
                    .mNormals = sheet->GetNormals(),
                    .mColor = sprite.mColor,
                    .mFlash = sprite.mFlash,
                    .mUvTransform = { uvs.z - uvs.x, uvs.w - uvs.y, uvs.x, uvs.y },
                    .mLook = look,
                },
                .mRectangle = GetSpriteRectangle( sprite, *frame ),
                .mOrder = sprite.mSortingOrder,
            };
        }

        RemoveUnwanted( world, mSprites, wanted );

        for ( const auto &[entity, sprite]: wanted ) {
            ShowSprite( world, entity, sprite );
        }
    }

    static auto MakeMaterial( const cstr name ) -> core::Ref<material::SurfaceMaterial> {
        material::SurfaceMaterialDescription description{
            .mName = name,
            .mAlphaMode = material::AlphaMode::eMask,
            .mDoubleSided = true,
            .mEmissionFollowsExposure = true,
        };

        // Paper, not plastic.
        description.mOpenPbr.mSpecular.mWeight = 0.0f;
        description.mOpenPbr.mSpecular.mRoughness = 1.0f;
        return asset::AssetRegistryService::Get()->CreateMaterial( description ).As<material::SurfaceMaterial>();
    }

    auto SpriteMeshSystem::ApplySurface( material::SurfaceMaterial &material, const Surface &surface ) -> void {
        auto parameters{ material.GetOpenPbr() };
        parameters.mBase.mWeight = 1.0f;
        parameters.mBase.mColor = float3{ surface.mColor };
        parameters.mGeometry.mOpacity = surface.mColor.a;
        parameters.mEmission.mColor = float3{ surface.mFlash };
        parameters.mEmission.mLuminance = renderer::ShaderToLuminance( surface.mFlash.a );
        material.SetOpenPbr( parameters );

        material.SetAlphaMode( surface.mColor.a < 1.0f ? material::AlphaMode::eBlend : material::AlphaMode::eMask );
        material.SetHardPixels( surface.mLook == SpriteLook::ePixels );
        material.SetUvTransform( surface.mUvTransform );
        material.SetTexture( material::MapType::eBaseColor, surface.mTexture );

        if ( surface.mNormals ) {
            material.SetTexture( material::MapType::eNormal, surface.mNormals );
        }
        else {
            material.RemoveTexture( material::MapType::eNormal );
        }
    }

    // One square from ( 0, 0 ) to ( 1, 1 ) that looks along +Z.
    static auto AddQuad( asset::MeshNodeDescription &node, const float4 &rectangle, const float4 &uvs, const TileTurn turn = {} ) -> void {
        static constexpr usize kCorners{ 4 };
        const auto first{ static_cast<u32>( node.mVertices.size() ) };
        const auto left{ turn.IsMirrored() ? uvs.z : uvs.x };
        const auto right{ turn.IsMirrored() ? uvs.x : uvs.z };

        // Both counterclockwise from the lower left. A picture that is turned clockwise starts at a later corner.
        const eastl::array<float2, kCorners> places{ float2{ rectangle.x, rectangle.y }, float2{ rectangle.z, rectangle.y }, float2{ rectangle.z, rectangle.w }, float2{ rectangle.x, rectangle.w } };
        const eastl::array<float2, kCorners> picture{ float2{ left, uvs.w }, float2{ right, uvs.w }, float2{ right, uvs.y }, float2{ left, uvs.y } };

        for ( usize corner{}; corner < kCorners; ++corner ) {
            auto &vertex{ node.mVertices.emplace_back() };
            vertex.mPosition = float3{ places[corner], 0.0f };
            vertex.mNormals = { 0.0f, 0.0f, 1.0f };
            vertex.mUv0 = picture[( corner + turn.GetQuarters() ) % kCorners];
        }

        for ( const auto corner: { 0u, 1u, 2u, 0u, 2u, 3u } ) {
            node.mIndices.push_back( first + corner );
        }
    }

    static auto MakeModel( const cstr name, asset::MeshNodeDescription node ) -> asset::ModelHandle {
        node.mName = name;
        eastl::vector<asset::MeshNodeDescription> nodes{};
        nodes.push_back( eastl::move( node ) );
        return asset::MeshFactory::Get()->CreateModel( name, eastl::move( nodes ) );
    }

    static auto MakeScale( const float3 &size ) -> float3x3 {
        return float3x3{ glm::scale( float4x4{ 1.0f }, size ) };
    }

    auto SpriteMeshSystem::AddPart( World &world, const entt::entity owner, const asset::ModelHandle &model, const material::MaterialHandle &material,
        const float2 &position, const float3 &size, const i32 order ) -> entt::entity {
        const auto part{ world.CreateRenderPart( owner, double3{ position, static_cast<f32>( order ) * kOrderDistance }, MakeScale( size ) ) };
        auto &registry{ world.GetRegistry() };

        // The material first: a mesh without one gets its model's.
        registry.emplace<MaterialComponent>( part, material );
        registry.emplace<MeshComponent>( part, model, 0 );
        return part;
    }

    auto SpriteMeshSystem::ShowSprite( World &world, const entt::entity owner, const LitSprite &wanted ) -> void {
        auto &sprite{ mSprites[owner] };
        const bool isNew{ !sprite.mMaterial };

        if ( isNew ) {
            sprite.mMaterial = MakeMaterial( "Sprite" );
        }

        if ( isNew || sprite.mSurface != wanted.mSurface ) {
            sprite.mSurface = wanted.mSurface;
            ApplySurface( *sprite.mMaterial, sprite.mSurface );
        }

        const float2 corner{ wanted.mRectangle };
        const float3 size{ float2{ wanted.mRectangle.z, wanted.mRectangle.w } - corner, 1.0f };
        auto &registry{ world.GetRegistry() };

        if ( isNew ) {
            if ( !mQuad ) {
                asset::MeshNodeDescription node{};
                AddQuad( node, { 0.0f, 0.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 1.0f, 1.0f } );
                mQuad = MakeModel( "Sprite", eastl::move( node ) );
            }

            sprite.mPart = AddPart( world, owner, mQuad, sprite.mMaterial, corner, size, wanted.mOrder );
        }
        else if ( sprite.mRectangle != wanted.mRectangle || sprite.mOrder != wanted.mOrder ) {
            registry.get<TransformComponent>( sprite.mPart ).SetLocalPose( double3{ corner, static_cast<f32>( wanted.mOrder ) * kOrderDistance }, MakeScale( size ) );
        }

        sprite.mRectangle = wanted.mRectangle;
        sprite.mOrder = wanted.mOrder;
        FollowOwner( registry.get<TagComponent>( owner ), registry.get<TagComponent>( sprite.mPart ) );
    }

    // =================================================
    // Tile maps
    // =================================================

    auto SpriteMeshSystem::UpdateMaps( World &world ) -> void {
        auto &registry{ world.GetRegistry() };
        ankerl::unordered_dense::map<entt::entity, eastl::pair<Surface, TileSource>> wanted{};

        for ( const auto [entity, tilemap, slot]: registry.view<TilemapComponent, TilemapSheetSlot>().each() ) {
            const auto sheet{ tilemap.mIsLit ? slot.GetSheet() : nullptr };
            const auto look{ sheet ? tilemap.mLook.value_or( sheet->GetLook() ) : SpriteLook::eSmooth };
            const auto texture{ sheet ? sheet->GetTexture( look ) : renderer::rhi::TextureHandle{} };

            if ( texture ) {
                wanted[entity] = {
                    Surface{ .mTexture = texture, .mNormals = sheet->GetNormals(), .mColor = tilemap.mColor, .mLook = look },
                    TileSource{ .mSheet = sheet, .mLegend = tilemap.mLegend, .mCellSize = tilemap.mCellSize, .mOrder = tilemap.mSortingOrder },
                };
            }
        }

        RemoveUnwanted( world, mMaps, wanted );

        for ( const auto &[entity, map]: wanted ) {
            ShowMap( world, entity, map.first, map.second );
        }
    }

    // What a cell shows, in one number: its frame, its layer and its turn. 0 is empty.
    static constexpr u32 kTurnBits{ 3 };
    static constexpr u32 kLayerBits{ 7 };

    auto SpriteMeshSystem::BuildBlocks( World &world, const entt::entity owner, LitMap &map ) -> void {
        MKT_BEGIN_PROFILER();

        // A copy, because parts are added to the storages meanwhile.
        const auto tilemap{ world.GetRegistry().get<TilemapComponent>( owner ) };
        const auto &sheet{ *map.mSource.mSheet };
        const TilePictures pictures{ tilemap, sheet };

        const auto getBlock{ []( const int2 &cell ) { return int2{ glm::floor( float2{ cell } / static_cast<f32>( kBlockCells ) ) }; } };
        const auto first{ getBlock( tilemap.mFirstCell ) };
        const auto last{ getBlock( tilemap.mFirstCell + int2{ tilemap.GetWidth(), tilemap.GetHeight() } - 1 ) };

        const auto removeParts{ [&world]( TileBlock &block ) {
            for ( const auto part: block.mParts ) {
                world.DestroyRenderPart( part );
            }

            block.mParts.clear();
        } };

        // Blocks that the map no longer reaches.
        eastl::erase_if( map.mBlocks, [&]( TileBlock &block ) {
            const bool isOutside{ block.mPlace.x < first.x || block.mPlace.y < first.y || block.mPlace.x > last.x || block.mPlace.y > last.y };

            if ( isOutside ) {
                removeParts( block );
            }

            return isOutside;
        } );

        const auto findLayer{ [&map]( const TileMotion &motion ) -> u32 {
            for ( u32 layer{}; layer < map.mLayers.size(); ++layer ) {
                if ( const auto &known{ map.mLayers[layer].mMotion }; known == motion || ( known.mPictures < 2 && motion.mPictures < 2 ) ) {
                    return layer;
                }
            }

            map.mLayers.push_back( { .mMotion = motion, .mMaterial = MakeMaterial( "Tiles" ) } );
            return static_cast<u32>( map.mLayers.size() ) - 1;
        } };

        for ( auto place{ first }; place.y <= last.y; ++place.y ) {
            for ( place.x = first.x; place.x <= last.x; ++place.x ) {
                eastl::vector<u32> cells{};
                cells.reserve( static_cast<usize>( kBlockCells * kBlockCells ) );

                for ( i32 index{}; index < kBlockCells * kBlockCells; ++index ) {
                    const auto cell{ place * kBlockCells + int2{ index % kBlockCells, index / kBlockCells } };
                    const auto [frame, tile, turn]{ pictures.Find( cell.x, cell.y ) };
                    const auto number{ frame ? static_cast<u32>( frame - sheet.GetFrames().data() ) + 1 : 0u };
                    cells.push_back( frame ? ( number << kLayerBits | findLayer( tile->mMotion ) ) << kTurnBits | turn.mValue : 0u );
                }

                auto block{ eastl::find_if( map.mBlocks.begin(), map.mBlocks.end(), [&place]( const TileBlock &entry ) { return entry.mPlace == place; } ) };

                if ( block == map.mBlocks.end() ) {
                    map.mBlocks.push_back( { .mPlace = place } );
                    block = map.mBlocks.end() - 1;
                }

                if ( block->mCells == cells ) {
                    continue;
                }

                removeParts( *block );
                eastl::vector<asset::MeshNodeDescription> nodes( map.mLayers.size() );

                for ( i32 index{}; index < static_cast<i32>( cells.size() ); ++index ) {
                    const auto value{ cells[static_cast<usize>( index )] };

                    if ( value == 0 ) {
                        continue;
                    }

                    const auto layer{ value >> kTurnBits & ( ( 1u << kLayerBits ) - 1 ) };
                    const auto &frame{ sheet.GetFrames()[( value >> ( kTurnBits + kLayerBits ) ) - 1] };
                    const auto corner{ float2{ place * kBlockCells + int2{ index % kBlockCells, index / kBlockCells } } * tilemap.mCellSize };
                    AddQuad( nodes[layer], { corner, corner + tilemap.mCellSize }, GetFrameUvs( frame ), { static_cast<u8>( value & ( ( 1u << kTurnBits ) - 1 ) ) } );
                }

                block->mCells = eastl::move( cells );

                for ( usize layer{}; layer < nodes.size(); ++layer ) {
                    if ( !nodes[layer].mVertices.empty() ) {
                        block->mParts.push_back( AddPart( world, owner, MakeModel( "Tiles", eastl::move( nodes[layer] ) ), map.mLayers[layer].mMaterial, {}, float3{ 1.0f }, map.mSource.mOrder ) );
                    }
                }
            }
        }
    }

    auto SpriteMeshSystem::ShowMap( World &world, const entt::entity owner, const Surface &surface, const TileSource &source ) -> void {
        auto &map{ mMaps[owner] };
        auto &registry{ world.GetRegistry() };
        const auto revision{ registry.get<TilemapComponent>( owner ).GetRevision() };
        const bool isOther{ map.mSource != source };

        if ( isOther ) {
            RemoveParts( world, map );
            map = { .mSource = source };
        }

        if ( isOther || map.mRevision != revision ) {
            map.mRevision = revision;
            BuildBlocks( world, owner, map );
        }

        // Every frame lies as far from its next picture, so the whole layer moves over the sheet.
        for ( auto &layer: map.mLayers ) {
            auto wanted{ surface };
            const auto offset{ GetMotionOffset( layer.mMotion, source.mSheet->GetFrames().front(), world.GetTime().mPreviewTime ) };
            wanted.mUvTransform = { 1.0f, 1.0f, offset };

            if ( layer.mSurface != wanted ) {
                layer.mSurface = wanted;
                ApplySurface( *layer.mMaterial, wanted );
            }
        }

        for ( const auto &block: map.mBlocks ) {
            for ( const auto part: block.mParts ) {
                FollowOwner( registry.get<TagComponent>( owner ), registry.get<TagComponent>( part ) );
            }
        }
    }

    // =================================================
    // Shadow casters
    // =================================================

    auto SpriteMeshSystem::UpdateCasters( World &world ) -> void {
        auto &registry{ world.GetRegistry() };
        ankerl::unordered_dense::map<entt::entity, CasterSource> wanted{};

        for ( const auto [entity, caster]: registry.view<ShadowCaster2DComponent>().each() ) {
            CasterSource source{ .mHeight = caster.mHeight };

            if ( const auto *sprite{ registry.try_get<SpriteRendererComponent>( entity ) } ) {
                const auto *slot{ registry.try_get<SpriteSheetSlot>( entity ) };
                const auto *playback{ registry.try_get<SpritePlayback>( entity ) };
                source.mSheet = slot ? slot->GetSheet() : nullptr;
                source.mFrame = source.mSheet && playback ? playback->GetFrame( *sprite, *source.mSheet ) : nullptr;

                if ( !source.mFrame ) {
                    continue;
                }

                source.mRectangle = GetSpriteRectangle( *sprite, *source.mFrame );
                source.mFlip = { sprite->mFlipX, sprite->mFlipY };
            }
            else {
                // The address tells one shape from another, and the revision what it was like.
                const auto read{ [&]<typename... Shapes>() {
                    const auto take{ [&]( const auto *shape ) {
                        if ( shape && !source.mShape ) {
                            source.mShape = shape;
                            source.mRevision = shape->GetRevision();
                        }
                    } };
                    ( take( registry.try_get<Shapes>( entity ) ), ... );
                } };
                read.template operator()<TilemapComponent, BoxCollider2DComponent, CircleCollider2DComponent, CapsuleCollider2DComponent, PolygonCollider2DComponent, EdgeCollider2DComponent>();

                if ( !source.mShape ) {
                    continue;
                }
            }

            wanted[entity] = source;
        }

        RemoveUnwanted( world, mCasters, wanted );

        for ( const auto &[entity, source]: wanted ) {
            ShowCaster( world, entity, source );
        }

        if ( mFrameWalls.size() > kMaxFrameWalls ) {
            mFrameWalls.clear();
        }
    }

    auto SpriteMeshSystem::GetFrameWalls( const CasterSource &source ) -> asset::ModelHandle {
        const FrameKey key{ .mFrame = source.mFrame, .mFlip = ( source.mFlip.x ? 1u : 0u ) | ( source.mFlip.y ? 2u : 0u ) };
        auto &walls{ mFrameWalls[key] };

        if ( !walls.mSheet ) {
            walls.mSheet = source.mSheet;
            const auto known{ source.mSheet->GetOutline( *source.mFrame ) };
            eastl::vector<OutlineEdge> outline{ known.begin(), known.end() };

            // A mirrored outline runs the other way round.
            for ( auto &[start, end]: outline ) {
                start = glm::mix( start, 1.0f - start, source.mFlip );
                end = glm::mix( end, 1.0f - end, source.mFlip );

                if ( source.mFlip.x != source.mFlip.y ) {
                    eastl::swap( start, end );
                }
            }

            walls.mModel = outline.empty() ? asset::ModelHandle::CreateEmpty() : MakeModel( "Shadow", MakeShadowWalls( outline ) );
        }

        return walls.mModel;
    }

    // The corners of a shape that is round at its ends, counterclockwise: two half circles, or a circle when they are in one place.
    static auto MakeRound( const float2 &center, const float2 &half, const f32 radius, const i32 corners ) -> eastl::vector<float2> {
        eastl::vector<float2> points{};
        const auto begin{ half.x > 0.0f ? -glm::half_pi<f32>() : 0.0f };

        for ( i32 index{}; index <= corners * 2 + 1; ++index ) {
            const bool isSecond{ index > corners };
            const auto step{ static_cast<f32>( isSecond ? index - 1 : index ) / static_cast<f32>( corners ) };
            const auto angle{ begin + step * glm::pi<f32>() };
            points.push_back( center + ( isSecond ? -half : half ) + float2{ glm::cos( angle ), glm::sin( angle ) } * radius );
        }

        return points;
    }

    auto SpriteMeshSystem::FindShape( const entt::registry &registry, const entt::entity owner ) -> eastl::vector<OutlineEdge> {
        if ( const auto *tilemap{ registry.try_get<TilemapComponent>( owner ) } ) {
            auto outline{ FindCellOutline( { tilemap->GetWidth(), tilemap->GetHeight() }, [tilemap]( const int2 &cell ) {
                const auto *legend{ tilemap->FindLegend( tilemap->GetTile( tilemap->mFirstCell.x + cell.x, tilemap->mFirstCell.y + cell.y ) ) };
                return legend && legend->mSolid;
            } ) };

            for ( auto &[start, end]: outline ) {
                start = ( start + float2{ tilemap->mFirstCell } ) * tilemap->mCellSize;
                end = ( end + float2{ tilemap->mFirstCell } ) * tilemap->mCellSize;
            }

            return outline;
        }

        eastl::vector<float2> corners{};

        if ( const auto *box{ registry.try_get<BoxCollider2DComponent>( owner ) } ) {
            const auto half{ box->GetSize() * 0.5f };

            for ( const auto &side: { float2{ -1.0f, -1.0f }, float2{ 1.0f, -1.0f }, float2{ 1.0f, 1.0f }, float2{ -1.0f, 1.0f } } ) {
                corners.push_back( box->GetOffset() + side * half );
            }
        }
        else if ( const auto *circle{ registry.try_get<CircleCollider2DComponent>( owner ) } ) {
            corners = MakeRound( circle->GetOffset(), {}, circle->GetRadius(), kCircleCorners / 2 );
        }
        else if ( const auto *capsule{ registry.try_get<CapsuleCollider2DComponent>( owner ) } ) {
            const auto size{ capsule->GetSize() };
            const auto radius{ glm::min( size.x, size.y ) * 0.5f };
            corners = MakeRound( capsule->GetOffset(), glm::max( size * 0.5f - radius, float2{ 0.0f } ), radius, kCapCorners );
        }
        else if ( const auto *polygon{ registry.try_get<PolygonCollider2DComponent>( owner ) } ) {
            corners = polygon->GetPoints();
            f32 area{};

            for ( usize index{}; index < corners.size(); ++index ) {
                const auto &next{ corners[( index + 1 ) % corners.size()] };
                area += corners[index].x * next.y - next.x * corners[index].y;
            }

            if ( area < 0.0f ) {
                eastl::reverse( corners.begin(), corners.end() );
            }

            for ( auto &corner: corners ) {
                corner += polygon->GetOffset();
            }
        }
        else if ( const auto *edge{ registry.try_get<EdgeCollider2DComponent>( owner ) } ) {
            // A line has no inside: it stops light from both sides.
            eastl::vector<OutlineEdge> outline{};
            const auto &points{ edge->GetPoints() };

            for ( usize index{}; index + ( edge->IsLoop() ? 0 : 1 ) < points.size(); ++index ) {
                const auto start{ points[index] + edge->GetOffset() };
                const auto end{ points[( index + 1 ) % points.size()] + edge->GetOffset() };
                outline.push_back( { start, end } );
                outline.push_back( { end, start } );
            }

            return outline;
        }

        return MakeOutline( corners );
    }

    auto SpriteMeshSystem::ShowCaster( World &world, const entt::entity owner, const CasterSource &source ) -> void {
        auto &caster{ mCasters[owner] };
        auto &registry{ world.GetRegistry() };

        if ( caster.mSource != source ) {
            world.DestroyRenderPart( caster.mPart );
            caster.mPart = entt::null;
            caster.mSource = source;
            asset::ModelHandle model{ asset::ModelHandle::CreateEmpty() };

            if ( source.mFrame ) {
                model = GetFrameWalls( source );
            }
            else if ( const auto outline{ FindShape( registry, owner ) }; !outline.empty() ) {
                model = MakeModel( "Shadow", MakeShadowWalls( outline ) );
            }

            if ( !model || source.mHeight <= 0.0f ) {
                return;
            }

            if ( !mWallMaterial ) {
                mWallMaterial = asset::AssetRegistryService::Get()->CreateMaterial( material::SurfaceMaterialDescription{ .mName = "Shadow" } );
            }

            // A frame's outline goes from 0 to 1, everything else is in metres already.
            const float2 corner{ source.mRectangle };
            const auto size{ source.mFrame ? float2{ source.mRectangle.z, source.mRectangle.w } - corner : float2{ 1.0f } };
            caster.mPart = AddPart( world, owner, model, mWallMaterial, corner, { size, source.mHeight }, 0 );
            registry.get<MeshComponent>( caster.mPart ).SetShadowOnly( true );
        }

        if ( caster.mPart != entt::null ) {
            FollowOwner( registry.get<TagComponent>( owner ), registry.get<TagComponent>( caster.mPart ) );
        }
    }
}// namespace mikoto::scene
