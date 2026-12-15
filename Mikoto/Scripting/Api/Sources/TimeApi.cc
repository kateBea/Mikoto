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

#include <glm/common.hpp>

#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // Unity caps its time scale at 100; past that a frame's step outruns the physics substeps.
    static constexpr core::f32 kMaxTimeScale{ 100.0f };

    auto Time::GetDeltaTime() -> core::f32 {
        const auto &clock{ ScriptContext::GetClock() };
        return clock.mInFixedUpdate ? clock.mFixedDelta : clock.mDelta;
    }

    auto Time::GetUnscaledDeltaTime() -> core::f32 {
        return ScriptContext::GetClock().mUnscaledDelta;
    }

    auto Time::GetFixedDeltaTime() -> core::f32 {
        return ScriptContext::GetClock().mFixedDelta;
    }

    auto Time::GetElapsed() -> core::f64 {
        return ScriptContext::GetClock().mElapsed;
    }

    auto Time::GetUnscaledElapsed() -> core::f64 {
        return ScriptContext::GetClock().mUnscaledElapsed;
    }

    // The world's scale: animation, physics and every other system slow down with scripts.
    auto Time::GetTimeScale() -> core::f32 {
        return ScriptContext::RequireCurrent().GetTimeScale();
    }

    auto Time::SetTimeScale( core::f32 value ) -> void {
        ScriptContext::RequireCurrent().SetTimeScale( glm::clamp( value, 0.0f, kMaxTimeScale ) );
    }

    auto Time::GetFrameCount() -> core::u32 {
        return ScriptContext::GetClock().mFrames;
    }

}// namespace mikoto::scripting::api
