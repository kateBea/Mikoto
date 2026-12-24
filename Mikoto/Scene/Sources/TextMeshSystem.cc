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

#include <bit>

#include <EASTL/span.h>
#include <EASTL/utility.h>

#include <Assets/AssetRegistryService.hh>
#include <Assets/FontFactory.hh>
#include <Assets/MeshFactory.hh>

#include <Core/Profiler.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Component.hh>
#include <Scene/Systems/TextMeshSystem.hh>
#include <Scene/World.hh>

#include <Text/GlyphOutline.hh>
#include <Text/Utility.hh>

namespace mikoto::scene {

    // Letters nothing shows any more stay ready up to this many, for text that changes back and forth.
    static constexpr core::usize kMaxUnusedMeshes{ 256 };

    // The depth of letters without a bevel, in ems: their thickness is a scale, so one mesh serves every depth.
    static constexpr core::f32 kPlainDepth{ 1.0f };

    auto TextMeshSystem::LetterKeyHash::operator()( const LetterKey &key ) const -> core::u64 {
        core::u64 hash{ ankerl::unordered_dense::hash<const renderer::Font *>{}( key.mFont ) };

        for ( const auto value: { key.mGlyph, std::bit_cast<core::u32>( key.mDepth ), std::bit_cast<core::u32>( key.mBevel ) } ) {
            hash = ankerl::unordered_dense::hash<core::u64>{}( hash ^ value );
        }

        return hash;
    }

    auto TextMeshSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    auto TextMeshSystem::NeedsMeshes( const TextComponent &text ) -> bool {
        return text.HasFont() && text.IsWorldText() && ( text.IsExtruded() || text.IsCastingShadows() ) &&
               !text.GetContents().empty() && text.GetColor().a > 0.0f;
    }

    auto TextMeshSystem::MakeSource( const TextComponent &text ) -> Source {
        return Source{
            .mContents = text.GetContents(),
            .mFont = text.GetFontHandle(),
            .mLayout = text.GetLayoutOptions(),
            .mDepth = text.IsExtruded() ? text.GetDepth() : 0.0f,
            .mBevel = text.IsExtruded() ? text.GetBevel() : 0.0f,
            .mColor = text.GetColor(),
            .mFrontMaterial = text.GetFrontMaterial(),
            .mSideMaterial = text.GetSideMaterial(),
        };
    }

    // The text's actor decides what its letters are part of: seen, picked, captured.
    static auto FollowOwner( const TagComponent &owner, TagComponent &part ) -> void {
        if ( part.IsActive() != owner.IsActive() ) {
            part.SetActive( owner.IsActive() );
        }

        if ( part.IsStatic() != owner.IsStatic() ) {
            part.SetStatic( owner.IsStatic() );
        }

        if ( part.IsPickable() != owner.IsPickable() ) {
            part.SetPickable( owner.IsPickable() );
        }
    }

    auto TextMeshSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };

        // Collected first: making letters adds to the storages this view walks.
        eastl::vector<entt::entity> changed{};

        for ( const auto [entity, text, tag]: registry.view<TextComponent, TagComponent>().each() ) {
            if ( !NeedsMeshes( text ) ) {
                continue;
            }

            const auto found{ mLetters.find( entity ) };

            if ( found == mLetters.end() || found->second.mSource != MakeSource( text ) ) {
                changed.push_back( entity );
                continue;
            }

            for ( const auto part: found->second.mParts ) {
                FollowOwner( tag, registry.get<TagComponent>( part ) );
            }
        }

        // A text that lost its component, or no longer needs them.
        for ( auto entry{ mLetters.begin() }; entry != mLetters.end(); ) {
            const auto *text{ registry.valid( entry->first ) ? registry.try_get<TextComponent>( entry->first ) : nullptr };

            if ( text && NeedsMeshes( *text ) ) {
                ++entry;
                continue;
            }

            RemoveLetters( world, entry->second );
            entry = mLetters.erase( entry );
        }

        for ( const auto entity: changed ) {
            BuildLetters( world, entity, MakeSource( registry.get<TextComponent>( entity ) ) );
        }

        if ( !changed.empty() ) {
            DropUnusedMeshes();
        }
    }

    auto TextMeshSystem::OnClear( World & ) -> void {
        mLetters.clear();
        mMeshes.clear();
    }

    auto TextMeshSystem::OnActorDestroying( World &world, Actor &actor ) -> void {
        if ( const auto found{ mLetters.find( actor.Get() ) }; found != mLetters.end() ) {
            RemoveLetters( world, found->second );
            mLetters.erase( found );
        }
    }

    auto TextMeshSystem::RemoveLetters( World &world, Letters &letters ) -> void {
        for ( const auto part: letters.mParts ) {
            world.DestroyRenderPart( part );
        }

        for ( const auto &key: letters.mKeys ) {
            if ( const auto mesh{ mMeshes.find( key ) }; mesh != mMeshes.end() ) {
                --mesh->second.mUsers;
            }
        }

        letters = {};
    }

    auto TextMeshSystem::DropUnusedMeshes() -> void {
        core::usize unused{};

        for ( const auto &[key, mesh]: mMeshes ) {
            unused += mesh.mUsers == 0 ? 1 : 0;
        }

        if ( unused > kMaxUnusedMeshes ) {
            std::erase_if( mMeshes, []( const auto &entry ) {
                return entry.second.mUsers == 0;
            } );
        }
    }

    // The surface of letters without a material of their own.
    static auto MakePlainMaterial( const core::float4 &color, bool isDoubleSided ) -> material::MaterialHandle {
        material::SurfaceMaterialDescription description{
            .mName = "Text",
            .mAlphaMode = color.a < 1.0f ? material::AlphaMode::eBlend : material::AlphaMode::eOpaque,
            .mDoubleSided = isDoubleSided,
        };
        description.mOpenPbr.mBase.mColor = core::float3{ color };
        description.mOpenPbr.mGeometry.mOpacity = color.a;
        return asset::AssetRegistryService::Get()->CreateMaterial( description );
    }

    auto TextMeshSystem::BuildLetters( World &world, entt::entity owner, const Source &source ) -> void {
        MKT_BEGIN_PROFILER();

        auto &letters{ mLetters[owner] };
        RemoveLetters( world, letters );
        letters.mSource = source;

        const text::UnicodeString contents{ source.mContents };
        eastl::vector<core::u32> characters{};

        for ( const auto character: contents ) {
            characters.push_back( character.GetValue() );
        }

        auto &font{ *letters.mSource.mFont };
        asset::FontFactory::Get()->EnsureGlyphs( font, characters );

        const auto size{ source.mLayout.mSize };
        const bool isFlat{ source.mDepth <= 0.0f };
        const bool isBeveled{ source.mBevel > 0.0f };
        const auto layout{ text::LayoutText( font, contents, source.mLayout ) };
        eastl::vector<core::float2> positions{};

        for ( const auto &quad: layout.mGlyphs ) {
            const auto *glyph{ font.FindGlyph( quad.mKey ) };

            // Emoji are pictures; they stay flat.
            if ( !glyph || glyph->mImageType != renderer::GlyphImageType::eOutline ) {
                continue;
            }

            // The quad starts at the glyph's bounds, the mesh at its place on the baseline.
            positions.push_back( quad.mPosition - core::float2{ glyph->mBounds } * size );
            letters.mKeys.push_back( LetterKey{
                .mFont = &font,
                .mGlyph = quad.mKey,
                .mDepth = isFlat ? 0.0f : isBeveled ? source.mDepth / size : kPlainDepth,
                .mBevel = isBeveled ? source.mBevel / size : 0.0f,
            } );
        }

        AddMissingMeshes( letters.mSource, letters.mKeys );

        // A plain material is shared by the text's letters.
        material::MaterialHandle plain{};

        const auto choose{ [&]( const material::MaterialHandle &material ) {
            if ( material && !isFlat ) {
                return material;
            }

            if ( !plain ) {
                // Lights see a flat letter from either side; its opacity is the text's own affair.
                plain = MakePlainMaterial( isFlat ? core::float4{ 1.0f } : source.mColor, isFlat );
            }

            return plain;
        } };

        const core::float3 scale{ size, size, isFlat || isBeveled ? size : source.mDepth };
        auto &registry{ world.GetRegistry() };

        const auto addPart{ [&]( const LetterMesh &mesh, core::i32 node, const core::float2 &position, const material::MaterialHandle &material ) {
            if ( node < 0 ) {
                return;
            }

            const auto part{ world.CreateRenderPart( owner, core::double3{ position, 0.0 }, core::float3x3{ glm::scale( core::float4x4{ 1.0f }, scale ) } ) };

            // The material first: a mesh without one gets its model's.
            registry.emplace<MaterialComponent>( part, choose( material ) );
            registry.emplace<MeshComponent>( part, mesh.mModel, node ).SetShadowOnly( isFlat );
            letters.mParts.push_back( part );
        } };

        for ( core::usize index{}; index < letters.mKeys.size(); ++index ) {
            auto &mesh{ mMeshes[letters.mKeys[index]] };
            ++mesh.mUsers;
            addPart( mesh, mesh.mFront, positions[index], source.mFrontMaterial );
            addPart( mesh, mesh.mSides, positions[index], source.mSideMaterial );
        }
    }

    static auto MakeNode( const text::GlyphMeshPart &part ) -> asset::MeshNodeDescription {
        asset::MeshNodeDescription node{};
        node.mName = "Letter";
        node.mIndices = part.mIndices;
        node.mVertices.reserve( part.mVertices.size() );

        for ( const auto &source: part.mVertices ) {
            auto &vertex{ node.mVertices.emplace_back() };
            vertex.mPosition = source.mPosition;
            vertex.mNormals = source.mNormal;
            vertex.mUv0 = source.mUv;
        }

        return node;
    }

    auto TextMeshSystem::AddMissingMeshes( const Source &source, eastl::span<const LetterKey> keys ) -> void {
        auto font{ source.mFont };
        eastl::vector<asset::MeshNodeDescription> nodes{};
        eastl::vector<LetterKey> added{};

        const auto addNode{ [&]( const text::GlyphMeshPart &part ) -> core::i32 {
            if ( part.mIndices.empty() ) {
                return -1;
            }

            nodes.push_back( MakeNode( part ) );
            return static_cast<core::i32>( nodes.size() ) - 1;
        } };

        for ( const auto &key: keys ) {
            const auto [entry, isNew]{ mMeshes.try_emplace( key ) };

            if ( !isNew ) {
                continue;
            }

            const auto outline{ asset::FontFactory::Get()->GetOutline( *font, key.mGlyph ) };
            const auto mesh{ text::BuildGlyphMesh( outline, { .mDepth = key.mDepth, .mBevel = key.mBevel } ) };
            entry->second.mFont = font;
            entry->second.mFront = addNode( mesh.mFront );
            entry->second.mSides = addNode( mesh.mSides );
            added.push_back( key );
        }

        if ( nodes.empty() ) {
            return;
        }

        const auto model{ asset::MeshFactory::Get()->CreateModel( "Letters", eastl::move( nodes ) ) };

        for ( const auto &key: added ) {
            mMeshes[key].mModel = model;
        }
    }
}// namespace mikoto::scene
