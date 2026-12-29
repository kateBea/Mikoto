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

#include <string>

#include <EASTL/algorithm.h>

#include <Core/YamlParser.hh>

#include <Scene/TagsAndLayers.hh>

namespace mikoto::scene {

    // The built-in layers' names, by layer.
    static constexpr eastl::array<eastl::string_view, kFirstUserLayer> kBuiltInLayers{ "Default", "Ignore Raycast" };

    // The tags a new project starts with ( Unity's, without EditorOnly, which strips actors from builds ).
    static constexpr eastl::array<eastl::string_view, 5> kDefaultTags{ "Player", "MainCamera", "Respawn", "Finish", "GameController" };

    auto TagsAndLayers::HasTag( const eastl::string_view tag ) const -> bool {
        return tag == kUntagged || eastl::find( mTags.begin(), mTags.end(), tag ) != mTags.end();
    }

    auto TagsAndLayers::FindLayer( const eastl::string_view name ) const -> core::i32 {
        if ( name.empty() ) {
            return -1;
        }

        for ( core::u32 layer{}; layer < kLayerCount; ++layer ) {
            if ( mLayers[layer] == name ) {
                return core::as<core::i32>( layer );
            }
        }

        return -1;
    }

    auto TagsAndLayers::Normalize() -> void {
        for ( core::u32 layer{}; layer < kFirstUserLayer; ++layer ) {
            mLayers[layer] = kBuiltInLayers[layer];
        }

        eastl::vector<eastl::string> tags{};

        for ( auto &tag: mTags ) {
            if ( !tag.empty() && tag != kUntagged && eastl::find( tags.begin(), tags.end(), tag ) == tags.end() ) {
                tags.push_back( eastl::move( tag ) );
            }
        }

        mTags = eastl::move( tags );
    }

    // Tags as a list; layers as a map of the named user layers, by number; the pairs of layers
    // that pass through each other as a list of two numbers each.
    auto TagsAndLayers::Serialize( yaml::Emitter &out ) const -> void {
        out << yaml::kBeginMap;
        out << yaml::kKey << "Tags" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &tag: mTags ) {
            out << tag.c_str();
        }

        out << yaml::kEndSequence;
        out << yaml::kKey << "Layers" << yaml::kValue << yaml::kBeginMap;

        for ( core::u32 layer{ kFirstUserLayer }; layer < kLayerCount; ++layer ) {
            if ( !mLayers[layer].empty() ) {
                out << yaml::kKey << layer << yaml::kValue << mLayers[layer].c_str();
            }
        }

        out << yaml::kEndMap;

        if ( mCollisions != MakeAllLayerCollisions() ) {
            out << yaml::kKey << "IgnoredCollisions" << yaml::kValue << yaml::kBeginSequence;

            for ( core::u32 a{}; a < kLayerCount; ++a ) {
                for ( auto b{ a }; b < kLayerCount; ++b ) {
                    if ( !DoLayersCollide( mCollisions, a, b ) ) {
                        out << yaml::kFlow << yaml::kBeginSequence << a << b << yaml::kEndSequence;
                    }
                }
            }

            out << yaml::kEndSequence;
        }

        out << yaml::kEndMap;
    }

    auto TagsAndLayers::Deserialize( const yaml::Node &node ) -> TagsAndLayers {
        TagsAndLayers table{};

        if ( const auto tags{ node["Tags"] }; tags && tags.IsSequence() ) {
            for ( const auto &tag: tags ) {
                table.mTags.push_back( tag.as<std::string>( "" ).c_str() );
            }
        }

        if ( const auto layers{ node["Layers"] }; layers && layers.IsMap() ) {
            for ( const auto &entry: layers ) {
                const auto layer{ entry.first.as<core::u32>( kLayerCount ) };

                if ( layer >= kFirstUserLayer && layer < kLayerCount ) {
                    table.mLayers[layer] = entry.second.as<std::string>( "" ).c_str();
                }
            }
        }

        for ( const auto &pair: node["IgnoredCollisions"] ) {
            const auto a{ pair[0].as<core::u32>( kLayerCount ) };
            const auto b{ pair[1].as<core::u32>( kLayerCount ) };

            if ( a < kLayerCount && b < kLayerCount ) {
                SetLayersCollide( table.mCollisions, a, b, false );
            }
        }

        table.Normalize();
        return table;
    }

    auto MakeDefaultTagsAndLayers() -> TagsAndLayers {
        TagsAndLayers table{};

        for ( const auto tag: kDefaultTags ) {
            table.mTags.emplace_back( tag );
        }

        table.Normalize();
        return table;
    }

    // Engine thread only, like the script API that reads it.
    static auto ProjectTable() -> TagsAndLayers & {
        static TagsAndLayers table{ MakeDefaultTagsAndLayers() };
        return table;
    }

    auto ProjectTagsAndLayers::Set( const TagsAndLayers &table ) -> void {
        ProjectTable() = table;
        ProjectTable().Normalize();
    }

    auto ProjectTagsAndLayers::Get() -> const TagsAndLayers & {
        return ProjectTable();
    }
}// namespace mikoto::scene
