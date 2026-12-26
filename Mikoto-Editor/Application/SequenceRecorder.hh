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


#ifndef MIKOTO_EDITOR_APPLICATION_SEQUENCE_RECORDER_HH
#define MIKOTO_EDITOR_APPLICATION_SEQUENCE_RECORDER_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Assets/AnimationRecording.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Scripting/Api/AnimatableProperties.hh>
#include <Sequencer/Curve.hh>
#include <Sequencer/SequenceDocument.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** Writes down what actors do while the game runs, and turns it into tracks: how they move, the poses of
     * characters, and the lens of cameras. What physics or a player did once can then be cut and changed like
     * any other animation. */
    class SequenceRecorder final {
    public:
        auto Start( scene::World &world, eastl::span<const core::u64> actors ) -> void;

        /** Takes this frame of the running world. */
        auto Update( scene::World &world ) -> void;

        /** Ends the recording and lays it into @p document from @p time on, with only the keys it needs. The
         * actors are those of @p scene, the one that is edited. Poses become clips beside @p file, the
         * sequence's; throws when one can't be written, after everything else is in place. */
        auto Finish( sequencer::SequenceDocument &document, const scene::World &scene, sequencer::Tick time, const filesystem::Path &file ) -> void;

        MKT_NODISCARD auto IsRecording() const -> bool;

    private:
        // [Internal types]
        struct PropertyKeys {
            const scripting::api::AnimatableProperty *mProperty{};
            eastl::vector<sequencer::CurveKey> mKeys{};
        };

        struct Track {
            core::u64 mActor{};
            core::float3 mDegrees{};
            eastl::array<eastl::vector<sequencer::CurveKey>, sequencer::kTransformChannels> mKeys{};
            /** Of a character: its poses. */
            eastl::unique_ptr<asset::AnimationRecording> mPoses{};
            /** Of a camera: its lens. */
            eastl::vector<PropertyKeys> mProperties{};
        };

    private:
        // [Internal usage]
        auto FinishProperties( Track &recorded, sequencer::SequenceDocument &document, sequencer::SequenceID binding, const sequencer::TickRange &range ) const -> void;
        auto FinishPoses( const Track &recorded, sequencer::SequenceDocument &document, sequencer::SequenceID binding, const sequencer::TickRange &range, const filesystem::Path &file ) const -> void;

    private:
        eastl::vector<Track> mTracks{};
        core::f64 mSeconds{};
        bool mRecording{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SEQUENCE_RECORDER_HH
