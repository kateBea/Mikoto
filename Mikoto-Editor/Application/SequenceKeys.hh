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


#ifndef MIKOTO_EDITOR_APPLICATION_SEQUENCE_KEYS_HH
#define MIKOTO_EDITOR_APPLICATION_SEQUENCE_KEYS_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Scripting/Api/AnimatableProperties.hh>
#include <Sequencer/SequenceDocument.hh>
#include <Sequencer/SequenceValues.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}// namespace mikoto::scene

namespace mikoto::editor {

    /** The parts of a transform that get keys. */
    struct TransformParts {
        bool mPosition{ true };
        bool mRotation{ true };
        bool mScale{ true };

        MKT_NODISCARD auto IsAny() const -> bool;
    };

    /** Asks the Sequencer for a key of what an actor is like now: its transform, or a property. */
    struct SequenceKeyRequest {
        core::u64 mActor{};
        TransformParts mParts{};
        /** Such as Light.Intensity; empty for the transform. */
        eastl::string mProperty{};
    };

    /** The binding of an actor, added when it takes no part yet. */
    MKT_NODISCARD auto BindActor( sequencer::SequenceDocument &document, const scene::Actor &actor ) -> sequencer::SequenceID;

    /** The section of a track that a key at @p time belongs to: the one there, or the nearest, made longer; or
     * a new one as long as the sequence. */
    auto EnsureSection( sequencer::SequenceDocument &document, sequencer::SequenceTrack &track, sequencer::Tick time ) -> sequencer::SequenceSection &;

    /** Keys the transform the actor has now. Angles go on from the ones before instead of jumping a turn. */
    auto KeyTransform( sequencer::SequenceDocument &document, sequencer::SequenceID binding, const scene::Actor &actor, sequencer::Tick time, const TransformParts &parts ) -> void;

    /** Keys the value the property has now; false where the actor has none. */
    auto KeyProperty( sequencer::SequenceDocument &document, sequencer::SequenceID binding, scene::World &world, scene::Actor &actor,
        const scripting::api::AnimatableProperty &property, sequencer::Tick time ) -> bool;

    /** Keys how much of a morph target @p morphed shows now; it has a MorphTargetsComponent. */
    auto KeyMorph( sequencer::SequenceDocument &document, sequencer::SequenceID binding, const scene::World &world, const scene::Actor &morphed,
        eastl::string_view target, sequencer::Tick time ) -> void;

    /** Sets a key on every curve of a section without changing how it goes. */
    auto KeySection( const sequencer::SequenceTrack &track, sequencer::SequenceSection &section, sequencer::Tick time ) -> void;

    /** Puts the sections in the order of their starts. Where clips or cameras overlap, the later one comes in
     * over as long. */
    auto ArrangeSections( sequencer::SequenceTrack &track ) -> void;

    /** The angles, of all that turn the same way, nearest to @p reference. */
    MKT_NODISCARD auto UnrollAngles( const core::float3 &degrees, const core::float3 &reference ) -> core::float3;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SEQUENCE_KEYS_HH
