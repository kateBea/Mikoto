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


#ifndef MIKOTO_APPLICATION_GROVE_PICTURES_HH
#define MIKOTO_APPLICATION_GROVE_PICTURES_HH

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Graphics/Modules/Geometry/ImpostorModule.hh>

#include <Scene/FarGroves.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /**
     * Photographs whole groves of a partitioned scene, one after the other: far away each shows as one card
     * ( graphics::FarGroveWorld ). The editor stays usable meanwhile.
     */
    class GrovePictures final {
    public:
        /** @param directory Where the scene's cooked cells lie. */
        auto Start( const scene::World &world, const filesystem::Path &directory ) -> void;
        auto Cancel() -> void;

        /** Hands @p baker the next grove when it has nothing to do; ends when another world is open. */
        auto Update( const scene::World *world, graphics::ImpostorBaker &baker ) -> void;

        MKT_NODISCARD auto IsRunning() const -> bool;
        MKT_NODISCARD auto GetCount() const -> core::usize;
        MKT_NODISCARD auto GetDone() const -> core::usize;

    private:
        const scene::World *mWorld{};
        filesystem::Path mDirectory{};
        eastl::vector<scene::FarGrove> mGroves{};
        core::usize mNext{};
    };
}

#endif// MIKOTO_APPLICATION_GROVE_PICTURES_HH
