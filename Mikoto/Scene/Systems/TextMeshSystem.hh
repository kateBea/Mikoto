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

#ifndef MIKOTO_SCENE_SYSTEMS_TEXT_MESH_SYSTEM_HH
#define MIKOTO_SCENE_SYSTEMS_TEXT_MESH_SYSTEM_HH

#include <ankerl/unordered_dense.h>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <entt/entt.hpp>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/Material.hh>

#include <Graphics/Modules/Gui/Font.hh>

#include <Scene/WorldSystem.hh>

#include <Text/TextLayout.hh>

namespace mikoto::scene {

    class TagComponent;
    class TextComponent;

    /**
     * Makes the letters of world text solid: thick ones ( TextComponent::SetDepth ) as meshes, and flat ones that
     * cast shadows as meshes only lights see, since the letters themselves are drawn from their curves.
     * Every letter is a render part of the text's actor ( World::CreateRenderPart ); equal letters share a mesh.
     * Parts are made again when the text changes, before the frame's transforms are computed.
     */
    class TextMeshSystem final : public WorldSystem {
    public:
        auto Update( WorldFrame &frame ) -> void override;

        auto OnClear( World &world ) -> void override;
        auto OnActorDestroying( World &world, Actor &actor ) -> void override;

        MKT_NODISCARD auto GetPhase() const -> WorldPhase override;

    private:
        // [Internal types]
        struct LetterKey {
            const graphics::Font *mFont{};
            core::u32 mGlyph{};

            // In ems.
            core::f32 mDepth{};
            core::f32 mBevel{};

            auto operator==( const LetterKey & ) const -> bool = default;
        };

        struct LetterKeyHash {
            MKT_NODISCARD auto operator()( const LetterKey &key ) const -> core::u64;
        };

        // Where a letter's mesh is: nodes of a model made for all the letters a text was first to need.
        struct LetterMesh {
            asset::ModelHandle mModel{};
            graphics::FontHandle mFont{};// keeps the key's font alive
            core::i32 mFront{ -1 };
            core::i32 mSides{ -1 };
            core::u32 mUsers{};
        };

        // What the parts of a text were made from.
        struct Source {
            eastl::string mContents{};
            graphics::FontHandle mFont{};
            text::LayoutOptions mLayout{};
            core::f32 mDepth{};
            core::f32 mBevel{};
            core::float4 mColor{};
            material::MaterialHandle mFrontMaterial{};
            material::MaterialHandle mSideMaterial{};

            auto operator==( const Source & ) const -> bool = default;
        };

        struct Letters {
            Source mSource{};
            eastl::vector<entt::entity> mParts{};
            eastl::vector<LetterKey> mKeys{};
        };

    private:
        // [Internal usage]
        auto BuildLetters( World &world, entt::entity owner, const Source &source ) -> void;
        auto AddMissingMeshes( const Source &source, eastl::span<const LetterKey> keys ) -> void;

        auto RemoveLetters( World &world, Letters &letters ) -> void;
        auto DropUnusedMeshes() -> void;

        // False for text that is drawn flat and casts nothing.
        MKT_NODISCARD static auto NeedsMeshes( const TextComponent &text ) -> bool;
        MKT_NODISCARD static auto MakeSource( const TextComponent &text ) -> Source;

    private:
        ankerl::unordered_dense::map<entt::entity, Letters> mLetters{};
        ankerl::unordered_dense::map<LetterKey, LetterMesh, LetterKeyHash> mMeshes{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SYSTEMS_TEXT_MESH_SYSTEM_HH
