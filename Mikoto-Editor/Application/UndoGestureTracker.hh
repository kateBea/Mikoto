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

#ifndef MIKOTO_APPLICATION_UNDO_GESTURE_TRACKER_HH
#define MIKOTO_APPLICATION_UNDO_GESTURE_TRACKER_HH

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/utility.h>

#include <Application/UndoHistory.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    /**
     * @brief Records one undo step per finished edit gesture in one ImGui window.
     *
     * Every widget of the window takes part without code of its own:
     * - A mouse press or release over the window, or a key while it has focus, can start an
     *   edit. The window's document is captured before its widgets see that input.
     * - The gesture ends once no widget of the window is active and no popup is open ( a
     *   drag released, a checkbox clicked, a combo item picked, a drop delivered ).
     * - The document is captured again; a step is recorded only when it differs.
     *
     * Widgets report Activated and DeactivatedAfterEdit for this pattern:
     * https://github.com/ocornut/imgui/issues/1875. The before/after comparison decides
     * instead of the edit flags, which some widgets raise without a change
     * ( https://github.com/ocornut/imgui/issues/6722 ).
     *
     * @tparam Snapshot A copyable capture of the document, comparable with ==.
     */
    template<typename Snapshot>
    class UndoGestureTracker final {
    public:
        using Capture = eastl::function<eastl::optional<Snapshot>()>;
        using Record = eastl::function<void( Snapshot before, Snapshot after )>;

        /** @brief Call inside the window, before its widgets. */
        auto Begin( const UndoHistory &history, const Capture &capture ) -> void {
            if ( !history.IsRecording() ) {
                mBefore.reset();
                return;
            }

            // Undo, redo or another recorder changed the document since it was captured.
            if ( mBefore && history.GetVersion() != mVersion ) {
                mBefore.reset();
            }

            if ( mBefore || OwnsActiveItem() || !IsStartingInput() ) {
                return;
            }

            mBefore = capture();
            mVersion = history.GetVersion();
        }

        /** @brief Call inside the window, after its widgets. Records the gesture once it ends. */
        auto End( const UndoHistory &history, const Capture &capture, const Record &record ) -> void {
            constexpr ImGuiPopupFlags kAnyPopup{ ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel };

            if ( !mBefore || OwnsActiveItem() || ImGui::IsPopupOpen( "", kAnyPopup ) ) {
                return;
            }

            auto before{ eastl::move( *mBefore ) };
            mBefore.reset();

            if ( !history.IsRecording() || history.GetVersion() != mVersion ) {
                return;
            }

            if ( auto after{ capture() }; after && !( *after == before ) ) {
                record( eastl::move( before ), eastl::move( *after ) );
            }
        }

        /** @brief Forgets a gesture in progress, when the window switches to another document. */
        auto Reset() -> void {
            mBefore.reset();
        }

    private:
        // [Internal usage]
        MKT_NODISCARD static auto IsStartingInput() -> bool {
            constexpr ImGuiHoveredFlags kHovered{ ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem };

            // Releases count too: a drag and drop is delivered on release.
            if ( ImGui::IsWindowHovered( kHovered ) ) {
                for ( ImGuiMouseButton button{}; button < ImGuiMouseButton_COUNT; ++button ) {
                    if ( ImGui::IsMouseClicked( button ) || ImGui::IsMouseReleased( button ) ) {
                        return true;
                    }
                }
            }

            if ( !ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows ) ) {
                return false;
            }

            if ( ImGui::GetIO().InputQueueCharacters.Size > 0 ) {
                return true;
            }

            for ( core::i32 key{ ImGuiKey_NamedKey_BEGIN }; key < ImGuiKey_NamedKey_END; ++key ) {
                if ( ImGui::IsKeyPressed( static_cast<ImGuiKey>( key ), false ) ) {
                    return true;
                }
            }

            return false;
        }

        /** @brief True while a widget of this window ( or its child windows ) is being used. */
        MKT_NODISCARD static auto OwnsActiveItem() -> bool {
            const auto &context{ *ImGui::GetCurrentContext() };
            const auto *window{ ImGui::GetCurrentWindow() };

            return context.ActiveId != 0 && context.ActiveIdWindow && window &&
                   context.ActiveIdWindow->RootWindow == window->RootWindow;
        }

    private:
        eastl::optional<Snapshot> mBefore{};
        core::u64 mVersion{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_UNDO_GESTURE_TRACKER_HH
