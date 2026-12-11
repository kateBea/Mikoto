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


#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <type_traits>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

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

#include <Assets/ModelCook.hh>
#include <Assets/Utility.hh>

namespace mikoto::asset {

    // 64-bit FNV-1a, used for the key, the input stamps and the payload checksum.
    static constexpr core::u64 kCookHashOffset{ 14695981039346656037ull };
    static constexpr core::u64 kCookHashPrime{ 1099511628211ull };

    // "MKMC" read as a little-endian integer.
    static constexpr core::u32 kModelCookMagic{ 0x434D4B4Du };

    // The key is written as 16 lowercase hexadecimal digits.
    static constexpr core::usize kKeyDigits{ 16 };
    static constexpr core::u32 kHexDigitBits{ 4 };
    static constexpr core::u64 kHexDigitMask{ 0xF };
    static constexpr core::cstr kHexDigits{ "0123456789abcdef" };

    static constexpr core::cstr kTemporarySuffix{ ".tmp" };

    struct CookedModelHeader {
        core::u32 mMagic{};
        core::u32 mVersion{};
        core::u64 mKey{};
        core::u64 mPayloadBytes{};
        core::u64 mChecksum{};
    };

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
    static auto StampFile( const eastl::string& path ) -> core::u64 {
        const std::filesystem::path file{ path.c_str() };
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
            sizeof( renderer::ShadowLod ),
            sizeof( material::CheckerboardSettings ),
            sizeof( material::FoliageWindSettings ),
            sizeof( material::ShadingModel ),
            sizeof( material::SurfaceShadingSettings ),
            sizeof( material::IridescenceSettings ),
            sizeof( material::SheenSettings ),
            sizeof( material::SpecularSettings ),
            sizeof( material::DielectricSettings ),
            sizeof( material::ConductorSettings ),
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
            ( *this )( eastl::string{ path.GetPath() } );
        }

        // The texture is a run-time resource; only its role and transform are cooked.
        auto operator()( const material::PBRMap& map ) -> void {
            ( *this )( map.mMapType );
            ( *this )( map.mTransform );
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
            path = filesystem::Path{ text };
        }

        auto operator()( material::PBRMap& map ) -> void {
            ( *this )( map.mMapType );
            ( *this )( map.mTransform );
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
        VisitSkinBinding( node.mSkinBinding, visit );
        visit( node.mTransform );
        visit( node.mIndices );
        visit( node.mVertices );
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
        visit( material.mAlphaMask );
        visit( material.mWorkflow );
        visit( material.BaseColorFactor );
        visit( material.DiffuseFactor );
        visit( material.SpecularFactor );
        visit( material.EmissiveFactor );
        visit( material.MetallicFactor );
        visit( material.RoughnessFactor );
        visit( material.GlossinessFactor );
        visit( material.NormalScale );
        visit( material.ClearCoatNormalScale );
        visit( material.mCheckerboard );
        visit( material.mFoliageWind );
        visit( material.mShadingModel );
        visit( material.mSurfaceShading );
        visit( material.mIridescence );
        visit( material.mSheen );
        visit( material.mSpecular );
        visit( material.mDielectric );
        visit( material.mConductor );
        visit( material.OcclusionStrength );
        visit( material.EmissiveStrength );
        visit( material.AlphaMaskCutoff );
        visit( material.BaseColorTextureSet );
        visit( material.MetallicRoughnessTextureSet );
        visit( material.SpecularGlossinessSet );
        visit( material.NormalTextureSet );
        visit( material.ClearCoatNormalTextureSet );
        visit( material.OcclusionTextureSet );
        visit( material.EmissiveTextureSet );
        visit( material.Unlit );
        visit( material.mIsDoubleSided );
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

    static auto WriteRenderData( CookWriter& writer, const renderer::MeshRenderData& data ) -> void {
        writer( data.GetMeshletStreams() );
        writer( data.GetOrderedMeshletStreams() );
        writer( data.GetMeshletData() );
        writer( data.GetIndices() );
        writer( data.GetShadowIndices() );
        writer( data.GetShadowLods() );
        writer( data.GetAttributes() );
        writer( data.GetOffsets() );
        writer( data.GetSortCenter() );
        writer( data.GetBoundsExtent() );
        writer( data.GetTopologyHash() );
        writer( data.GetVertexCount() );
        writer( data.IsSkinned() );
    }

    static auto ReadRenderData( CookReader& reader ) -> renderer::MeshRenderDataHandle {
        renderer::MeshRenderDataParts parts{};
        reader( parts.mMeshlets );
        reader( parts.mOrderedMeshlets );
        reader( parts.mMeshletData );
        reader( parts.mIndices );
        reader( parts.mShadowIndices );
        reader( parts.mShadowLods );
        reader( parts.mAttributes );
        reader( parts.mOffsets );
        reader( parts.mSortCenter );
        reader( parts.mBoundsExtent );
        reader( parts.mTopologyHash );
        reader( parts.mVertexCount );
        reader( parts.mSkinned );

        if ( reader.IsFailed() ) {
            return {};
        }

        return renderer::MeshRenderDataHandle::New( eastl::move( parts ) );
    }

    // Every file the import read, with the stamp it had when the model was cooked.
    static auto CollectInputs( const filesystem::Path& source ) -> eastl::vector<eastl::pair<eastl::string, core::u64>> {
        eastl::vector<eastl::pair<eastl::string, core::u64>> inputs{};
        inputs.emplace_back( source.GetAbsolute(), core::u64{} );

        try {
            for ( const auto& dependency: GetAssetDependencies( source ) ) {
                inputs.emplace_back( dependency.GetAbsolute(), core::u64{} );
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
        hash = HashValue( hash, settings );
        hash = HashValue( hash, extractTextures );

        const auto path{ source.GetAbsolute() };
        return HashBytes( hash, path.data(), path.size() );
    }

    auto GetModelCookPath( const filesystem::Path& cacheBase, const core::u64 key ) -> filesystem::Path {
        eastl::string name( kKeyDigits, '0' );

        for ( core::usize digit{}; digit < kKeyDigits; ++digit ) {
            name[kKeyDigits - 1 - digit] = kHexDigits[( key >> ( digit * kHexDigitBits ) ) & kHexDigitMask];
        }

        name += kModelCookExtension;
        return filesystem::Path{ cacheBase.GetPathTyped<std::filesystem::path>() / kModelCookFolder / name.c_str() };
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

        const auto& payload{ writer.GetBytes() };
        const CookedModelHeader header{
            .mMagic = kModelCookMagic,
            .mVersion = kModelCookVersion,
            .mKey = key,
            .mPayloadBytes = payload.size(),
            .mChecksum = HashBytes( kCookHashOffset, payload.data(), payload.size() ),
        };

        // Each write gets its own temporary file; the rename then replaces the cook in one step.
        static std::atomic<core::u64> sTemporaryIndex{};
        const auto target{ path.GetPathTyped<std::filesystem::path>() };
        auto temporary{ target };
        temporary += kTemporarySuffix + std::to_string( sTemporaryIndex.fetch_add( 1 ) );

        std::error_code error{};
        std::filesystem::create_directories( target.parent_path(), error );

        {
            std::ofstream file{ temporary, std::ios::binary | std::ios::trunc };
            file.write( reinterpret_cast<const char*>( &header ), sizeof( header ) );
            file.write( reinterpret_cast<const char*>( payload.data() ), static_cast<std::streamsize>( payload.size() ) );

            if ( !file ) {
                file.close();
                std::filesystem::remove( temporary, error );
                MKT_CORE_LOGGER_WARN( "Cannot write the cooked model {}", path.GetC_Str() );
                return false;
            }
        }

        std::filesystem::rename( temporary, target, error );

        if ( error ) {
            std::filesystem::remove( temporary, error );
            MKT_CORE_LOGGER_WARN( "Cannot replace the cooked model {}", path.GetC_Str() );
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

        if ( error || fileBytes != sizeof( header ) + header.mPayloadBytes ) {
            return eastl::nullopt;
        }

        eastl::vector<core::ubyte> payload( static_cast<core::usize>( header.mPayloadBytes ) );
        file.read( reinterpret_cast<char*>( payload.data() ), static_cast<std::streamsize>( payload.size() ) );

        if ( !file || HashBytes( kCookHashOffset, payload.data(), payload.size() ) != header.mChecksum ) {
            return eastl::nullopt;
        }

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

        if ( !reader.IsComplete() ) {
            MKT_CORE_LOGGER_WARN( "Cooked model {} is damaged; importing the source again.", path.GetC_Str() );
            return eastl::nullopt;
        }

        return model;
    }
}// namespace mikoto::asset
