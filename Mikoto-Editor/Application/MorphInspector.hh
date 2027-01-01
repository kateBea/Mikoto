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

#ifndef MIKOTO_EDITOR_MORPH_INSPECTOR_HH
#define MIKOTO_EDITOR_MORPH_INSPECTOR_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <Core/Core.hh>

namespace mikoto::asset {
    class Model;
}

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::editor {

    /** The Inspector's sections for morph targets, for blinking and for a mouth that follows a voice. */
    class MorphInspector final {
    public:
        // True in the frame a value changed.

        static auto DrawMorphTargets( scene::World &world, scene::Actor &actor ) -> bool;
        static auto DrawBlink( scene::World &world, scene::Actor &actor ) -> bool;
        static auto DrawLipSync( scene::World &world, scene::Actor &actor ) -> bool;

        /** A list to search in, for a menu. @return The one that was picked, or null. */
        MKT_NODISCARD static auto DrawTargetList( eastl::span<const eastl::string> names ) -> const eastl::string *;

        /** The names of all morph targets of a model. */
        MKT_NODISCARD static auto GetNames( const asset::Model &model ) -> eastl::vector<eastl::string>;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_MORPH_INSPECTOR_HH
