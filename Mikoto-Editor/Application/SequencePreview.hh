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


#ifndef MIKOTO_EDITOR_APPLICATION_SEQUENCE_PREVIEW_HH
#define MIKOTO_EDITOR_APPLICATION_SEQUENCE_PREVIEW_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Scene/WorldPreview.hh>
#include <Sequencer/SequenceInstance.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::editor {

    /** Shows the sequence that is open in the Sequencer in the edited scene, at a time or playing. The scene
     * itself keeps its values: whoever saves, copies or plays it finds them. */
    class SequencePreview final : public scene::IWorldPreview {
    public:
        SequencePreview() = default;
        SequencePreview( const SequencePreview & ) = delete;
        auto operator=( const SequencePreview & ) -> SequencePreview & = delete;

        /** Which sequence to show; none ends the preview. */
        auto SetSequence( const filesystem::Path &path ) -> void;

        auto Show( scene::World &world, core::f64 ticks ) -> void;
        auto Play( scene::World &world, bool loops ) -> void;
        auto Pause() -> void;

        /** Goes on by @p seconds when it plays, and follows edits of the sequence. Once a frame. */
        auto Update( core::f32 seconds ) -> void;

        auto Suspend() -> void override;
        auto Resume() -> void override;
        auto End() -> void override;

        ~SequencePreview() override;

        MKT_NODISCARD auto IsShown() const -> bool;
        MKT_NODISCARD auto IsPlaying() const -> bool;
        MKT_NODISCARD auto GetTime() const -> core::f64;
        MKT_NODISCARD auto GetSequence() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetInstance() const -> const sequencer::SequenceInstance *;

    private:
        // [Internal usage]
        auto Begin( scene::World &world ) -> void;
        auto Evaluate( core::f32 seconds ) -> void;

    private:
        filesystem::Path mPath{};
        scene::World *mWorld{};
        eastl::unique_ptr<sequencer::SequenceInstance> mInstance{};
        core::u64 mRevision{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SEQUENCE_PREVIEW_HH
