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

#include <Platform/InputSystem.hh>

#include <Scripting/Game/GameCursor.hh>

namespace mikoto::scripting {

    auto GameCursor::SetVisible( const bool isVisible ) -> void {
        mIsVisible = isVisible;
    }

    auto GameCursor::SetLock( const GameCursorLock lock ) -> void {
        mLock = lock;
    }

    auto GameCursor::Update( platform::IWindow &window, const platform::WindowArea &area, const bool isHeld ) -> void {
        const auto lock{ isHeld ? mLock : GameCursorLock::eNone };
        const auto shown{ isHeld && !mIsVisible ? platform::CursorMode::eHidden : platform::CursorMode::eNormal };
        const auto mode{ lock == GameCursorLock::eLocked ? platform::CursorMode::eDisabled : shown };
        const auto wanted{ lock == GameCursorLock::eConfined ? eastl::make_optional( area ) : eastl::nullopt };

        // Before the mode: a locked cursor has an area of its own.
        if ( mArea && !wanted ) {
            window.SetCursorArea( eastl::nullopt );
        }

        if ( mode != mMode ) {
            const bool jumps{ mode == platform::CursorMode::eDisabled || mMode == platform::CursorMode::eDisabled };

            // Over the game, or its clicks would land on what was under the cursor before.
            if ( mode == platform::CursorMode::eDisabled ) {
                window.SetCursorPos( core::float2{ area.mPosition } + core::float2{ area.mSize } * 0.5f );
            }

            window.SetCursorMode( mode );
            mMode = mode;

            if ( auto *input{ platform::InputSystem::GetPtr() }; input && jumps ) {
                input->SkipMouseJump();
            }
        }

        if ( wanted && mArea != wanted ) {
            window.SetCursorArea( wanted );
        }

        mArea = wanted;
    }

    auto GameCursor::End( platform::IWindow &window ) -> void {
        Update( window, {}, false );
        mIsVisible = true;
        mLock = GameCursorLock::eNone;
    }

    auto GameCursor::IsVisible() const -> bool {
        return mIsVisible;
    }

    auto GameCursor::GetLock() const -> GameCursorLock {
        return mLock;
    }

    auto GameCursor::IsLocked() const -> bool {
        return mMode == platform::CursorMode::eDisabled;
    }

}// namespace mikoto::scripting
