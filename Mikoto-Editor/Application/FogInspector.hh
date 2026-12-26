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

#ifndef MIKOTO_EDITOR_FOG_INSPECTOR_HH
#define MIKOTO_EDITOR_FOG_INSPECTOR_HH

#include <Core/Core.hh>

namespace mikoto::scene {
    class FogComponent;
}

namespace mikoto::editor {

    /** What the Inspector's fog section offers beyond the volume itself: ready-made fog, and density as visibility. */
    class FogInspector final {
    public:
        /** A menu of ready-made fog. The chosen one gets a material of its own; true when one was chosen. */
        static auto DrawPresets( scene::FogComponent &fog ) -> bool;

        /** How far one can see, in metres, which sets the density. */
        static auto DrawVisibility( scene::FogComponent &fog ) -> bool;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_FOG_INSPECTOR_HH
