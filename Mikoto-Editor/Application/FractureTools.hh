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


#ifndef MIKOTO_EDITOR_FRACTURE_TOOLS_HH
#define MIKOTO_EDITOR_FRACTURE_TOOLS_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Application/FractureRecipe.hh>
#include <Application/MeshFracturer.hh>

namespace mikoto::scene {
    class Actor;
    class World;
    struct DestructibleComponent;
}

namespace mikoto::editor {

    /** What something is made of: how it is cut, and how it breaks. */
    enum class BreakableMaterial : core::u8 {
        eConcrete,
        eBrick,
        eGlass,
        eWood,
        eCount
    };

    /** The localization keys of the materials, in the order of BreakableMaterial. */
    inline constexpr eastl::array<core::cstr, static_cast<core::usize>( BreakableMaterial::eCount )> kBreakableMaterialKeys{
        "breakable_concrete",
        "breakable_brick",
        "breakable_glass",
        "breakable_wood",
    };

    /** Weight, strength and surface; leaves files, anchors and debris as they are. */
    auto ApplyBreakableMaterial( scene::DestructibleComponent &component, BreakableMaterial material ) -> void;

    /** Cuts that suit a material, for something of this size in metres. */
    MKT_NODISCARD auto MakeFractureRecipe( BreakableMaterial material, const core::float3 &size ) -> FractureRecipe;

    /** The meshes that the pieces of an actor will stand for, in its space. */
    MKT_NODISCARD auto CollectFractureSources( const scene::World &world, const scene::Actor &actor, bool includesChildren ) -> eastl::vector<FractureSource>;

    /** Safe on a worker. @throws If the picture can't be read. */
    MKT_NODISCARD auto LoadFracturePicture( const filesystem::Path &path ) -> FracturePicture;

    /** An edge of a piece, in the space of the actor. */
    struct FractureEdge {
        core::float3 mFrom{};
        core::float3 mTo{};
        core::u32 mPiece{};
    };

    /** Where the faces of the pieces meet at an angle: enough to see their shapes. */
    MKT_NODISCARD auto FindFractureEdges( const asset::Fracture &fracture ) -> eastl::vector<FractureEdge>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_FRACTURE_TOOLS_HH
