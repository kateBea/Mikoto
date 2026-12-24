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
#include <EASTL/functional.h>

#include <Filesystem/Path.hh>
#include <Filesystem/SavedPath.hh>

#include <Material/Graph/MaterialNodeLibrary.hh>
#include <Material/Graph/MaterialPaths.hh>
#include <Material/Graph/MaterialValue.hh>

namespace mikoto::material::graph {
    using PathRewrite = eastl::function<std::string( const std::string & )>;

    // Node types whose Settings.Name is a file path.
    static constexpr eastl::array kPathNodes{ kFunctionCallNode, kCollectionScalarNode, kCollectionVectorNode };

    // Properties that are a file path: a texture's, and a cloud layer's model or volume.
    static constexpr eastl::array<std::string_view, 2> kPathProperties{ "TexturePath", "Asset" };

    static constexpr std::string_view kGraphProperty{ "Graph" };

    MKT_NODISCARD static auto IsTextureTypeName( const std::string &name ) -> bool {
        const auto view{ eastl::string_view{ name.c_str() } };
        return view == GetTypeName( ValueType::eTexture2D ) || view == GetTypeName( ValueType::eTextureCube );
    }

    static auto RewriteScalar( YAML::Node node, const PathRewrite &rewrite ) -> void {
        if ( node && node.IsScalar() && !node.as<std::string>().empty() ) {
            node = rewrite( node.as<std::string>() );
        }
    }

    static auto Walk( YAML::Node node, const PathRewrite &rewrite ) -> void;

    static auto RewriteProperty( const std::string &name, const YAML::Node &value, const PathRewrite &rewrite ) -> void {
        if ( value.IsMap() || value.IsSequence() ) {
            Walk( value, rewrite );
        }
        else if ( eastl::find( kPathProperties.begin(), kPathProperties.end(), name ) != kPathProperties.end() ) {
            RewriteScalar( value, rewrite );
        }
    }

    static auto Walk( YAML::Node node, const PathRewrite &rewrite ) -> void {
        if ( node.IsSequence() ) {
            for ( auto entry: node ) {
                Walk( entry, rewrite );
            }

            return;
        }

        if ( !node.IsMap() ) {
            return;
        }

        const auto type{ node["Type"] && node["Type"].IsScalar() ? node["Type"].as<std::string>() : std::string{} };

        // Typed values ( pin values, defaults ) keep the path in Data; parameter values in Value.
        if ( IsTextureTypeName( type ) ) {
            RewriteScalar( node["Data"], rewrite );
            RewriteScalar( node["Value"], rewrite );
        }

        for ( const auto pathNode: kPathNodes ) {
            if ( eastl::string_view{ type.c_str() } == pathNode && node["Settings"] ) {
                RewriteScalar( node["Settings"]["Name"], rewrite );
            }
        }

        for ( auto entry: node ) {
            RewriteProperty( entry.first.Scalar(), entry.second, rewrite );
        }
    }

    static auto RewriteGraph( YAML::Node graph, const PathRewrite &rewrite ) -> void {
        if ( graph ) {
            RewriteScalar( graph["Parent"], rewrite );
            Walk( graph, rewrite );
        }
    }

    static auto RewriteMaterial( YAML::Node properties, const PathRewrite &rewrite ) -> void {
        RewriteGraph( properties["Graph"], rewrite );

        for ( auto entry: properties ) {
            // The graph's paths are done; a second pass would take them for other files.
            if ( entry.first.Scalar() != kGraphProperty ) {
                RewriteProperty( entry.first.Scalar(), entry.second, rewrite );
            }
        }
    }

    static auto MakeRelativize( const std::filesystem::path &directory ) -> PathRewrite {
        return [directory]( const std::string &path ) {
            return filesystem::MakeSavedPath( std::filesystem::u8path( path ), directory );
        };
    }

    static auto MakeResolve( const std::filesystem::path &directory ) -> PathRewrite {
        return [directory]( const std::string &path ) {
            return std::string{ filesystem::Path{ filesystem::ResolveSavedPath( path, directory ) }.GetC_Str() };
        };
    }

    auto RelativizeGraphPaths( YAML::Node graph, const std::filesystem::path &directory ) -> void {
        RewriteGraph( graph, MakeRelativize( directory ) );
    }

    auto ResolveGraphPaths( YAML::Node graph, const std::filesystem::path &directory ) -> void {
        RewriteGraph( graph, MakeResolve( directory ) );
    }

    auto RelativizeMaterialPaths( YAML::Node properties, const std::filesystem::path &directory ) -> void {
        RewriteMaterial( properties, MakeRelativize( directory ) );
    }

    auto ResolveMaterialPaths( YAML::Node properties, const std::filesystem::path &directory ) -> void {
        RewriteMaterial( properties, MakeResolve( directory ) );
    }
}// namespace mikoto::material::graph
