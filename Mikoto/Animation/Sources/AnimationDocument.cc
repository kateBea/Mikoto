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

#include <fstream>

#include <yaml-cpp/yaml.h>

#include <Animation/AnimationDocument.hh>

#include <Filesystem/SavedPath.hh>

#include <Logging/Logger.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static auto ToUtf8( const std::filesystem::path &path ) -> std::string {
        const auto text{ path.generic_u8string() };
        return { text.begin(), text.end() };
    }

    static auto GetFolder( const filesystem::Path &document ) -> std::filesystem::path {
        return document.GetPathTyped<std::filesystem::path>().parent_path();
    }

    auto ReadDocument( const filesystem::Path &path, const cstr key, const i32 version ) -> YAML::Node {
        const auto file{ path.GetPathTyped<std::filesystem::path>() };
        std::ifstream stream{ file, std::ios::binary };

        if ( !stream ) {
            return YAML::Node{ YAML::NodeType::Undefined };
        }

        try {
            auto document{ YAML::Load( stream ) };

            if ( document[key].as<i32>( 0 ) == version ) {
                return document;
            }

            MKT_CORE_LOGGER_WARN( "'{}' has an unknown version.", path.GetC_Str() );
        } catch ( const YAML::Exception &exception ) {
            MKT_CORE_LOGGER_WARN( "'{}' cannot be read: {}", path.GetC_Str(), exception.what() );
        }

        return YAML::Node{ YAML::NodeType::Undefined };
    }

    auto WriteDocument( const filesystem::Path &path, const YAML::Node &document ) -> bool {
        YAML::Emitter emitter{};
        emitter << document;

        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream << emitter.c_str() << '\n';
        return static_cast<bool>( stream );
    }

    auto ToDocumentPath( const filesystem::Path &document, const filesystem::Path &path ) -> std::string {
        return path.IsEmpty() ? std::string{} : filesystem::MakeSavedPath( path.GetPathTyped<std::filesystem::path>(), GetFolder( document ) );
    }

    auto FromDocumentPath( const filesystem::Path &document, const std::string &path ) -> filesystem::Path {
        return filesystem::Path{ filesystem::ResolveSavedPath( path, GetFolder( document ) ) };
    }

    auto GetDocumentKey( const filesystem::Path &path ) -> std::string {
        return ToUtf8( path.GetPathTyped<std::filesystem::path>().lexically_normal() );
    }

    auto ToNode( const float2 &value ) -> YAML::Node {
        YAML::Node node{};
        node.push_back( value.x );
        node.push_back( value.y );
        node.SetStyle( YAML::EmitterStyle::Flow );
        return node;
    }

    auto ToNode( const float3 &value ) -> YAML::Node {
        YAML::Node node{ ToNode( float2{ value } ) };
        node.push_back( value.z );
        return node;
    }

    auto ToFloat2( const YAML::Node &node, const float2 &fallback ) -> float2 {
        return node && node.IsSequence() && node.size() == 2 ? float2{ node[0].as<f32>( 0.0f ), node[1].as<f32>( 0.0f ) } : fallback;
    }

    auto ToFloat3( const YAML::Node &node, const float3 &fallback ) -> float3 {
        return node && node.IsSequence() && node.size() == 3 ? float3{ node[0].as<f32>( 0.0f ), node[1].as<f32>( 0.0f ), node[2].as<f32>( 0.0f ) } : fallback;
    }

    auto ToText( const YAML::Node &node ) -> eastl::string {
        return node && node.IsScalar() ? eastl::string{ node.Scalar().c_str() } : eastl::string{};
    }
}// namespace mikoto::animation
