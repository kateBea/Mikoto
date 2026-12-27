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


#ifndef MIKOTO_SCENE_FAR_GROVES_HH
#define MIKOTO_SCENE_FAR_GROVES_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {

    class World;

    /** A mesh that stands in a cell, for drawing its model's card while the cell isn't loaded. */
    struct FarMesh {
        /** Its place, from its grove's origin: the rows of a 3 x 4 matrix. */
        eastl::array<core::float4, 3> mPlace{};
        core::u32 mModel{};/**< in FarGroves::mModels */
        core::u32 mMeshIndex{};
    };

    /** What stands close together in one cell of a partitioned world. */
    struct FarGrove {
        core::u64 mCell{};/**< CellCoordinates::GetKey */
        core::i32 mX{};   /**< in groves, over the whole world */
        core::i32 mZ{};

        core::double3 mOrigin{};
        eastl::vector<FarMesh> mMeshes{};

        /** The roots of the hierarchies in it; not saved. */
        eastl::vector<core::u64> mRoots{};
    };

    /** Every grove of a partitioned world: what is known about a cell without loading it. */
    struct FarGroves {
        /** A cell is cut into as many groves as come closest to this size, in meters. */
        static constexpr core::f64 kGroveSize{ 64.0 };

        /** Texels along each side of a grove's pictures: they are only for where it looks as small. */
        static constexpr core::u32 kPictureResolution{ 64 };

        eastl::vector<filesystem::Path> mModels{};
        eastl::vector<FarGrove> mGroves{};

        /** @param roots The streamed hierarchies of @p world. */
        MKT_NODISCARD static auto Collect( const World &world, eastl::span<const core::u64> roots, core::f64 cellSize ) -> FarGroves;

        /** Beside the cooked cells, in @p directory. */
        auto Save( const filesystem::Path &directory ) const -> void;
        /** Empty without a file, or with one that can't be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &directory ) -> FarGroves;

        /** What the pictures of a whole grove are saved beside ( asset::Impostor::GetPath ). */
        MKT_NODISCARD static auto GetPicturePath( const filesystem::Path &directory, const FarGrove &grove ) -> filesystem::Path;
    };
}

#endif// MIKOTO_SCENE_FAR_GROVES_HH
