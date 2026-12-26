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

    VirtualMesh::VirtualMesh( const VirtualMeshDescription &description, eastl::vector<VirtualGroup> groups, eastl::vector<VirtualNode> nodes, VirtualMeshLinks links,
        eastl::vector<ubyte> pages )
        : mDescription{ description },
          mGroups{ eastl::move( groups ) },
          mNodes{ eastl::move( nodes ) },
          mLinks{ eastl::move( links ) },
          mPages{ eastl::move( pages ) },
          mSource{ .mBytes = mPages.size() } {
    }

    VirtualMesh::VirtualMesh( const VirtualMeshDescription &description, eastl::vector<VirtualGroup> groups, eastl::vector<VirtualNode> nodes, VirtualMeshLinks links,
        const VirtualMeshSource &source )
        : mDescription{ description },
          mGroups{ eastl::move( groups ) },
          mNodes{ eastl::move( nodes ) },
          mLinks{ eastl::move( links ) },
          mSource{ source } {
    }

    auto VirtualMesh::MoveToFile( const VirtualMeshSource &source ) -> void {
        mSource = source;
        mPages.clear();
        mPages.shrink_to_fit();
    }

    auto VirtualMesh::GetCoarser( const u32 group ) const -> eastl::span<const u32> {
        const auto first{ mLinks.mFirst[group] };
        return { mLinks.mCoarser.data() + first, mLinks.mFirst[group + 1] - first };
    }

    auto VirtualMesh::GetPageBytes( const u32 group ) const -> u32 {
        const u64 first{ u64{ mGroups[group].mPage } * kVirtualPageAlignment };
        const u64 last{ group + 1 < mGroups.size() ? u64{ mGroups[group + 1].mPage } * kVirtualPageAlignment : mSource.mBytes };
        return static_cast<u32>( last - first );
    }

    auto VirtualMesh::ReadPage( const u32 group, const eastl::span<ubyte> target ) const -> bool {
        MKT_BEGIN_PROFILER();

        const u64 offset{ u64{ mGroups[group].mPage } * kVirtualPageAlignment };
        const auto bytes{ GetPageBytes( group ) };

        if ( target.size() < bytes || offset + bytes > mSource.mBytes ) {
            return false;
        }

        if ( !mPages.empty() ) {
            std::memcpy( target.data(), mPages.data() + offset, bytes );
            return true;
        }

        std::ifstream file{ mSource.mFile.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        u64 stamp{};
        file.read( reinterpret_cast<char *>( &stamp ), sizeof( stamp ) );

        if ( !file || stamp != mSource.mStamp ) {
            return false;
        }

        file.seekg( static_cast<std::streamoff>( mSource.mOffset + offset ) );
        file.read( reinterpret_cast<char *>( target.data() ), static_cast<std::streamsize>( bytes ) );
        return static_cast<bool>( file );
    }
}// namespace mikoto::renderer
