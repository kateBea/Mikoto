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


#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <algorithm>
#include <functional>
#include <type_traits>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <meshoptimizer.h>

#include <zstd.h>

#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/memory/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Animation/Skeleton.hh>
#include <Animation/SkinnedAnimation.hh>
#include <Animation/SkinningPalette.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/FileSystem.hh>
#include <Filesystem/MappedFile.hh>

#include <Assets/ModelCook.hh>
#include <Assets/Utility.hh>

namespace mikoto::asset {

    // 64-bit FNV-1a, used for the key and the input stamps.
    static constexpr core::u64 kCookHashOffset{ 14695981039346656037ull };
    static constexpr core::u64 kCookHashPrime{ 1099511628211ull };

    // "MKMC" read as a little-endian integer.
    static constexpr core::u32 kModelCookMagic{ 0x434D4B4Du };

    struct CookedModelHeader {
        core::u32 mMagic{};
        core::u32 mVersion{};
        core::u64 mKey{};
        core::u64 mPayloadBytes{};// before compression
    };

    // Reading must stay quicker than importing; higher levels shrink a cook by a few percent more.
    static constexpr int kCookCompressionLevel{ 3 };

    // More vertices than one encoded byte ever stands for.
    static constexpr core::usize kVerticesPerByte{ 256 };

    // What meshoptimizer's codec takes.
    static_assert( sizeof( VertexDescription_Std430Alignment ) <= 256 && sizeof( VertexDescription_Std430Alignment ) % 4 == 0 );

    static auto HashBytes( core::u64 hash, const void* data, const core::usize size ) -> core::u64 {
        const auto* bytes{ static_cast<const core::ubyte*>( data ) };

        for ( core::usize index{}; index < size; ++index ) {
            hash = ( hash ^ bytes[index] ) * kCookHashPrime;
        }

        return hash;
    }

    template<typename T>
    static auto HashValue( const core::u64 hash, const T& value ) -> core::u64 {
        static_assert( std::is_trivially_copyable_v<T> );
        return HashBytes( hash, &value, sizeof( T ) );
    }

    // Size and modification time stand for a file's contents, as build systems do.
    static auto StampFile( const eastl::string& key ) -> core::u64 {
        const auto file{ filesystem::CacheDirectories::Resolve( key ).GetPathTyped<std::filesystem::path>() };
        std::error_code error{};

        const auto size{ std::filesystem::file_size( file, error ) };
        auto hash{ HashValue( kCookHashOffset, error ? core::u64{} : static_cast<core::u64>( size ) ) };

        const auto time{ std::filesystem::last_write_time( file, error ) };
        return HashValue( hash, error ? core::i64{} : static_cast<core::i64>( time.time_since_epoch().count() ) );
    }

    // A size change of a type written as raw bytes changes the layout of every cook.
    static auto HashCookedLayout( const core::u64 hash ) -> core::u64 {
        constexpr core::usize sizes[]{
            sizeof( VertexDescription_Std430Alignment ),
            sizeof( animation::SkinJointBinding ),
            sizeof( renderer::MeshletStreams ),
            sizeof( renderer::MeshLod ),
            sizeof( renderer::VirtualMeshDescription ),
            sizeof( renderer::VirtualGroup ),
            sizeof( renderer::VirtualNode ),
            sizeof( renderer::VirtualCluster ),
            sizeof( renderer::VirtualPart ),
            sizeof( material::CheckerboardSettings ),
            sizeof( material::FoliageWindSettings ),
            sizeof( material::SurfaceModel ),
            sizeof( material::SurfaceShadingSettings ),
            sizeof( material::OpenPbrParameters ),
            sizeof( material::MeasuredConductor ),
            sizeof( material::AlphaMode ),
            sizeof( material::ColorGradientSettings ),
            sizeof( material::TextureTransform ),
        };

        return HashBytes( hash, sizes, sizeof( sizes ) );
    }

    /** Appends values to a byte buffer; arrays are written as a count followed by their elements. */
    class CookWriter {
    public:
        template<typename T>
            requires std::is_trivially_copyable_v<T>
        auto operator()( const T& value ) -> void {
            Bytes( &value, sizeof( T ) );
        }

        auto operator()( const eastl::string& text ) -> void {
            ( *this )( core::u64{ text.size() } );
            Bytes( text.data(), text.size() );
        }

        auto operator()( const filesystem::Path& path ) -> void {
            // Absolute paths are written as keys, so the cook survives moving the project.
            ( *this )( path.IsAbsolutePath() ? filesystem::CacheDirectories::GetKey( path ) : eastl::string{ path.GetPath() } );
        }

        // The texture is a run-time resource; only its role and transform are cooked.
        auto operator()( const material::PBRMap& map ) -> void {
            ( *this )( map.mMapType );
            ( *this )( map.mTransform );
            ( *this )( map.mUvSet );
        }

        template<typename First, typename Second>
        auto operator()( const eastl::pair<First, Second>& pair ) -> void {
            ( *this )( pair.first );
            ( *this )( pair.second );
        }

        template<typename T>
        auto operator()( const eastl::optional<T>& value ) -> void {
            ( *this )( value.has_value() );

            if ( value ) {
                ( *this )( *value );
            }
        }

        template<typename T>
        auto operator()( eastl::span<const T> values ) -> void {
            ( *this )( core::u64{ values.size() } );

            if constexpr ( std::is_trivially_copyable_v<T> ) {
                Bytes( values.data(), values.size() * sizeof( T ) );
            }
            else {
                for ( const auto& value: values ) {
                    ( *this )( value );
                }
            }
        }

        template<typename T>
        auto operator()( const eastl::vector<T>& values ) -> void {
            ( *this )( eastl::span<const T>{ values.data(), values.size() } );
        }

        auto Bytes( const void* data, const core::usize size ) -> void {
            const auto* bytes{ static_cast<const core::ubyte*>( data ) };
            mBytes.insert( mBytes.end(), bytes, bytes + size );
        }

        MKT_NODISCARD auto GetBytes() const -> const eastl::vector<core::ubyte>& {
            return mBytes;
        }

    private:
        eastl::vector<core::ubyte> mBytes{};
    };

    /** Reads what CookWriter wrote. Any overrun marks the reader failed and reads zeros from then on. */
    class CookReader {
    public:
        explicit CookReader( const eastl::span<const core::ubyte> bytes )
            : mBytes{ bytes } {
        }

        template<typename T>
            requires std::is_trivially_copyable_v<T>
        auto operator()( T& value ) -> void {
            Bytes( &value, sizeof( T ) );
        }

        auto operator()( eastl::string& text ) -> void {
            text.resize( Count( sizeof( char ) ) );
            Bytes( text.data(), text.size() );
        }

        auto operator()( filesystem::Path& path ) -> void {
            eastl::string text{};
            ( *this )( text );
            path = filesystem::CacheDirectories::Resolve( text );

            // An image extracted from the model, gone with a cleared cache: importing brings it back.
            if ( filesystem::CacheDirectories::IsCacheKey( text ) && !path.Exists() ) {
                Fail();
            }
        }

        auto operator()( material::PBRMap& map ) -> void {
            ( *this )( map.mMapType );
            ( *this )( map.mTransform );
            ( *this )( map.mUvSet );
        }

        template<typename First, typename Second>
        auto operator()( eastl::pair<First, Second>& pair ) -> void {
            ( *this )( pair.first );
            ( *this )( pair.second );
        }

        template<typename T>
        auto operator()( eastl::optional<T>& value ) -> void {
            bool present{};
            ( *this )( present );
            value.reset();

            if ( present ) {
                value.emplace();
                ( *this )( *value );
            }
        }

        template<typename T>
        auto operator()( eastl::vector<T>& values ) -> void {
            // Every element takes at least one byte, so this bound needs no knowledge of T.
            values.clear();
            values.resize( Count( std::is_trivially_copyable_v<T> ? sizeof( T ) : sizeof( core::ubyte ) ) );

            if constexpr ( std::is_trivially_copyable_v<T> ) {
                Bytes( values.data(), values.size() * sizeof( T ) );
            }
            else {
                for ( auto& value: values ) {
                    ( *this )( value );
                }
            }
        }

        auto Bytes( void* data, const core::usize size ) -> void {
            if ( size == 0 ) {
                return;
            }

            if ( mFailed || size > GetRemaining() ) {
                mFailed = true;
                std::memset( data, 0, size );
                return;
            }

            std::memcpy( data, mBytes.data() + mOffset, size );
            mOffset += size;
        }

        auto Fail() -> void {
            mFailed = true;
        }

        /**
         * Reads an element count and checks it against the bytes left, so a damaged
         * file cannot request a huge allocation.
         */
        MKT_NODISCARD auto Count( const core::usize elementBytes ) -> core::usize {
            core::u64 count{};
            ( *this )( count );

            if ( count > GetRemaining() / elementBytes ) {
                mFailed = true;
                return 0;
            }

            return static_cast<core::usize>( count );
        }

        MKT_NODISCARD auto GetRemaining() const -> core::usize {
            return mBytes.size() - mOffset;
        }

        /** @return True when every byte was read and nothing failed. */
        MKT_NODISCARD auto IsComplete() const -> bool {
            return !mFailed && mOffset == mBytes.size();
        }

        MKT_NODISCARD auto IsFailed() const -> bool {
            return mFailed;
        }

    private:
        eastl::span<const core::ubyte> mBytes{};
        core::usize mOffset{};
        bool mFailed{};
    };

    // Geometry goes through meshoptimizer's codecs, which know that neighbors are alike; the file's own
    // compression then takes what is left. Both give back the exact same bytes.
    // https://github.com/zeux/meshoptimizer#vertex-buffer-compression
    static auto WriteVertices( CookWriter& writer, const void* vertices, const core::usize count, const core::usize stride ) -> void {
        eastl::vector<core::ubyte> encoded{};

        if ( count > 0 ) {
            encoded.resize( meshopt_encodeVertexBufferBound( count, stride ) );
            encoded.resize( meshopt_encodeVertexBuffer( encoded.data(), encoded.size(), vertices, count, stride ) );
        }

        writer( encoded );
    }

    static auto DecodeVertices( CookReader& reader, const eastl::vector<core::ubyte>& encoded, void* vertices, const core::usize count, const core::usize stride ) -> void {
        if ( count > 0 && ( reader.IsFailed() || meshopt_decodeVertexBuffer( vertices, count, stride, encoded.data(), encoded.size() ) != 0 ) ) {
            reader.Fail();
        }
    }

    // As a sequence, not as triangles: their first corner has to stay the first.
    static auto WriteIndices( CookWriter& writer, const eastl::span<const core::u32> indices ) -> void {
        eastl::vector<core::ubyte> encoded{};

        if ( !indices.empty() ) {
            const auto largest{ *eastl::max_element( indices.begin(), indices.end() ) };
            encoded.resize( meshopt_encodeIndexSequenceBound( indices.size(), core::usize{ largest } + 1 ) );
            encoded.resize( meshopt_encodeIndexSequence( encoded.data(), encoded.size(), indices.data(), indices.size() ) );
        }

        writer( core::u64{ indices.size() } );
        writer( encoded );
    }

    // A damaged count must not ask for a huge allocation: a triangle's index takes a byte at least.
    static auto ReadIndices( CookReader& reader, eastl::vector<core::u32>& indices ) -> void {
        core::u64 count{};
        reader( count );

        eastl::vector<core::ubyte> encoded{};
        reader( encoded );

        if ( reader.IsFailed() || count > encoded.size() ) {
            reader.Fail();
            return;
        }

        indices.resize( static_cast<core::usize>( count ) );

        if ( count > 0 && meshopt_decodeIndexSequence( indices.data(), indices.size(), sizeof( core::u32 ), encoded.data(), encoded.size() ) != 0 ) {
            reader.Fail();
        }
    }

    static auto Visit( CookWriter& writer, const eastl::vector<VertexDescription_Std430Alignment>& vertices ) -> void {
        writer( core::u64{ vertices.size() } );
        WriteVertices( writer, vertices.data(), vertices.size(), sizeof( VertexDescription_Std430Alignment ) );
    }

    static auto Visit( CookReader& reader, eastl::vector<VertexDescription_Std430Alignment>& vertices ) -> void {
        core::u64 count{};
        reader( count );

        eastl::vector<core::ubyte> encoded{};
        reader( encoded );

        // A damaged count must not ask for a huge allocation: a block of vertices takes some bytes.
        if ( reader.IsFailed() || count / kVerticesPerByte > encoded.size() ) {
            reader.Fail();
            return;
        }

        vertices.resize( static_cast<core::usize>( count ) );
        DecodeVertices( reader, encoded, vertices.data(), vertices.size(), sizeof( VertexDescription_Std430Alignment ) );
    }

    static auto Visit( CookWriter& writer, const eastl::vector<core::u32>& indices ) -> void {
        WriteIndices( writer, { indices.data(), indices.size() } );
    }

    static auto Visit( CookReader& reader, eastl::vector<core::u32>& indices ) -> void {
        ReadIndices( reader, indices );
    }

    // The visitors below list each cooked field once; the writer and the reader
    // both walk them, so the two can never disagree on the order.

    template<typename Binding, typename Visitor>
    static auto VisitSkinBinding( Binding& binding, Visitor& visit ) -> void {
        visit( binding.mRigIndex );
        visit( binding.mIsRigidAttachment );
        visit( binding.mInverseMeshBind );
        visit( binding.mJoints );
        visit( binding.mBindPoseTransform );
    }

    template<typename Camera, typename Visitor>
    static auto VisitCamera( Camera& camera, Visitor& visit ) -> void {
        visit( camera.mVerticalFieldOfView );
        visit( camera.mNearPlane );
        visit( camera.mFarPlane );
        visit( camera.mAspectRatio );
        visit( camera.mOrthographicHeight );
        visit( camera.mOrthographic );
    }

    template<typename Node, typename Visitor>
    static auto VisitMeshNode( Node& node, Visitor& visit ) -> void {
        visit( node.mName );
        visit( node.mSourceNodeIndex );
        visit( node.mGeometrySourceIndex );
        visit( node.mLevelOf );
        VisitSkinBinding( node.mSkinBinding, visit );
        visit( node.mTransform );
        Visit( visit, node.mIndices );
        Visit( visit, node.mVertices );
        visit( node.MaterialIndex );
        visit( node.mHasGeometry );

        bool hasCamera{ node.mCamera.has_value() };
        visit( hasCamera );

        if ( hasCamera ) {
            if constexpr ( !std::is_const_v<Node> ) {
                node.mCamera.emplace();
            }

            VisitCamera( *node.mCamera, visit );
        }

        visit( node.mIsPunctualLight );
        visit( node.mLightIntensity );
        visit( node.mLightColor );
        visit( node.mLightType );
        visit( node.mLightRange );
        visit( node.mInnerConeAngle );
        visit( node.mOuterConeAngle );
    }

    template<typename Material, typename Visitor>
    static auto VisitMaterial( Material& material, Visitor& visit ) -> void {
        visit( material.mName );
        visit( material.mOpenPbr );
        visit( material.mModel );
        visit( material.mShading );
        visit( material.mConductor );
        visit( material.mAlphaMode );
        visit( material.mAlphaCutoff );
        visit( material.mDoubleSided );
        visit( material.mNormalScale );
        visit( material.mCoatNormalScale );
        visit( material.mOcclusionStrength );
        visit( material.mCheckerboard );

        // Older cooks have anything there: it was an unused byte. Models never bring the pattern.
        if constexpr ( !std::is_const_v<Material> ) {
            material.mCheckerboard.mHasSmallSquares = false;
        }

        visit( material.mFoliageWind );
        visit( material.mTextureBindings );
        visit( material.mColorGradient );
    }

    template<typename Object>
    static auto SaveOzz( const Object& object ) -> eastl::vector<core::ubyte> {
        ozz::io::MemoryStream stream{};

        {
            ozz::io::OArchive archive{ &stream };
            archive << object;
        }

        eastl::vector<core::ubyte> bytes( static_cast<core::usize>( stream.Size() ) );
        stream.Seek( 0, ozz::io::Stream::kSet );
        stream.Read( bytes.data(), bytes.size() );
        return bytes;
    }

    template<typename Object>
    static auto LoadOzz( const eastl::vector<core::ubyte>& bytes ) -> ozz::unique_ptr<Object> {
        ozz::io::MemoryStream stream{};
        stream.Write( bytes.data(), bytes.size() );
        stream.Seek( 0, ozz::io::Stream::kSet );

        ozz::io::IArchive archive{ &stream };

        if ( !archive.TestTag<Object>() ) {
            return nullptr;
        }

        auto object{ ozz::make_unique<Object>() };
        archive >> *object;
        return object;
    }

    static auto WriteSkeleton( CookWriter& writer, const animation::Skeleton* skeleton ) -> void {
        const bool present{ skeleton && skeleton->GetOzzSkeleton() };
        writer( present );

        if ( present ) {
            writer( SaveOzz( *skeleton->GetOzzSkeleton() ) );
        }
    }

    static auto ReadSkeleton( CookReader& reader ) -> eastl::unique_ptr<animation::Skeleton> {
        bool present{};
        reader( present );

        if ( !present ) {
            return nullptr;
        }

        eastl::vector<core::ubyte> bytes{};
        reader( bytes );

        ozz::unique_ptr<ozz::animation::Skeleton> skeleton{};

        if ( !reader.IsFailed() ) {
            skeleton = LoadOzz<ozz::animation::Skeleton>( bytes );
        }

        if ( !skeleton ) {
            reader.Fail();
            return nullptr;
        }

        return eastl::make_unique<animation::Skeleton>( eastl::move( skeleton ) );
    }

    static auto WriteAnimations( CookWriter& writer, const AnimationList& animations ) -> void {
        writer( core::u64{ animations.size() } );

        for ( const auto& [name, animation]: animations ) {
            writer( name );

            const auto* clip{ animation ? animation->GetOzzAnimation() : nullptr };
            writer( clip ? SaveOzz( *clip ) : eastl::vector<core::ubyte>{} );
        }
    }

    static auto ReadAnimations( CookReader& reader ) -> AnimationList {
        AnimationList animations{};
        const auto count{ reader.Count( sizeof( core::u64 ) ) };

        for ( core::usize index{}; index < count && !reader.IsFailed(); ++index ) {
            eastl::string name{};
            reader( name );

            eastl::vector<core::ubyte> bytes{};
            reader( bytes );

            ozz::unique_ptr<ozz::animation::Animation> clip{};

            if ( !bytes.empty() && !reader.IsFailed() ) {
                clip = LoadOzz<ozz::animation::Animation>( bytes );

                if ( !clip ) {
                    reader.Fail();
                    break;
                }
            }

            animations.try_emplace( eastl::move( name ), eastl::make_unique<animation::SkinnedAnimation>( eastl::move( clip ) ) );
        }

        return animations;
    }

    static auto GetStreamCount( const bool isSkinned ) -> core::usize {
        return isSkinned ? renderer::kMeshStreamCount : static_cast<core::usize>( renderer::MeshStream::Joints0 );
    }

    static auto WriteRenderData( CookWriter& writer, const renderer::MeshRenderData& data ) -> void {
        writer( data.GetMeshletStreams() );
        writer( data.GetMeshletData() );
        WriteIndices( writer, data.GetIndices() );
        WriteIndices( writer, data.GetLodIndices() );
        writer( data.GetLods() );
        writer( data.GetOffsets() );
        writer( data.GetSortCenter() );
        writer( data.GetBoundsExtent() );
        writer( data.GetTopologyHash() );
        writer( data.GetVertexCount() );
        writer( data.GetStoredVertexCount() );
        writer( data.IsSkinned() );
        writer( core::u64{ data.GetAttributes().size() } );

        for ( core::usize stream{}; stream < GetStreamCount( data.IsSkinned() ); ++stream ) {
            WriteVertices( writer, data.GetAttributes().data() + data.GetOffsets()[stream], data.GetStoredVertexCount(), renderer::kMeshStreamStrides[stream] );
        }
    }

    static auto ReadRenderData( CookReader& reader ) -> core::Ref<renderer::MeshRenderData> {
        renderer::MeshRenderDataParts parts{};
        reader( parts.mMeshlets );
        reader( parts.mMeshletData );
        ReadIndices( reader, parts.mIndices );
        ReadIndices( reader, parts.mLodIndices );
        reader( parts.mLods );
        reader( parts.mOffsets );
        reader( parts.mSortCenter );
        reader( parts.mBoundsExtent );
        reader( parts.mTopologyHash );
        reader( parts.mVertexCount );
        reader( parts.mStoredVertexCount );
        reader( parts.mSkinned );

        core::u64 attributeBytes{};
        reader( attributeBytes );

        // Every stream has to lie inside what is allocated, and nothing more is.
        const auto streamCount{ GetStreamCount( parts.mSkinned ) };
        core::u64 end{};

        for ( core::usize stream{}; stream < streamCount; ++stream ) {
            end = eastl::max( end, parts.mOffsets[stream] + core::u64{ parts.mStoredVertexCount } * renderer::kMeshStreamStrides[stream] );
        }

        if ( reader.IsFailed() || end > attributeBytes || attributeBytes - end >= renderer::kMeshStreamStrides.back() ) {
            reader.Fail();
            return {};
        }

        parts.mAttributes.resize( static_cast<core::usize>( attributeBytes ) );

        for ( core::usize stream{}; stream < streamCount; ++stream ) {
            eastl::vector<core::ubyte> encoded{};
            reader( encoded );
            DecodeVertices( reader, encoded, parts.mAttributes.data() + parts.mOffsets[stream], parts.mStoredVertexCount, renderer::kMeshStreamStrides[stream] );
        }

        if ( reader.IsFailed() ) {
            return {};
        }

        return core::Ref<renderer::MeshRenderData>::New( eastl::move( parts ) );
    }

    static auto GetPagesPath( const filesystem::Path& cook ) -> std::filesystem::path {
        return cook.GetPathTyped<std::filesystem::path>().replace_extension( filesystem::CacheDirectories::kClustersExtension.data() );
    }

    // The pages lie one mesh after the other behind the file's stamp. They aren't compressed: they are packed already, and
    // are read one at a time while the game runs.
    ModelPagesWriter::ModelPagesWriter( const filesystem::Path& cook )
        : mPath{ GetPagesPath( cook ) },
          mPartial{ mPath },
          mStamp{ static_cast<core::u64>( std::chrono::system_clock::now().time_since_epoch().count() ) } {
        // A name of its own: an import that was cancelled may still be busy with its last mesh.
        mPartial += string::Format( ".{:x}.part", mStamp ).c_str();
    }

    ModelPagesWriter::~ModelPagesWriter() {
        if ( mBytes != 0 ) {
            std::error_code error{};
            mFile.close();
            std::filesystem::remove( mPartial, error );
        }
    }

    auto ModelPagesWriter::Append( renderer::VirtualMesh& mesh ) -> void {
        MKT_BEGIN_PROFILER();

        const auto pages{ mesh.GetPages() };
        const core::u64 bytes{ pages.size() };
        core::u64 offset{};

        {
            const std::lock_guard lock{ mMutex };

            if ( mBytes == 0 ) {
                constexpr core::ubyte padding[renderer::kVirtualPageAlignment - sizeof( mStamp )]{};
                std::error_code error{};
                std::filesystem::create_directories( mPartial.parent_path(), error );
                mFile.open( mPartial, std::ios::binary | std::ios::trunc );
                mFile.write( reinterpret_cast<const char*>( &mStamp ), sizeof( mStamp ) );
                mFile.write( reinterpret_cast<const char*>( padding ), sizeof( padding ) );
                mBytes = renderer::kVirtualPageAlignment;
            }

            offset = mBytes;
            mFile.write( reinterpret_cast<const char*>( pages.data() ), static_cast<std::streamsize>( bytes ) );
            mBytes += bytes;

            if ( !mFile ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot write the clusters to {}: is the drive full?", filesystem::Path{ mPartial }.GetC_Str() ) );
            }
        }

        mesh.MoveToFile( { .mFile = filesystem::Path{ mPath }, .mStamp = mStamp, .mOffset = offset, .mBytes = bytes } );
    }

    auto ModelPagesWriter::Finish() -> bool {
        std::error_code error{};

        if ( mBytes == 0 ) {
            std::filesystem::remove( mPath, error );
            return true;
        }

        mFile.close();

        if ( !mFile ) {
            return false;
        }

        std::filesystem::rename( mPartial, mPath, error );

        if ( error ) {
            return false;
        }

        mBytes = 0;
        return true;
    }

    static auto WriteVirtualMesh( CookWriter& writer, const renderer::VirtualMesh& mesh ) -> void {
        const auto &tables{ mesh.GetTables() };
        writer( mesh.GetDescription() );
        writer( tables.mGroups );
        writer( tables.mNodes );
        writer( tables.mLinks.mFirst );
        writer( tables.mLinks.mCoarser );
        writer( tables.mParts );
        writer( tables.mOwners );
        writer( mesh.GetSource().mStamp );
        writer( mesh.GetSource().mOffset );
        writer( mesh.GetSource().mBytes );
    }

    static auto ReadVirtualMesh( CookReader& reader, const std::filesystem::path& pages ) -> core::Ref<renderer::VirtualMesh> {
        renderer::VirtualMeshDescription description{};
        renderer::VirtualMeshTables tables{};
        renderer::VirtualMeshSource source{ .mFile = filesystem::Path{ pages } };
        reader( description );
        reader( tables.mGroups );
        reader( tables.mNodes );
        reader( tables.mLinks.mFirst );
        reader( tables.mLinks.mCoarser );
        reader( tables.mParts );
        reader( tables.mOwners );
        reader( source.mStamp );
        reader( source.mOffset );
        reader( source.mBytes );

        // The file may be of another cook, or gone with a cleared cache.
        std::ifstream file{ pages, std::ios::binary };
        std::error_code error{};
        core::u64 stamp{};
        file.read( reinterpret_cast<char*>( &stamp ), sizeof( stamp ) );
        const bool isWhole{ file && stamp == source.mStamp && std::filesystem::file_size( pages, error ) >= source.mOffset + source.mBytes && !error };

        if ( reader.IsFailed() || !isWhole || tables.mNodes.size() < description.mRootCount || tables.mGroups.empty() ||
             tables.mLinks.mFirst.size() != tables.mGroups.size() + 1 || tables.mOwners.size() != description.mPartIdentities ) {
            reader.Fail();
            return {};
        }

        return core::Ref<renderer::VirtualMesh>::New( description, eastl::move( tables ), source );
    }

    // Every file the import read, with the stamp it had when the model was cooked.
    static auto CollectInputs( const filesystem::Path& source ) -> eastl::vector<eastl::pair<eastl::string, core::u64>> {
        eastl::vector<eastl::pair<eastl::string, core::u64>> inputs{};
        inputs.emplace_back( filesystem::CacheDirectories::GetKey( source ), core::u64{} );

        try {
            for ( const auto& dependency: GetAssetDependencies( source ) ) {
                inputs.emplace_back( filesystem::CacheDirectories::GetKey( dependency ), core::u64{} );
            }
        }
        catch ( const std::exception& error ) {
            // The model imported, so the scan's failure only costs change detection
            // for referenced files; the source itself is still checked.
            MKT_CORE_LOGGER_WARN( "Cooked model {} only tracks its source: {}", source.GetC_Str(), error.what() );
        }

        for ( auto& [path, stamp]: inputs ) {
            stamp = StampFile( path );
        }

        return inputs;
    }

    auto GetModelCookKey( const filesystem::Path& source, const ImportConfiguration& settings, const bool extractTextures ) -> core::u64 {
        auto hash{ HashValue( kCookHashOffset, kModelCookVersion ) };
        hash = HashCookedLayout( hash );

        // How levels of detail are chosen changes nothing that is cooked.
        const bool choices[]{
            settings.mImportMesh,
            settings.mImportCameras,
            settings.mCombineMeshes,
            settings.mVirtualGeometry,
            settings.mVirtualGeometry && settings.mBuildingBlocks,
            settings.mVirtualGeometry && settings.mStandIn.mIsUsed,
            settings.mImportSkeletons,
            settings.mImportAnimations,
            settings.mImportTranslation,
            settings.mImportRotation,
            settings.mImportScale,
            settings.mImportTextures,
            settings.mImportMaterials,
        };
        hash = HashBytes( hash, choices, sizeof( choices ) );
        hash = HashValue( hash, extractTextures );
        hash = HashValue( hash, settings.mVirtualGeometry && settings.mStandIn.mIsUsed ? settings.mStandIn.mTriangles : 0u );
        hash = HashValue( hash, settings.mMissingNormals.mMode );
        hash = HashValue( hash, settings.mMissingNormals.mMode == NormalMode::eByAngle ? settings.mMissingNormals.mAngle : 0.0f );

        const auto key{ filesystem::CacheDirectories::GetKey( source ) };
        return HashBytes( hash, key.data(), key.size() );
    }

    auto GetModelCookPath( const filesystem::Path& source ) -> filesystem::Path {
        return filesystem::CacheDirectories::GetEntry( filesystem::CacheKind::eModels, source, kModelCookExtension );
    }

    // @returns The compressed size, or a Zstandard error.
    static auto Compress( const eastl::span<const core::ubyte> source, const eastl::span<core::ubyte> target ) -> core::usize {
        const eastl::unique_ptr<ZSTD_CCtx, decltype( &ZSTD_freeCCtx )> context{ ZSTD_createCCtx(), &ZSTD_freeCCtx };
        ZSTD_CCtx_setParameter( context.get(), ZSTD_c_compressionLevel, kCookCompressionLevel );
        ZSTD_CCtx_setParameter( context.get(), ZSTD_c_checksumFlag, 1 );
        return ZSTD_compress2( context.get(), target.data(), target.size(), source.data(), source.size() );
    }

    // What cooks didn't always hold stands at their end. One without it is made again, unless it has clusters: they take
    // so long that it is used without.
    // The order is the file's: new ones go last.
    static constexpr eastl::array kAddedMaterialFlags{
        &material::SurfaceMaterialDescription::mEmissionFollowsExposure,
        &material::SurfaceMaterialDescription::mIsTransmissionTinted,
    };

    // What the morph targets of a mesh take: nothing but a count for a mesh without any.
    static constexpr core::usize kMorphWordBytes{ sizeof( core::u32 ) };

    static auto WriteMorphTargets( CookWriter& writer, const renderer::MorphTargets* targets ) -> void {
        writer( core::u64{ targets != nullptr ? targets->GetCount() : 0 } );

        if ( targets != nullptr && targets->GetCount() != 0 ) {
            for ( const auto& name: targets->GetNames() ) {
                writer( name );
            }

            writer( targets->GetWeights() );
            writer( targets->GetReaches() );
            writer( core::u64{ targets->GetData().size() } );
            WriteVertices( writer, targets->GetData().data(), targets->GetData().size() / kMorphWordBytes, kMorphWordBytes );
        }
    }

    static auto ReadMorphTargets( CookReader& reader, renderer::MeshRenderData* mesh ) -> void {
        renderer::MorphTargetParts parts{};
        parts.mNames.resize( reader.Count( sizeof( core::u64 ) ) );

        if ( parts.mNames.empty() ) {
            return;
        }

        for ( auto& name: parts.mNames ) {
            reader( name );
        }

        reader( parts.mWeights );
        reader( parts.mReaches );

        core::u64 bytes{};
        eastl::vector<core::ubyte> encoded{};
        reader( bytes );
        reader( encoded );

        // A damaged count must not ask for a huge allocation.
        if ( reader.IsFailed() || bytes % kMorphWordBytes != 0 || bytes / kMorphWordBytes / kVerticesPerByte > encoded.size() ) {
            reader.Fail();
            return;
        }

        parts.mData.resize( static_cast<core::usize>( bytes ) );
        DecodeVertices( reader, encoded, parts.mData.data(), parts.mData.size() / kMorphWordBytes, kMorphWordBytes );
        auto targets{ eastl::make_shared<const renderer::MorphTargets>( eastl::move( parts ) ) };

        if ( mesh == nullptr || reader.IsFailed() || !targets->IsValidFor( mesh->GetVertexCount() ) ) {
            reader.Fail();
            return;
        }

        mesh->SetMorphTargets( eastl::move( targets ) );
    }

    // Calls @p visit with every clip of the model that plays something, in the order they are written.
    template<typename Data, typename Visitor>
    static auto VisitClips( Data& data, const Visitor& visit ) -> void {
        for ( auto& rig: data.mRigs ) {
            for ( auto& [name, clip]: rig.mAnimations ) {
                visit( name, clip );
            }
        }

        for ( auto& [name, clip]: data.mAnimations ) {
            visit( name, clip );
        }
    }

    static auto WriteCurves( CookWriter& writer, const ModelDataDescription& data ) -> void {
        VisitClips( data, [&writer]( const eastl::string&, const auto& clip ) {
            const auto curves{ clip ? clip->GetCurves() : eastl::span<const animation::ClipCurve>{} };
            writer( core::u64{ curves.size() } );

            for ( const auto& curve: curves ) {
                writer( curve.mName );
                writer( curve.mKeys );
            }
        } );
    }

    static auto ReadCurves( CookReader& reader, ModelDataDescription& data ) -> void {
        VisitClips( data, [&reader]( const eastl::string&, const auto& clip ) {
            eastl::vector<animation::ClipCurve> curves( reader.Count( sizeof( core::u64 ) ) );

            for ( auto& curve: curves ) {
                reader( curve.mName );
                reader( curve.mKeys );
            }

            if ( clip ) {
                clip->SetCurves( eastl::move( curves ) );
            }
        } );
    }

    // Whether a model file may bring morph targets, by a word that every file with some has in it.
    static auto MayHaveMorphTargets( const filesystem::Path& source ) -> bool {
        MKT_BEGIN_PROFILER();

        const bool isGltf{ source.IsExtension( { "gltf", "glb" } ) };

        if ( !isGltf && !source.IsExtension( "fbx" ) ) {
            return false;
        }

        // In an FBX file the kind of an object is a word of its own, so it is never packed.
        const eastl::string_view word{ isGltf ? "\"targets\"" : "BlendShapeChannel" };
        const filesystem::MappedFile file{ source };
        const auto bytes{ file.GetBytes() };
        const eastl::vector<core::ubyte> pattern( word.begin(), word.end() );
        const std::boyer_moore_horspool_searcher searcher{ pattern.data(), pattern.data() + pattern.size() };
        const auto *end{ bytes.data() + bytes.size() };
        return std::search( bytes.data(), end, searcher ) != end;
    }

    static auto WriteAdditions( CookWriter& writer, const CookedModel& model ) -> void {
        const auto& data{ model.mData };

        for ( const auto flag: kAddedMaterialFlags ) {
            writer( core::u64{ data.mMaterials.size() } );

            for ( const auto& material: data.mMaterials ) {
                writer( material.*flag );
            }
        }

        for ( const auto& mesh: model.mRenderData ) {
            WriteMorphTargets( writer, mesh ? mesh->GetMorphTargets() : nullptr );
        }

        WriteCurves( writer, data );
    }

    // @param source The file the cook was made from.
    // @returns Whether the cook has all that matters for it.
    static auto ReadAdditions( CookReader& reader, CookedModel& model, const filesystem::Path& source ) -> bool {
        auto& data{ model.mData };

        for ( const auto flag: kAddedMaterialFlags ) {
            if ( reader.GetRemaining() == 0 ) {
                return false;
            }

            if ( reader.Count( sizeof( bool ) ) != data.mMaterials.size() ) {
                reader.Fail();
                return true;
            }

            for ( auto& material: data.mMaterials ) {
                reader( material.*flag );
            }
        }

        if ( reader.GetRemaining() == 0 ) {
            return !MayHaveMorphTargets( source );
        }

        for ( auto& mesh: model.mRenderData ) {
            ReadMorphTargets( reader, mesh.GetPtr() );
        }

        ReadCurves( reader, data );
        return true;
    }

    static auto HasClusters( const CookedModel& model ) -> bool {
        return eastl::any_of( model.mRenderData.begin(), model.mRenderData.end(), []( const auto& mesh ) { return mesh && mesh->GetVirtualMesh(); } );
    }

    auto WriteCookedModel( const filesystem::Path& path, const core::u64 key, const filesystem::Path& source, const CookedModel& model ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto& data{ model.mData };

        if ( model.mRenderData.size() != data.mMeshNodes.size() ) {
            MKT_THROW_RUNTIME_ERROR( "Cooked model needs one render data entry per mesh node." );
        }

        CookWriter writer{};
        writer( CollectInputs( source ) );
        writer( data.mName );

        writer( core::u64{ data.mMeshNodes.size() } );

        for ( core::usize index{}; index < data.mMeshNodes.size(); ++index ) {
            VisitMeshNode( data.mMeshNodes[index], writer );

            const auto& renderData{ model.mRenderData[index] };
            writer( static_cast<bool>( renderData ) );

            if ( renderData ) {
                WriteRenderData( writer, *renderData );
                writer( static_cast<bool>( renderData->GetVirtualMesh() ) );

                if ( renderData->GetVirtualMesh() ) {
                    WriteVirtualMesh( writer, *renderData->GetVirtualMesh() );
                }
            }
        }

        writer( core::u64{ data.mMaterials.size() } );

        for ( const auto& material: data.mMaterials ) {
            VisitMaterial( material, writer );
        }

        writer( core::u64{ data.mRigs.size() } );

        for ( const auto& rig: data.mRigs ) {
            writer( rig.mName );
            WriteSkeleton( writer, rig.mSkeleton.get() );
            WriteAnimations( writer, rig.mAnimations );
        }

        WriteSkeleton( writer, data.mSkeleton.get() );
        WriteAnimations( writer, data.mAnimations );
        WriteAdditions( writer, model );

        const auto& payload{ writer.GetBytes() };
        const CookedModelHeader header{
            .mMagic = kModelCookMagic,
            .mVersion = kModelCookVersion,
            .mKey = key,
            .mPayloadBytes = payload.size(),
        };

        eastl::vector<core::ubyte> file( sizeof( header ) + ZSTD_compressBound( payload.size() ) );
        std::memcpy( file.data(), &header, sizeof( header ) );

        const auto compressed{ Compress( payload, { file.data() + sizeof( header ), file.size() - sizeof( header ) } ) };

        if ( ZSTD_isError( compressed ) ) {
            MKT_CORE_LOGGER_WARN( "Cannot compress the cooked model {}: {}", path.GetC_Str(), ZSTD_getErrorName( compressed ) );
            return false;
        }

        file.resize( sizeof( header ) + compressed );

        if ( !filesystem::ReplaceFileContents( path, file.data(), file.size() ) ) {
            MKT_CORE_LOGGER_WARN( "Cannot write the cooked model {}", path.GetC_Str() );
            return false;
        }

        return true;
    }

    auto ReadCookedModel( const filesystem::Path& path, const core::u64 key ) -> eastl::optional<CookedModel> {
        MKT_BEGIN_PROFILER();

        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !file ) {
            return eastl::nullopt;
        }

        CookedModelHeader header{};
        file.read( reinterpret_cast<char*>( &header ), sizeof( header ) );

        if ( !file || header.mMagic != kModelCookMagic || header.mVersion != kModelCookVersion || header.mKey != key ) {
            return eastl::nullopt;
        }

        std::error_code error{};
        const auto fileBytes{ std::filesystem::file_size( path.GetPathTyped<std::filesystem::path>(), error ) };

        if ( error || fileBytes < sizeof( header ) ) {
            return eastl::nullopt;
        }

        eastl::vector<core::ubyte> compressed( static_cast<core::usize>( fileBytes ) - sizeof( header ) );
        file.read( reinterpret_cast<char*>( compressed.data() ), static_cast<std::streamsize>( compressed.size() ) );

        // The size stands in the file twice, and the frame carries a checksum.
        if ( !file || ZSTD_getFrameContentSize( compressed.data(), compressed.size() ) != header.mPayloadBytes ) {
            return eastl::nullopt;
        }

        eastl::vector<core::ubyte> payload( static_cast<core::usize>( header.mPayloadBytes ) );

        if ( ZSTD_decompress( payload.data(), payload.size(), compressed.data(), compressed.size() ) != payload.size() ) {
            return eastl::nullopt;
        }

        compressed = {};
        CookReader reader{ payload };

        eastl::vector<eastl::pair<eastl::string, core::u64>> inputs{};
        reader( inputs );

        for ( const auto& [input, stamp]: inputs ) {
            if ( StampFile( input ) != stamp ) {
                return eastl::nullopt;
            }
        }

        CookedModel model{};
        auto& data{ model.mData };
        reader( data.mName );

        data.mMeshNodes.resize( reader.Count( sizeof( core::ubyte ) ) );
        model.mRenderData.resize( data.mMeshNodes.size() );

        for ( core::usize index{}; index < data.mMeshNodes.size() && !reader.IsFailed(); ++index ) {
            VisitMeshNode( data.mMeshNodes[index], reader );

            bool hasRenderData{};
            reader( hasRenderData );

            if ( hasRenderData ) {
                model.mRenderData[index] = ReadRenderData( reader );

                bool isVirtual{};
                reader( isVirtual );

                if ( isVirtual && model.mRenderData[index] ) {
                    model.mRenderData[index]->SetVirtualMesh( ReadVirtualMesh( reader, GetPagesPath( path ) ) );
                }
            }
        }

        data.mMaterials.resize( reader.Count( sizeof( core::ubyte ) ) );

        for ( auto& material: data.mMaterials ) {
            VisitMaterial( material, reader );
        }

        data.mRigs.resize( reader.Count( sizeof( core::ubyte ) ) );

        for ( auto& rig: data.mRigs ) {
            reader( rig.mName );
            rig.mSkeleton = ReadSkeleton( reader );
            rig.mAnimations = ReadAnimations( reader );
        }

        data.mSkeleton = ReadSkeleton( reader );
        data.mAnimations = ReadAnimations( reader );

        const auto source{ inputs.empty() ? filesystem::Path{} : filesystem::CacheDirectories::Resolve( inputs.front().first ) };

        if ( !ReadAdditions( reader, model, source ) && !HasClusters( model ) ) {
            return eastl::nullopt;
        }

        if ( !reader.IsComplete() ) {
            MKT_CORE_LOGGER_WARN( "Cooked model {} is damaged or lost its images; importing the source again.", path.GetC_Str() );
            return eastl::nullopt;
        }

        filesystem::CacheDirectories::Touch( path );

        // Kept as long as the cook it belongs to.
        if ( std::filesystem::exists( GetPagesPath( path ), error ) ) {
            filesystem::CacheDirectories::Touch( filesystem::Path{ GetPagesPath( path ) } );
        }

        return model;
    }
}// namespace mikoto::asset
