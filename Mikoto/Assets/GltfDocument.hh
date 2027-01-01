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


#ifndef MIKOTO_ASSETS_GLTF_DOCUMENT_HH
#define MIKOTO_ASSETS_GLTF_DOCUMENT_HH

#include <cstddef>
#include <mutex>
#include <span>

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/glm_element_traits.hpp>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Types.hh>

#include <Filesystem/MappedFile.hh>
#include <Filesystem/Path.hh>

namespace mikoto::asset {

    /**
     * An open glTF file. Its buffers stay on disk and are read where they are used; compressed ones are unpacked then.
     * Any thread may read.
     * https://github.com/KhronosGroup/glTF/blob/main/extensions/2.0/Vendor/EXT_meshopt_compression/README.md
     */
    class GltfDocument final {
    public:
        using Bytes = eastl::vector<std::byte>;

        /** The bytes of a buffer view, good for as long as this lives. */
        struct View {
            std::span<const std::byte> mBytes{};
            eastl::shared_ptr<const Bytes> mUnpacked{}; /**< none for a view that isn't compressed */
        };

        explicit GltfDocument( const filesystem::Path &path );

        GltfDocument( const GltfDocument & ) = delete;
        auto operator=( const GltfDocument & ) -> GltfDocument & = delete;

        MKT_NODISCARD auto GetAsset() -> fastgltf::Asset & { return mAsset; }
        MKT_NODISCARD auto GetAsset() const -> const fastgltf::Asset & { return mAsset; }

        MKT_NODISCARD auto GetView( core::usize index ) const -> View;

        /** What the morph targets of a mesh are called; empty for files that don't say. */
        MKT_NODISCARD auto GetMorphNames( core::usize mesh ) const -> eastl::span<const eastl::string>;

        /** The contents of a whole buffer; empty for one that only stands for compressed data. */
        MKT_NODISCARD static auto GetBytes( const fastgltf::DataSource &source ) -> std::span<const std::byte>;

        ~GltfDocument() = default;

    private:
        // [Internal types]
        struct Unpacked {
            std::mutex mMutex{};
            eastl::weak_ptr<const Bytes> mBytes{};
        };

        // [Internal usage]
        auto ReadMorphNames( std::span<const std::byte> file ) -> void;
        MKT_NODISCARD auto Unpack( const fastgltf::CompressedBufferView &view ) const -> eastl::shared_ptr<const Bytes>;
        auto Keep( eastl::shared_ptr<const Bytes> bytes ) const -> void;

    private:
        eastl::vector<filesystem::MappedFile> mFiles{};
        fastgltf::Asset mAsset{};
        eastl::vector<eastl::vector<eastl::string>> mMorphNames{}; /**< by mesh */

        // Views in use are shared, and the last ones kept: many meshes may lie in one.
        eastl::unique_ptr<Unpacked[]> mUnpacked{};
        mutable std::mutex mKeptMutex{};
        mutable eastl::vector<eastl::shared_ptr<const Bytes>> mKept{};
    };

    /** Reads what accessors point to. Views it has read stay unpacked while it lives, so one for each mesh. One thread. */
    class GltfReader final {
    public:
        explicit GltfReader( const GltfDocument &document );

        /** Calls @p function with each value and its place, converted to @p Value: scaled, and with sparse values put in. */
        template<typename Value, typename Function>
        auto Read( const fastgltf::Accessor &accessor, Function &&function ) const -> void {
            Validate( accessor, fastgltf::ElementTraits<Value>::type );
            fastgltf::iterateAccessorWithIndex<Value>( mDocument.GetAsset(), accessor, function, *this );
        }

        template<typename Value>
        MKT_NODISCARD auto ReadAll( const fastgltf::Accessor &accessor ) const -> eastl::vector<Value> {
            eastl::vector<Value> values( accessor.count );
            Read<Value>( accessor, [&values]( const Value &value, const std::size_t index ) { values[index] = value; } );
            return values;
        }

        /** For fastgltf. */
        auto operator()( const fastgltf::Asset &asset, std::size_t view ) const -> std::span<const std::byte>;

    private:
        // [Internal usage]
        auto Validate( const fastgltf::Accessor &accessor, fastgltf::AccessorType type ) const -> void;

    private:
        const GltfDocument &mDocument;
        mutable eastl::vector<eastl::pair<core::usize, GltfDocument::View>> mViews{};
    };

    MKT_NODISCARD auto IsIndexComponentType( fastgltf::ComponentType type ) -> bool;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_GLTF_DOCUMENT_HH
