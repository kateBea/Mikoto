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


#ifndef MIKOTO_MULTIPLAYER_ACTOR_BINDING_HH
#define MIKOTO_MULTIPLAYER_ACTOR_BINDING_HH

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/MovementBuffer.hh>
#include <Multiplayer/Replication.hh>

#include <Scripting/Behaviour/BehaviourSchema.hh>

namespace mikoto::animation {
    class AnimationGraphInstance;
}

namespace mikoto::scene {
    class Actor;
    class World;
    struct BehaviourSlot;
}

namespace mikoto::scripting::api {
    struct AnimatableProperty;
}

namespace mikoto::multiplayer {

    using SchemaHandle = eastl::shared_ptr<const scripting::BehaviourSchema>;

    /** What the project's classes replicate, looked up once each. */
    class SchemaCache final {
    public:
        explicit SchemaCache() = default;

        auto Clear() -> void;

        /** Never empty: a class that can't be read replicates nothing. */
        MKT_NODISCARD auto Find( const scene::BehaviourSlot &slot ) -> SchemaHandle;

    private:
        ankerl::unordered_dense::map<std::string, SchemaHandle> mSchemas{};
    };

    /**
     * The values of one actor that travel: where they are read on the server and written on a client. After the common ones
     * come its animator, the component properties its NetworkActor names, and the replicated fields of its behaviours, so both
     * sides number them alike.
     */
    class ActorBinding final {
    public:
        explicit ActorBinding( scene::World &world, core::u64 actor, SchemaCache &schemas );

        /** The server: every value as it is now. A script hears of its fields that have changed ( OnChanged ). */
        MKT_NODISCARD auto Capture() -> ActorValues;

        /** A client: takes over a value behind the common ones.
         * @param keepsPrediction Leaves what this machine predicts by itself: its animator and predicted fields.
         */
        auto Apply( core::usize value, ByteView bytes, bool keepsPrediction ) -> void;

        /** Tells the scripts which of their replicated fields have changed, while nobody else has to know them. */
        auto HearChanges() -> void;

        /** A client: values that had to wait, such as those of an animator that was still loading. */
        auto ApplyWaiting() -> void;

        /** One of its behaviours, by its place in the list. */
        struct Script {
            core::u64 mSlot{};
            SchemaHandle mSchema{};
        };

        MKT_NODISCARD auto GetScripts() const -> const eastl::vector<Script> &;

        /** Its predicted fields, as saved fields; "{}" without any. */
        MKT_NODISCARD auto CapturePredicted( const Script &script ) const -> eastl::string;

        /** The names of all values, for the Network panel. */
        MKT_NODISCARD auto GetValueNames() const -> eastl::vector<eastl::string>;

        MKT_NODISCARD auto GetActor() const -> scene::Actor *;
        MKT_NODISCARD auto GetActorID() const -> core::u64;

    private:
        // [Internal types]
        struct Field {
            core::usize mScript{};
            const scripting::BehaviourField *mField{};
            eastl::string mText{}; // as it was last seen, in the saved form
            Bytes mBytes{};
            bool mIsKnown{};
        };

    private:
        // [Internal usage]
        auto CaptureFields( ActorValues &values ) -> void;
        auto ApplyField( Field &field, ByteView bytes, bool keepsPrediction ) -> void;
        auto ApplyAnimator( ByteView bytes ) -> bool;

        MKT_NODISCARD auto CaptureAnimator() const -> Bytes;
        MKT_NODISCARD auto FindGraph() const -> animation::AnimationGraphInstance *;

    private:
        scene::World &mWorld;
        core::u64 mActor{};
        core::u64 mAnimated{}; // the actor with its animator

        eastl::vector<const scripting::api::AnimatableProperty *> mProperties{};
        eastl::vector<Script> mScripts{};
        eastl::vector<Field> mFields{};
        eastl::vector<eastl::string> mCaptured{}; // by script: everything it had to say

        // How often each trigger was set on the server when it was last looked at.
        eastl::vector<core::u8> mTriggers{};
        Bytes mWaitingAnimator{};
        bool mHasTriggers{};
    };

    /** Where the server says an actor is: what physics has reached, or its transform. */
    MKT_NODISCARD auto CaptureMovement( scene::World &world, scene::Actor &actor ) -> Movement;

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_ACTOR_BINDING_HH
