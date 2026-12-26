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

#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_SURFACE_TILES_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_SURFACE_TILES_HH

#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>

namespace mikoto::renderer {

    /**
     * The picture in tiles of 8 x 8 pixels, sorted into lists by what their pixels need, so that each
     * list gets a shader of its own ( base/SurfaceTiles.slang ). One pass looks at every tile and fills
     * the lists; then each list is dispatched, with a size only the GPU knows.
     */
    class SurfaceTiles final {
    public:
        static constexpr core::u32 kTileSize{ 8 };

        /** What shaders find the lists with ( SurfaceTileLists ). */
        struct Lists {
            core::u64 mTiles{};
            core::u64 mArguments{};
            core::u32 mListCount{};
            core::u32 mCapacity{};
        };

        auto CreateResources( FrameGraph &graph, eastl::string_view name, core::u32 listCount, core::uint2 viewSize ) -> void;

        /** Empties the lists, before the pass that fills them. */
        auto DeclareReset( FGTask &task ) const -> void;
        auto Reset( TransferContext &context ) const -> void;

        /** The pass that fills them: one group per tile of the view. */
        auto DeclareSort( FGTask &task ) const -> void;
        MKT_NODISCARD auto GetSortLists( ComputeContext &context ) const -> Lists;
        auto DispatchSort( ComputeContext &context ) const -> void;

        /** A pass that works on one of them. */
        auto DeclareDispatch( FGTask &task ) const -> void;
        MKT_NODISCARD auto GetLists( ComputeContext &context ) const -> Lists;
        auto Dispatch( ComputeContext &context, core::u32 list ) const -> void;

    private:
        FGBufferHandle mTiles{};
        FGBufferHandle mArguments{};

        core::u32 mListCount{};
        core::uint2 mTileCount{};
    };
}

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_SURFACE_TILES_HH
