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


// The graphics resources scripts hold ( GraphicsBuffer, ComputeShader and the other resource types of
// ScriptApi.yaml ), by number, and their lifetime with the world whose scripts made them.

#ifndef MIKOTO_SCRIPTING_API_SCRIPT_GRAPHICS_HH
#define MIKOTO_SCRIPTING_API_SCRIPT_GRAPHICS_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::scripting {

    /** Lifetime of what scripts made on the graphics card. */
    class ScriptGraphics final {
    public:
        /** Before the scripts of an update: what the last one drew is over. */
        static auto BeginUpdate( scene::World &world ) -> void;

        /** The world's scripts are gone. Says in the Console what they forgot to let go of. */
        static auto EndSession( scene::World &world ) -> void;
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_API_SCRIPT_GRAPHICS_HH
