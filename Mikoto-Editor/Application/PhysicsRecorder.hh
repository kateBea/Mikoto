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

#ifndef MIKOTO_EDITOR_PHYSICS_RECORDER_HH
#define MIKOTO_EDITOR_PHYSICS_RECORDER_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::physics {
    class PhysicsReplay;
    class PhysicsSceneBridge;
}

namespace mikoto::editor {

    struct EditorState;

    /** Records the physics of a run, and shows a recording step by step in the viewport: the *Recording*
     * section of the Simulation Settings. Recordings lie in the project's .mikoto/Recordings folder.
     */
    class PhysicsRecorder {
    public:
        auto Draw( const EditorState &state, physics::PhysicsSceneBridge &physics ) -> void;

    private:
        // [Internal usage]
        auto FindRecordings() -> void;
        auto Open( physics::PhysicsSceneBridge &physics, const filesystem::Path &file ) -> void;
        auto DrawRecordButton( const EditorState &state, physics::PhysicsSceneBridge &physics ) -> void;
        auto DrawRecordings( physics::PhysicsSceneBridge &physics ) -> void;
        auto DrawTimeline( physics::PhysicsSceneBridge &physics, physics::PhysicsReplay &replay ) -> void;

    private:
        // What there is, the newest first, and which one is shown.
        eastl::vector<filesystem::Path> mRecordings{};
        filesystem::Path mShown{};
        eastl::string mError{};

        filesystem::Path mRecordingFile{}; /**< of the run being recorded */

        // Playing back.
        core::f64 mTime{};
        bool mIsPlaying{};
        bool mIsListed{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_PHYSICS_RECORDER_HH
