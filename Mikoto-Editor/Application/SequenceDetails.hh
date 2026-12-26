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


#ifndef MIKOTO_EDITOR_APPLICATION_SEQUENCE_DETAILS_HH
#define MIKOTO_EDITOR_APPLICATION_SEQUENCE_DETAILS_HH

#include <Application/SequenceTimeline.hh>
#include <Core/Core.hh>
#include <Sequencer/SequenceDocument.hh>

namespace mikoto::editor {

    struct EditorState;

    /** Draws the settings of what is selected in a sequence, or of the sequence itself.
     * @return Whether they changed. */
    auto DrawSequenceDetails( EditorState &state, sequencer::SequenceDocument &document, SequenceSelection &selection ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SEQUENCE_DETAILS_HH
