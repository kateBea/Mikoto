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


#ifndef MIKOTO_MULTIPLAYER_PREDICTION_HH
#define MIKOTO_MULTIPLAYER_PREDICTION_HH

#include <EASTL/deque.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ActorBinding.hh>
#include <Multiplayer/ByteStream.hh>
#include <Multiplayer/NetworkTypes.hh>

namespace mikoto::multiplayer {

    /** A behaviour that has ReadInput and Simulate, on an actor. */
    struct PredictedScript {
        core::u64 mActor{};
        core::u64 mSlot{};

        // What it is called between machines.
        NetworkID mNetworkID{};
        core::u8 mIndex{};
        PlayerID mOwner{};

        /** For its predicted fields; none where there is nobody to correct it. */
        const ActorBinding *mBinding{};
    };

    /**
     * Lets a player's own actor move at once instead of a round trip later. The owner's machine runs a step with the player's
     * input and sends the input. The server runs the same step with it and sends the result. When the two differ, the owner's
     * machine goes back to the server's result and runs its later inputs again.
     * https://gabrielgambetta.com/client-side-prediction-server-reconciliation.html
     */
    class Prediction final {
    public:
        explicit Prediction( scene::World &world );

        auto Reset() -> void;
        auto RemovePlayer( PlayerID player ) -> void;

        /** One step of what this machine decides by itself: alone, or the host's own player. */
        auto StepAlone( eastl::span<const PredictedScript> scripts, core::f32 step ) -> void;

        // The owner's machine.

        auto StepOwner( eastl::span<const PredictedScript> scripts, Tick tick, core::f32 step ) -> void;

        /** Keeps what the last step came to; once its physics is done. */
        auto KeepResult() -> void;

        /** The inputs the server hasn't used yet, the last few of them, so that a lost packet costs nothing. */
        auto WriteInputs( ByteWriter &writer ) const -> void;

        /** Takes in what the server's step came to, and corrects this machine's.
         * @return False for a message that makes no sense.
         */
        MKT_NODISCARD auto ReadResults( ByteReader &reader, eastl::span<const PredictedScript> scripts, Tick tick, core::f32 step ) -> bool;

        // The server.

        MKT_NODISCARD auto ReadInputs( PlayerID player, ByteReader &reader, Tick now ) -> bool;
        auto StepPlayer( PlayerID player, eastl::span<const PredictedScript> scripts, Tick tick, core::f32 step ) -> void;
        auto WriteResults( eastl::span<const PredictedScript> scripts, ByteWriter &writer ) const -> void;

        /** How many ticks the player's newest input is ahead of @p now; below 0 it comes too late. Nothing before the first. */
        MKT_NODISCARD auto GetLead( PlayerID player, Tick now ) const -> eastl::optional<core::i32>;

        /** Whether a step runs again now, and only its result matters. */
        MKT_NODISCARD auto IsReplaying() const -> bool;
        MKT_NODISCARD auto GetCorrectionCount() const -> core::u64;

    private:
        // [Internal types]

        /** Where a step has left an actor. */
        struct Result {
            core::double3 mPosition{};
            core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
            core::float3 mVelocity{};
            bool mIsGrounded{};
            eastl::string mFields{ "{}" };
        };

        /** What one behaviour got to do in a step. */
        struct Input {
            NetworkID mNetworkID{};
            core::u8 mIndex{};
            Bytes mBytes{};
            Result mResult{};
        };

        struct Step {
            Tick mTick{};
            eastl::vector<Input> mInputs{};
            bool mHasResult{};
        };

        /** A player's inputs that wait for their tick on the server. */
        struct PlayerInputs {
            eastl::deque<Step> mSteps{};
            Step mLast{};
            Tick mNewest{};
            core::u32 mMissed{}; // steps in a row without an input of their own
        };

    private:
        // [Internal usage]
        auto Simulate( const PredictedScript &script, ByteView input, core::f32 step ) -> void;
        auto Restore( const PredictedScript &script, const Result &result ) -> void;
        auto Replay( eastl::span<const PredictedScript> scripts, Tick from, core::f32 step ) -> void;

        MKT_NODISCARD auto ReadInput( const PredictedScript &script ) -> Bytes;
        MKT_NODISCARD auto Capture( const PredictedScript &script ) const -> Result;
        MKT_NODISCARD static auto IsFar( const Result &mine, const Result &theirs ) -> bool;
        MKT_NODISCARD static auto Find( eastl::span<const PredictedScript> scripts, const Input &input ) -> const PredictedScript *;

    private:
        scene::World &mWorld;

        eastl::deque<Step> mSteps{};
        eastl::vector<PredictedScript> mStepped{};
        ankerl::unordered_dense::map<PlayerID, PlayerInputs> mPlayers{};

        bool mIsReplaying{};
        core::u64 mCorrections{};
    };

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_PREDICTION_HH
