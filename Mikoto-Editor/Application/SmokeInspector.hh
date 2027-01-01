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


#ifndef MIKOTO_EDITOR_SMOKE_INSPECTOR_HH
#define MIKOTO_EDITOR_SMOKE_INSPECTOR_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>

#include <Graphics/Modules/Atmosphere/Smoke.hh>

namespace mikoto::scene {
    class Actor;
    class World;
    struct SmokeComponent;
}

namespace mikoto::editor {

    /** The Inspector's smoke section: its look, how it moves, what blows it out, and importing clips. */
    class SmokeInspector final {
    public:
        /** True in the frame a value of the component changed. */
        auto DrawSmoke( scene::World &world, scene::Actor &actor ) -> bool;

    private:
        auto DrawClip( scene::SmokeComponent &smoke, core::u64 actor ) -> bool;

    private:
        /** Files chosen, not imported yet. */
        graphics::SmokeClipImportSettings mSettings{};
        eastl::unique_ptr<graphics::SmokeClipImport> mImport{};
        core::u64 mActor{}; /**< whose clip it will be */
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_SMOKE_INSPECTOR_HH
