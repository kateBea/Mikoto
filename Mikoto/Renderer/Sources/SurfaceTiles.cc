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

#include <EASTL/fixed_vector.h>

#include <Core/String.hh>

#include <Renderer/ForwardRenderer/Passes/SurfaceTiles.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr usize kUsualListCount{ 4 };

    // The arguments of one list's indirect dispatch: groups along each axis.
    static constexpr usize kArgumentBytes{ 3 * sizeof( u32 ) };

    auto SurfaceTiles::CreateResources( FrameGraph &graph, const eastl::string_view name, const u32 listCount, const uint2 viewSize ) -> void {
        mListCount = listCount;
        mTileCount = ( viewSize + kTileSize - 1u ) / kTileSize;

        // How many tiles each list holds, then the lists, each with room for the whole view.
        const usize words{ usize{ listCount } * ( 1 + usize{ mTileCount.x } * mTileCount.y ) };
        mTiles = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_Tiles", name ) )
            .SetSizeBytes( words * sizeof( u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        mArguments = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_TileArguments", name ) )
            .SetSizeBytes( listCount * kArgumentBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::IndirectDraw | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );
    }

    auto SurfaceTiles::DeclareReset( FGTask &task ) const -> void {
        task.CopyDestination( mTiles )
            .CopyDestination( mArguments );
    }

    auto SurfaceTiles::Reset( TransferContext &context ) const -> void {
        const eastl::fixed_vector<u32, kUsualListCount> counts( mListCount, 0u );
        const eastl::fixed_vector<uint3, kUsualListCount> arguments( mListCount, uint3{ 0, 1, 1 } );

        context.Upload( mTiles, 0, counts.data(), counts.size() * sizeof( u32 ) );
        context.Upload( mArguments, 0, arguments.data(), arguments.size() * kArgumentBytes );
    }

    auto SurfaceTiles::DeclareSort( FGTask &task ) const -> void {
        task.Writes( mTiles )
            .Writes( mArguments );
    }

    auto SurfaceTiles::GetSortLists( ComputeContext &context ) const -> Lists {
        Lists lists{ GetLists( context ) };
        lists.mArguments = context.GetAddress( mArguments );

        return lists;
    }

    auto SurfaceTiles::DispatchSort( ComputeContext &context ) const -> void {
        context.Dispatch( mTileCount.x, mTileCount.y, 1 );
    }

    auto SurfaceTiles::DeclareDispatch( FGTask &task ) const -> void {
        task.Reads( mTiles )
            .IndirectArguments( mArguments );
    }

    auto SurfaceTiles::GetLists( ComputeContext &context ) const -> Lists {
        return Lists{
            .mTiles = context.GetAddress( mTiles ),
            .mListCount = mListCount,
            .mCapacity = mTileCount.x * mTileCount.y,
        };
    }

    auto SurfaceTiles::Dispatch( ComputeContext &context, const u32 list ) const -> void {
        context.DispatchIndirect( mArguments, list * kArgumentBytes );
    }
}
