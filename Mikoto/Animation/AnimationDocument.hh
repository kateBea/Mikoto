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

#ifndef MIKOTO_ANIMATION_ANIMATION_DOCUMENT_HH
#define MIKOTO_ANIMATION_ANIMATION_DOCUMENT_HH

// What the animation assets that are YAML files share: reading, writing and keeping them.

#include <filesystem>
#include <string>

#include <EASTL/functional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <yaml-cpp/node/node.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::animation {

    /** Reads the file at @p path; an undefined node, reported, when that fails. */
    MKT_NODISCARD auto ReadDocument( const filesystem::Path &path, core::cstr key, core::i32 version ) -> YAML::Node;
    MKT_NODISCARD auto WriteDocument( const filesystem::Path &path, const YAML::Node &document ) -> bool;

    /** Paths inside a document are relative to its folder. */
    MKT_NODISCARD auto ToDocumentPath( const filesystem::Path &document, const filesystem::Path &path ) -> std::string;
    MKT_NODISCARD auto FromDocumentPath( const filesystem::Path &document, const std::string &path ) -> filesystem::Path;

    MKT_NODISCARD auto ToNode( const core::float2 &value ) -> YAML::Node;
    MKT_NODISCARD auto ToNode( const core::float3 &value ) -> YAML::Node;
    MKT_NODISCARD auto ToFloat2( const YAML::Node &node, const core::float2 &fallback = {} ) -> core::float2;
    MKT_NODISCARD auto ToFloat3( const YAML::Node &node, const core::float3 &fallback = {} ) -> core::float3;
    MKT_NODISCARD auto ToText( const YAML::Node &node ) -> eastl::string;

    /** The place of a name in @p names; 0 for a name it doesn't have. */
    template<typename Enum>
    MKT_NODISCARD auto ToEnum( const YAML::Node &node, const eastl::span<const core::cstr> names ) -> Enum {
        const auto text{ ToText( node ) };

        for ( core::usize index{}; index < names.size(); ++index ) {
            if ( text == names[index] ) {
                return static_cast<Enum>( index );
            }
        }

        return Enum{};
    }

    MKT_NODISCARD auto GetDocumentKey( const filesystem::Path &path ) -> std::string;

    /** The documents in use, one of each file, shared by every character that uses it. Main thread. */
    template<typename Document>
    class DocumentCache final {
    public:
        using Reader = eastl::shared_ptr<const Document> ( * )( const filesystem::Path &path );

        /** The document of @p path, read the first time; null when it can't be. */
        MKT_NODISCARD auto Find( const filesystem::Path &path, const Reader read ) -> eastl::shared_ptr<const Document> {
            if ( path.IsEmpty() ) {
                return nullptr;
            }

            const auto key{ GetDocumentKey( path ) };

            if ( const auto found{ mDocuments.find( key ) }; found != mDocuments.end() ) {
                return found->second;
            }

            auto document{ read( path ) };

            if ( document ) {
                mDocuments.emplace( key, document );
            }

            return document;
        }

        /** What @p path is from now on, whether the file says so yet or not. */
        auto Replace( const filesystem::Path &path, eastl::shared_ptr<const Document> document ) -> void {
            mDocuments[GetDocumentKey( path )] = eastl::move( document );
            ++mRevision;
        }

        /** Read the file again when it's next needed. */
        auto Forget( const filesystem::Path &path ) -> void {
            mDocuments.erase( GetDocumentKey( path ) );
            ++mRevision;
        }

        /** Goes up with every change, so users know to look again. */
        MKT_NODISCARD auto GetRevision() const -> core::u64 {
            return mRevision;
        }

    private:
        ankerl::unordered_dense::map<std::string, eastl::shared_ptr<const Document>> mDocuments{};
        core::u64 mRevision{ 1 };
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATION_DOCUMENT_HH
