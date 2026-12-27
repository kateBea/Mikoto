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

#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Renderer/VirtualGeometry/VirtualMesh.hh>

namespace mikoto::renderer {

    using namespace core;

    VirtualMesh::VirtualMesh( const VirtualMeshDescription &description, VirtualMeshTables tables, eastl::vector<ubyte> pages )
        : mDescription{ description },
          mTables{ eastl::move( tables ) },
          mPages{ eastl::move( pages ) },
          mSource{ .mBytes = mPages.size() } {
    }

    VirtualMesh::VirtualMesh( const VirtualMeshDescription &description, VirtualMeshTables tables, const VirtualMeshSource &source )
        : mDescription{ description },
          mTables{ eastl::move( tables ) },
          mSource{ source } {
    }

    auto VirtualMesh::MoveToFile( const VirtualMeshSource &source ) -> void {
        mSource = source;
        mPages.clear();
        mPages.shrink_to_fit();
    }

    auto VirtualMesh::GetCoarser( const u32 group ) const -> eastl::span<const u32> {
        const auto first{ mTables.mLinks.mFirst[group] };
        return { mTables.mLinks.mCoarser.data() + first, mTables.mLinks.mFirst[group + 1] - first };
    }

    auto VirtualMesh::GetPageBytes( const u32 group ) const -> u32 {
        const u64 first{ u64{ mTables.mGroups[group].mPage } * kVirtualPageAlignment };
        const u64 last{ group + 1 < mTables.mGroups.size() ? u64{ mTables.mGroups[group + 1].mPage } * kVirtualPageAlignment : mSource.mBytes };
        return static_cast<u32>( last - first );
    }

    auto VirtualPageReader::Read( const VirtualMesh &mesh, const u32 group, const eastl::span<ubyte> target ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto &source{ mesh.GetSource() };
        const u64 offset{ u64{ mesh.GetGroups()[group].mPage } * kVirtualPageAlignment };
        const auto bytes{ mesh.GetPageBytes( group ) };

        if ( target.size() < bytes || offset + bytes > source.mBytes ) {
            return false;
        }

        if ( const auto pages{ mesh.GetPages() }; !pages.empty() ) {
            std::memcpy( target.data(), pages.data() + offset, bytes );
            return true;
        }

        if ( !( mPath == source.mFile ) || !mFile ) {
            mPath = source.mFile;
            mStamp = 0;
            mFile = std::ifstream{ source.mFile.GetPathTyped<std::filesystem::path>(), std::ios::binary };
            mFile.read( reinterpret_cast<char *>( &mStamp ), sizeof( mStamp ) );
        }

        if ( !mFile || mStamp != source.mStamp ) {
            return false;
        }

        mFile.seekg( static_cast<std::streamoff>( source.mOffset + offset ) );
        mFile.read( reinterpret_cast<char *>( target.data() ), static_cast<std::streamsize>( bytes ) );
        return static_cast<bool>( mFile );
    }
}// namespace mikoto::renderer
