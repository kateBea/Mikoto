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

#ifndef MIKOTO_SCRIPTING_API_OWN_SURFACE_HH
#define MIKOTO_SCRIPTING_API_OWN_SURFACE_HH

#include <Core/Core.hh>

namespace mikoto::material {
    class SurfaceMaterial;
}

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::scripting::api {

    /** The actor's surface material as its own copy, made once, so that others who share the file keep
     * theirs ( what the Renderer's setters write to ). Throws a ScriptError without one. */
    MKT_NODISCARD auto TakeOwnSurface( scene::Actor &actor ) -> material::SurfaceMaterial &;

}// namespace mikoto::scripting::api

#endif// MIKOTO_SCRIPTING_API_OWN_SURFACE_HH
