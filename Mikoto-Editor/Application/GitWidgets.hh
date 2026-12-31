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

#ifndef MIKOTO_APPLICATION_GIT_WIDGETS_HH
#define MIKOTO_APPLICATION_GIT_WIDGETS_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    struct EditorState;
    struct GitCreation;
    class GitRepository;

    // What the Git panel, New Project and the footer have in common.

    /** Why git can't change files now, as a localization key; null when it can. */
    MKT_NODISCARD auto GetGitObstacle( const EditorState &state ) -> core::cstr;

    /** "Pull 2": the number only when there is something. */
    MKT_NODISCARD auto GetGitLabel( core::cstr key, core::u64 count ) -> eastl::string;

    /** A tick with its words beside it, which can be clicked too. @return Whether it changed. */
    auto DrawGitTick( core::cstr id, core::cstr key, bool &isTicked, bool isStrong = false ) -> bool;

    /** From the left of such a tick to its text. */
    MKT_NODISCARD auto GetGitTickInset() -> core::f32;

    /** Says that git isn't installed, with where to get it and a button to look again. */
    auto DrawGitMissing( GitRepository &git ) -> void;

    /** Asks what a new repository has. */
    auto DrawGitCreation( GitRepository &git, GitCreation &creation ) -> void;

    /** How much room the footer's icon needs, with the branch and the number of changed files. */
    MKT_NODISCARD auto GetGitFooterWidth( const GitRepository &git ) -> core::f32;

    /** The footer's icon; a click opens a small menu above it. @return Whether the Git panel should open. */
    MKT_NODISCARD auto DrawGitFooter( GitRepository &git, const EditorState &state ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_GIT_WIDGETS_HH
