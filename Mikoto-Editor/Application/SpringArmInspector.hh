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

#ifndef MIKOTO_EDITOR_SPRING_ARM_INSPECTOR_HH
#define MIKOTO_EDITOR_SPRING_ARM_INSPECTOR_HH

#include <Core/Core.hh>

#include <Scene/Components/KeepInViewComponent.hh>
#include <Scene/Components/SpringArmComponent.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /**
     * The Inspector's spring arm section: target, arm, view, shoulder, collision, lag, aiming and lens; and the one of
     * an actor that is kept in view.
     */
    class SpringArmInspector final {
    public:
        /** True in the frame a value of the component changed. @p world names the target. */
        static auto DrawSpringArm( scene::SpringArmComponent &arm, const scene::World *world ) -> bool;
        static auto DrawKeepInView( scene::KeepInViewComponent &keep ) -> void;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_SPRING_ARM_INSPECTOR_HH
