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


#ifndef MIKOTO_APPLICATION_COMPONENT_CATALOG_HH
#define MIKOTO_APPLICATION_COMPONENT_CATALOG_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::editor {

    /** The sections of the Add Component menu. */
    enum class ComponentCategory : core::u8 {
        eCore,
        eRendering,
        ePhysics,
        eAudio,
        eUi,
    };

    /** A component the editor can add to an actor: the Add component menu and agents use these. */
    struct ComponentEntry {
        // The component's key in scene files.
        eastl::string_view mTypeName{};
        ComponentCategory mCategory{};
        eastl::string mLabel{};
        core::cstr mTranslation{};

        auto ( *mHas )( const scene::Actor &actor ) -> bool {};

        /** Absent from the actor, not excluded by another component, and simulated by the world's physics. */
        auto ( *mIsAvailable )( const scene::World *world, const scene::Actor &actor ) -> bool {};

        /** Adds the component with the defaults the editor gives new components. */
        auto ( *mAdd )( scene::Actor &actor ) -> void {};
    };

    /** Every addable component, by category in menu order. */
    MKT_NODISCARD auto GetComponentCatalog() -> eastl::span<const ComponentEntry>;

    /** The entry for a scene-file key ( "RigidBodyComponent" ), or null. */
    MKT_NODISCARD auto FindComponentEntry( eastl::string_view typeName ) -> const ComponentEntry *;

    MKT_NODISCARD auto GetCategoryName( ComponentCategory category ) -> core::cstr;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_COMPONENT_CATALOG_HH
