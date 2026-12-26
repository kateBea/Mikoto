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


#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

#include <ankerl/unordered_dense.h>

#include <EASTL/algorithm.h>

#include <zstd.h>

#include <Assets/Fracture.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

namespace mikoto::asset {

    using namespace core;

    static constexpr u32 kMagic{ 0x4652'4B4Du };// "MKRF"
    static constexpr u32 kVersion{ 1 };
    static constexpr int kCompressionLevel{ 9 };
    static constexpr u64 kMaxPayload{ u64{ 1 } << 31u };

    /** A file: this, and the compressed payload: every list as its count and its elements. */
    struct FileHeader {
        u32 mMagic{ kMagic };
        u32 mVersion{ kVersion };
        u32 mLevelCount{};
        u32 mMaterialCount{};
        u64 mBytes{};
        u64 mStoredBytes{};
    };

    static_assert( sizeof( FileHeader ) == 32 );

    template<typename Element>
    static auto Append( eastl::vector<ubyte> &payload, const Element *elements, const usize count ) -> void {
        const auto stored{ static_cast<u64>( count ) };
        const auto *countBytes{ reinterpret_cast<const ubyte *>( &stored ) };
        const auto *bytes{ reinterpret_cast<const ubyte *>( elements ) };
        payload.insert( payload.end(), countBytes, countBytes + sizeof( stored ) );
        payload.insert( payload.end(), bytes, bytes + count * sizeof( Element ) );
    }

    template<typename List>
    static auto Take( const eastl::vector<ubyte> &payload, usize &offset, List &list ) -> bool {
        u64 count{};

        if ( payload.size() - offset < sizeof( count ) ) {
            return false;
        }

        std::memcpy( &count, payload.data() + offset, sizeof( count ) );
        offset += sizeof( count );

        if ( count > ( payload.size() - offset ) / sizeof( typename List::value_type ) ) {
            return false;
        }

        const auto bytes{ static_cast<usize>( count ) * sizeof( typename List::value_type ) };
        list.resize( static_cast<usize>( count ) );
        std::memcpy( list.data(), payload.data() + offset, bytes );
        offset += bytes;
        return true;
    }

    auto Fracture::GetBondLevel( const FractureBond &bond ) const -> u32 {
        const auto &a{ mPieces[bond.mPieces.x].mClusters };
        const auto &b{ mPieces[bond.mPieces.y].mClusters };
        u32 level{};

        while ( level + 1 < mLevelCount && a[level] == b[level] ) {
            ++level;
        }

        return level;
    }

    auto Fracture::IsValid() const -> bool {
        const auto isRange{ []( const u32 first, const u32 count, const usize size ) { return u64{ first } + count <= size; } };

        return !mPieces.empty() && mLevelCount >= 1 && mLevelCount <= kMaxFractureLevels &&
               eastl::all_of( mPieces.begin(), mPieces.end(), [&]( const FracturePiece &piece ) {
                   return isRange( piece.mFirstHull, piece.mHullCount, mHulls.size() ) && isRange( piece.mFirstSection, piece.mSectionCount, mSections.size() );
               } ) &&
               eastl::all_of( mBonds.begin(), mBonds.end(), [&]( const FractureBond &bond ) {
                   return bond.mPieces.x < mPieces.size() && bond.mPieces.y < mPieces.size() && bond.mPieces.x != bond.mPieces.y;
               } ) &&
               eastl::all_of( mHulls.begin(), mHulls.end(), [&]( const FractureHull &hull ) {
                   return isRange( hull.mFirstPoint, hull.mPointCount, mPoints.size() );
               } ) &&
               eastl::all_of( mSections.begin(), mSections.end(), [&]( const FractureSection &section ) {
                   if ( !isRange( section.mFirstVertex, section.mVertexCount, mVertices.size() ) || !isRange( section.mFirstIndex, section.mIndexCount, mIndices.size() ) ||
                        ( section.mMaterial != kInsideMaterial && section.mMaterial >= mMaterialCount ) ) {
                       return false;
                   }

                   const auto *first{ mIndices.data() + section.mFirstIndex };
                   return eastl::all_of( first, first + section.mIndexCount, [&]( const u32 index ) { return index < section.mVertexCount; } );
               } );
    }

    auto Fracture::Save( const filesystem::Path &path ) const -> void {
        MKT_BEGIN_PROFILER();

        eastl::vector<ubyte> payload{};
        Append( payload, mPieces.data(), mPieces.size() );
        Append( payload, mBonds.data(), mBonds.size() );
        Append( payload, mHulls.data(), mHulls.size() );
        Append( payload, mPoints.data(), mPoints.size() );
        Append( payload, mSections.data(), mSections.size() );
        Append( payload, mVertices.data(), mVertices.size() );
        Append( payload, mIndices.data(), mIndices.size() );
        Append( payload, mSlotNames.data(), mSlotNames.size() );
        Append( payload, mRecipe.data(), mRecipe.size() );

        eastl::vector<ubyte> stored( ZSTD_compressBound( payload.size() ) );
        const auto bytes{ ZSTD_compress( stored.data(), stored.size(), payload.data(), payload.size(), kCompressionLevel ) };

        if ( ZSTD_isError( bytes ) ) {
            MKT_THROW_RUNTIME_ERROR( "The pieces could not be compressed." );
        }

        const FileHeader header{
            .mLevelCount = mLevelCount,
            .mMaterialCount = mMaterialCount,
            .mBytes = payload.size(),
            .mStoredBytes = bytes,
        };

        std::ofstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        file.write( reinterpret_cast<const char *>( &header ), sizeof( header ) );
        file.write( reinterpret_cast<const char *>( stored.data() ), static_cast<std::streamsize>( bytes ) );

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( "The file of pieces could not be written." );
        }
    }

    static auto Read( const std::filesystem::path &path ) -> eastl::shared_ptr<const Fracture> {
        std::ifstream file{ path, std::ios::binary };
        FileHeader header{};

        if ( !file.read( reinterpret_cast<char *>( &header ), sizeof( header ) ) || header.mMagic != kMagic || header.mVersion != kVersion ||
             header.mBytes > kMaxPayload || header.mStoredBytes > ZSTD_compressBound( static_cast<usize>( header.mBytes ) ) ) {
            return {};
        }

        eastl::vector<ubyte> stored( static_cast<usize>( header.mStoredBytes ) );
        eastl::vector<ubyte> payload( static_cast<usize>( header.mBytes ) );

        if ( !file.read( reinterpret_cast<char *>( stored.data() ), static_cast<std::streamsize>( stored.size() ) ) ||
             ZSTD_decompress( payload.data(), payload.size(), stored.data(), stored.size() ) != payload.size() ) {
            return {};
        }

        auto fracture{ eastl::make_shared<Fracture>() };
        fracture->mLevelCount = header.mLevelCount;
        fracture->mMaterialCount = header.mMaterialCount;
        usize offset{};

        const bool isWhole{ Take( payload, offset, fracture->mPieces ) && Take( payload, offset, fracture->mBonds ) && Take( payload, offset, fracture->mHulls ) &&
                            Take( payload, offset, fracture->mPoints ) && Take( payload, offset, fracture->mSections ) && Take( payload, offset, fracture->mVertices ) &&
                            Take( payload, offset, fracture->mIndices ) && Take( payload, offset, fracture->mSlotNames ) &&
                            Take( payload, offset, fracture->mRecipe ) };

        return isWhole && fracture->IsValid() ? eastl::shared_ptr<const Fracture>{ fracture } : nullptr;
    }

    /** What was read, as long as somebody uses it. */
    struct LoadedFracture {
        std::filesystem::file_time_type mWriteTime{};
        eastl::weak_ptr<const Fracture> mFracture{};
    };

    auto Fracture::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const Fracture> {
        MKT_BEGIN_PROFILER();

        static std::mutex sMutex{};
        static ankerl::unordered_dense::map<std::string, LoadedFracture> sLoaded{};

        const auto native{ path.GetPathTyped<std::filesystem::path>() };
        std::error_code error{};
        const auto writeTime{ std::filesystem::last_write_time( native, error ) };

        if ( error ) {
            return {};
        }

        const std::lock_guard lock{ sMutex };
        auto &loaded{ sLoaded[native.lexically_normal().generic_string()] };

        if ( auto fracture{ loaded.mFracture.lock() }; fracture && loaded.mWriteTime == writeTime ) {
            return fracture;
        }

        auto fracture{ Read( native ) };

        if ( !fracture ) {
            MKT_CORE_LOGGER_ERROR( "'{}' is not a file of pieces, or it is damaged.", path.GetC_Str() );
        }

        loaded = { .mWriteTime = writeTime, .mFracture = fracture };
        return fracture;
    }
}// namespace mikoto::asset
