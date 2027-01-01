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

#include <EASTL/numeric_limits.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Platform/InputSystem.hh>

#include <Graphics/Modules/Gui/Canvas.hh>
#include <Graphics/Modules/Gui/CanvasStream.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Game/GameTouch.hh>

namespace mikoto::scripting {

    using namespace mikoto::core;

    // No finger has this number.
    static constexpr u64 kPointerFinger{ eastl::numeric_limits<u64>::max() };

    auto UpdateGameTouch( scene::World &world, const scene::Camera &camera, const GameTouchArea &area ) -> void {
        auto *input{ platform::InputSystem::GetPtr() };
        auto *service{ ScriptingService::GetPtr() };

        if ( !input || !service ) {
            return;
        }

        const auto size{ glm::max( area.mSize, float2{ 1.0f } ) };
        eastl::vector<graphics::CanvasFinger> fingers{};
        eastl::vector<GameTouch> touches{};

        for ( const auto &touch: input->GetTouches() ) {
            const auto place{ ( touch.mPosition - area.mPosition ) / size };
            touches.push_back( { .mTouch = touch, .mViewPosition = place } );

            if ( touch.IsDown() ) {
                fingers.push_back( { .mId = touch.mFinger, .mPosition = place, .mIsNew = touch.mPhase == platform::TouchPhase::eBegan } );
            }
        }

        // The system moves the mouse with the first finger, which is here already.
        if ( touches.empty() && area.mIsPointerDown ) {
            fingers.push_back( { .mId = kPointerFinger, .mPosition = area.mPointer, .mIsNew = area.mIsPointerNew } );
        }

        input->SetTouchGamepad( graphics::UpdateCanvasFingers( world, camera, fingers, input->HasTouchScreen() ) );
        service->SetTouches( eastl::move( touches ) );
    }

    auto CancelGameTouch() -> void {
        if ( auto *input{ platform::InputSystem::GetPtr() } ) {
            input->SetTouchGamepad( eastl::nullopt );
        }

        if ( auto *service{ ScriptingService::GetPtr() } ) {
            service->SetTouches( {} );
        }
    }
}// namespace mikoto::scripting
