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


#include <filesystem>
#include <variant>

#include <EASTL/algorithm.h>

#include <meshoptimizer.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Assets/GltfDocument.hh>

namespace mikoto::asset {

    using namespace core;

    // What is kept of unpacked views that nobody uses at the moment.
    static constexpr usize kKeptBytes{ usize{ 256 } << 20 };

    // Those the importer handles. Files that need another are refused.
    static constexpr auto kExtensions{ fastgltf::Extensions::KHR_texture_transform |
                                       fastgltf::Extensions::KHR_lights_punctual |
                                       fastgltf::Extensions::KHR_materials_unlit |
                                       fastgltf::Extensions::KHR_materials_clearcoat |
                                       fastgltf::Extensions::KHR_materials_iridescence |
                                       fastgltf::Extensions::KHR_materials_sheen |
                                       fastgltf::Extensions::KHR_materials_specular |
                                       fastgltf::Extensions::KHR_materials_ior |
                                       fastgltf::Extensions::KHR_materials_transmission |
                                       fastgltf::Extensions::KHR_materials_volume |
                                       fastgltf::Extensions::KHR_materials_dispersion |
                                       fastgltf::Extensions::KHR_materials_diffuse_transmission |
                                       fastgltf::Extensions::KHR_materials_anisotropy |
                                       fastgltf::Extensions::KHR_materials_emissive_strength |
                                       fastgltf::Extensions::KHR_materials_pbrSpecularGlossiness |
                                       fastgltf::Extensions::KHR_mesh_quantization |
                                       fastgltf::Extensions::KHR_meshopt_compression |
                                       fastgltf::Extensions::EXT_meshopt_compression |
                                       fastgltf::Extensions::EXT_mesh_gpu_instancing };

    GltfDocument::GltfDocument( const filesystem::Path &path ) {
        MKT_BEGIN_PROFILER();

        const auto directory{ path.GetDirectory().GetPathTyped<std::filesystem::path>() };
        fastgltf::Parser parser{ kExtensions };
        auto data{ fastgltf::GltfDataBuffer::FromPath( path.GetPathTyped<std::filesystem::path>() ) };

        if ( data.error() != fastgltf::Error::None ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot read glTF document: {}", fastgltf::getErrorMessage( data.error() ) ) );
        }

        auto parsed{ parser.loadGltf( data.get(), directory ) };

        if ( parsed.error() != fastgltf::Error::None ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "fastgltf: {}", fastgltf::getErrorMessage( parsed.error() ) ) );
        }

        mAsset = std::move( parsed.get() );
        mUnpacked = eastl::make_unique<Unpacked[]>( mAsset.bufferViews.size() );

        for ( auto &buffer: mAsset.buffers ) {
            const auto *source{ std::get_if<fastgltf::sources::URI>( &buffer.data ) };

            if ( source == nullptr ) {
                continue;
            }

            if ( !source->uri->isLocalPath() ) {
                MKT_THROW_RUNTIME_ERROR( "glTF buffers have to be files on this computer." );
            }

            const auto name{ source->uri->fspath() };
            const auto &file{ mFiles.emplace_back( filesystem::Path{ directory / name } ) };
            const auto bytes{ file.GetBytes() };

            if ( bytes.size() < buffer.byteLength ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "A buffer of the glTF file is missing or too short: {}", filesystem::Path{ name }.GetC_Str() ) );
            }

            buffer.data = fastgltf::sources::ByteView{
                .bytes = { reinterpret_cast<const std::byte *>( bytes.data() ), buffer.byteLength },
                .mimeType = fastgltf::MimeType::GltfBuffer,
            };
        }
    }

    auto GltfDocument::GetBytes( const fastgltf::DataSource &source ) -> std::span<const std::byte> {
        return std::visit( []( const auto &data ) -> std::span<const std::byte> {
            if constexpr ( requires { data.bytes; } ) {
                return { data.bytes.data(), data.bytes.size() };
            }

            return {};
        }, source );
    }

    auto GltfDocument::GetView( const usize index ) const -> View {
        const auto &view{ mAsset.bufferViews.at( index ) };

        if ( view.meshoptCompression ) {
            auto &unpacked{ mUnpacked[index] };
            const std::lock_guard lock{ unpacked.mMutex };
            auto bytes{ unpacked.mBytes.lock() };

            if ( !bytes ) {
                bytes = Unpack( *view.meshoptCompression );
                unpacked.mBytes = bytes;
                Keep( bytes );
            }

            if ( view.byteLength > bytes->size() ) {
                MKT_THROW_RUNTIME_ERROR( "A compressed glTF buffer view holds less than it should." );
            }

            return View{ .mBytes = { bytes->data(), view.byteLength }, .mUnpacked = bytes };
        }

        const auto bytes{ GetBytes( mAsset.buffers.at( view.bufferIndex ).data ) };

        if ( view.byteOffset > bytes.size() || view.byteLength > bytes.size() - view.byteOffset ) {
            MKT_THROW_RUNTIME_ERROR( "glTF buffer view exceeds its loaded buffer." );
        }

        return View{ .mBytes = bytes.subspan( view.byteOffset, view.byteLength ) };
    }

    auto GltfDocument::Unpack( const fastgltf::CompressedBufferView &view ) const -> eastl::shared_ptr<const Bytes> {
        MKT_BEGIN_PROFILER();

        const auto buffer{ GetBytes( mAsset.buffers.at( view.bufferIndex ).data ) };
        const bool isTriangles{ view.mode == fastgltf::MeshoptCompressionMode::Triangles };
        const bool isIndices{ isTriangles || view.mode == fastgltf::MeshoptCompressionMode::Indices };

        // What meshoptimizer takes for granted.
        const bool isValid{ view.byteOffset <= buffer.size() && view.byteLength <= buffer.size() - view.byteOffset &&
                            ( isIndices ? view.byteStride == sizeof( u16 ) || view.byteStride == sizeof( u32 ) : view.byteStride > 0 && view.byteStride <= 256 && view.byteStride % 4 == 0 ) &&
                            ( !isTriangles || view.count % 3 == 0 ) };

        if ( !isValid ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid compressed glTF buffer view." );
        }

        const auto *source{ reinterpret_cast<const unsigned char *>( buffer.data() + view.byteOffset ) };
        auto bytes{ eastl::make_shared<Bytes>( view.count * view.byteStride ) };
        int error{};

        if ( isTriangles ) {
            error = meshopt_decodeIndexBuffer( bytes->data(), view.count, view.byteStride, source, view.byteLength );
        }
        else if ( isIndices ) {
            error = meshopt_decodeIndexSequence( bytes->data(), view.count, view.byteStride, source, view.byteLength );
        }
        else {
            error = meshopt_decodeVertexBuffer( bytes->data(), view.count, view.byteStride, source, view.byteLength );
        }

        if ( error != 0 ) {
            MKT_THROW_RUNTIME_ERROR( "A compressed glTF buffer view is damaged." );
        }

        switch ( view.filter ) {
            case fastgltf::MeshoptCompressionFilter::None:
                break;
            case fastgltf::MeshoptCompressionFilter::Octahedral:
                meshopt_decodeFilterOct( bytes->data(), view.count, view.byteStride );
                break;
            case fastgltf::MeshoptCompressionFilter::Quaternion:
                meshopt_decodeFilterQuat( bytes->data(), view.count, view.byteStride );
                break;
            case fastgltf::MeshoptCompressionFilter::Exponential:
                meshopt_decodeFilterExp( bytes->data(), view.count, view.byteStride );
                break;
            case fastgltf::MeshoptCompressionFilter::Color:
                meshopt_decodeFilterColor( bytes->data(), view.count, view.byteStride );
                break;
        }

        return bytes;
    }

    // The oldest go first. A view larger than all that is kept only lives as long as someone reads it.
    auto GltfDocument::Keep( eastl::shared_ptr<const Bytes> bytes ) const -> void {
        if ( bytes->size() > kKeptBytes ) {
            return;
        }

        const std::lock_guard lock{ mKeptMutex };
        mKept.push_back( eastl::move( bytes ) );
        usize total{};

        for ( const auto &kept: mKept ) {
            total += kept->size();
        }

        usize dropped{};

        while ( total > kKeptBytes ) {
            total -= mKept[dropped++]->size();
        }

        mKept.erase( mKept.begin(), mKept.begin() + static_cast<std::ptrdiff_t>( dropped ) );
    }

    GltfReader::GltfReader( const GltfDocument &document )
        : mDocument{ document } {
    }

    auto GltfReader::operator()( const fastgltf::Asset &, const std::size_t view ) const -> std::span<const std::byte> {
        const auto found{ eastl::find_if( mViews.begin(), mViews.end(), [view]( const auto &entry ) { return entry.first == view; } ) };
        return found != mViews.end() ? found->second.mBytes : mViews.emplace_back( view, mDocument.GetView( view ) ).second.mBytes;
    }

    // fastgltf checks the bounds of the accessor itself; views that aren't loaded and sparse values are left to us.
    auto GltfReader::Validate( const fastgltf::Accessor &accessor, const fastgltf::AccessorType type ) const -> void {
        const auto &asset{ mDocument.GetAsset() };

        if ( accessor.type != type || fastgltf::validateAccessorBounds( asset, accessor ) != fastgltf::Error::None ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid glTF accessor type or bounds." );
        }

        if ( accessor.bufferViewIndex ) {
            static_cast<void>( ( *this )( asset, *accessor.bufferViewIndex ) );
        }

        if ( const auto &sparse{ accessor.sparse } ) {
            const auto fits{ [&]( const usize view, const usize offset, const usize stride ) {
                const auto bytes{ ( *this )( asset, view ) };
                return stride != 0 && offset <= bytes.size() && sparse->count <= ( bytes.size() - offset ) / stride;
            } };

            if ( sparse->count > accessor.count || !IsIndexComponentType( sparse->indexComponentType ) ||
                 !fits( sparse->indicesBufferView, sparse->indicesByteOffset, fastgltf::getComponentByteSize( sparse->indexComponentType ) ) ||
                 !fits( sparse->valuesBufferView, sparse->valuesByteOffset, fastgltf::getElementByteSize( type, accessor.componentType ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid glTF sparse accessor bounds." );
            }
        }
    }

    auto IsIndexComponentType( const fastgltf::ComponentType type ) -> bool {
        return type == fastgltf::ComponentType::UnsignedByte ||
               type == fastgltf::ComponentType::UnsignedShort ||
               type == fastgltf::ComponentType::UnsignedInt;
    }
}// namespace mikoto::asset
