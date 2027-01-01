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


#ifndef MIKOTO_SEQUENCER_SEQUENCE_DOCUMENT_HH
#define MIKOTO_SEQUENCER_SEQUENCE_DOCUMENT_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>
#include <Sequencer/Curve.hh>

namespace mikoto::sequencer {

    /** Numbers the parts of a document; 0 is none. */
    using SequenceID = core::u32;

    /** What a track does. The comments name what its sections hold. */
    enum class SequenceTrackType : core::u8 {
        // Of an actor.
        eTransform, /**< moves it: nine curves, relative to its parent */
        eProperty,  /**< changes mProperty of a component, such as Light.Intensity: a curve for each channel */
        eActive,    /**< the actor is there during the sections, and gone outside them */
        eAttach,    /**< holds it at mTarget, or at the joint mName of it, by six curves of offset */
        eAnimation, /**< plays the clip mName, or the one in the file mPath, over its graph; the curve weighs it */
        eGoal,      /**< pulls the goal mName of its rig to mTarget; the curve weighs it */
        eMorph,     /**< shows the morph target mProperty of its model: a curve of how much */
        ePlay,      /**< runs what it has to play: particles, video, sound or a camera shake, by the curve's strength */

        // Of an actor or of the whole sequence.
        eAudio, /**< plays the file mPath: curves of volume and pitch */
        eEvent, /**< has no sections, but moments with a name for scripts */

        // Of the whole sequence.
        eCamera,     /**< shows the game through the camera mTarget; easing blends from the one before */
        eFade,       /**< covers the picture with mColor */
        eSubtitle,   /**< shows mName as text */
        eSlowMotion, /**< a curve of the world's speed */
        eSequence,   /**< plays the sequence mPath */
        eCount,
    };

    /** One number of a section, and what it is without keys. */
    struct SequenceChannel {
        core::cstr mName{};
        core::f64 mDefault{};
    };

    /** The places of a transform section's curves. */
    inline constexpr core::usize kPositionChannel{ 0 };
    inline constexpr core::usize kRotationChannel{ 3 };
    inline constexpr core::usize kScaleChannel{ 6 };
    inline constexpr core::usize kTransformChannels{ 9 };

    /** A piece of a track. Which members count depends on the track's type. */
    struct SequenceSection {
        SequenceID mID{};
        TickRange mRange{};

        /** How long it takes to come in and to go out. Where two sections overlap, the later one covers the
         * earlier as it comes in: that is a crossfade. */
        Tick mEaseIn{};
        Tick mEaseOut{};

        /** Leaves what it changed as it is at its end, instead of giving back what was there before. */
        bool mKeeps{};

        /** By channel ( SequenceTrack::GetChannels ); one without keys changes nothing. */
        eastl::vector<Curve> mCurves{};

        eastl::string mName{};
        filesystem::Path mPath{};
        SequenceID mTarget{}; /**< a binding */

        /** Clips, sounds and sequences: where they begin, how fast they play and whether they start over. */
        Tick mOffset{};
        core::f32 mSpeed{ 1.0f };
        bool mLoops{};

        /** Animations: the clip carries the actor along. */
        bool mRootMotion{};

        core::float4 mColor{ 0.0f, 0.0f, 0.0f, 1.0f };

        /** How much the section counts at @p time, from 0 to 1, by its easing. */
        MKT_NODISCARD auto GetWeight( core::f64 time ) const -> core::f32;

        /** Where its clip, sound or sequence is at @p time. */
        MKT_NODISCARD auto GetInnerTime( core::f64 time ) const -> core::f64;

        MKT_NODISCARD auto Evaluate( core::usize channel, core::f64 time, core::f64 fallback ) const -> core::f64;

        auto operator==( const SequenceSection &other ) const -> bool;
    };

    /** A moment that scripts are told of ( OnSequenceEvent ). */
    struct SequenceEvent {
        Tick mTime{};
        eastl::string mName{};

        auto operator==( const SequenceEvent & ) const -> bool = default;
    };

    struct SequenceTrack {
        SequenceID mID{};
        SequenceTrackType mType{};
        /** The actor it is about; 0 for the whole sequence. */
        SequenceID mBinding{};
        eastl::string mProperty{};
        bool mMuted{};
        /** Turns a transform the shortest way between two keys, instead of by its three angles. */
        bool mShortestTurn{};

        eastl::vector<SequenceSection> mSections{};
        eastl::vector<SequenceEvent> mEvents{};

        MKT_NODISCARD auto GetChannels() const -> eastl::span<const SequenceChannel>;
        MKT_NODISCARD auto FindSection( SequenceID id ) const -> const SequenceSection *;
        MKT_NODISCARD auto FindSection( SequenceID id ) -> SequenceSection *;

        MKT_NODISCARD static auto IsOfActor( SequenceTrackType type ) -> bool;
        MKT_NODISCARD static auto IsOfSequence( SequenceTrackType type ) -> bool;
        MKT_NODISCARD static auto GetTypeName( SequenceTrackType type ) -> core::cstr;

        auto operator==( const SequenceTrack & ) const -> bool = default;
    };

    /** An actor by the name the sequence has for it, so another scene, or a script, can give it another one. */
    struct SequenceBinding {
        SequenceID mID{};
        eastl::string mName{};
        /** The actor of the scene the sequence was made in ( its TagComponent guid ). */
        core::u64 mActor{};
        /** Makes an actor from this prefab while the sequence plays, instead of taking one of the scene. */
        filesystem::Path mPrefab{};

        MKT_NODISCARD auto IsSpawned() const -> bool;
        auto operator==( const SequenceBinding &other ) const -> bool;
    };

    /** A named time to jump to. */
    struct SequenceMarker {
        Tick mTime{};
        eastl::string mName{};

        auto operator==( const SequenceMarker & ) const -> bool = default;
    };

    /** A sequence as its file has it: who takes part, and tracks of what happens to them. */
    class SequenceDocument final {
    public:
        static constexpr core::cstr kExtension{ ".mktsequence" };

        /** Shared by everything that plays the file; null when it can't be read. Main thread. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const SequenceDocument>;
        /** Has everything play @p document in place of the file. */
        static auto Preview( const filesystem::Path &path, const SequenceDocument &document ) -> void;
        /** Has everything read the file again. */
        static auto Reload( const filesystem::Path &path ) -> void;
        /** Goes up with every change of any sequence. */
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        MKT_NODISCARD auto Save( const filesystem::Path &path ) const -> bool;

        MKT_NODISCARD auto AddBinding( eastl::string_view name ) -> SequenceBinding &;
        MKT_NODISCARD auto AddTrack( SequenceTrackType type, SequenceID binding, eastl::string_view property = {} ) -> SequenceTrack &;
        /** Adds a section with a curve for each channel. */
        MKT_NODISCARD auto AddSection( SequenceTrack &track, const TickRange &range ) -> SequenceSection &;

        /** With its tracks, and what points at it. */
        auto RemoveBinding( SequenceID id ) -> void;
        auto RemoveTrack( SequenceID id ) -> void;
        auto RemoveSection( SequenceID id ) -> void;

        MKT_NODISCARD auto FindBinding( SequenceID id ) const -> const SequenceBinding *;
        MKT_NODISCARD auto FindBinding( SequenceID id ) -> SequenceBinding *;
        MKT_NODISCARD auto FindBinding( eastl::string_view name ) const -> const SequenceBinding *;
        MKT_NODISCARD auto FindTrack( SequenceID id ) const -> const SequenceTrack *;
        MKT_NODISCARD auto FindTrack( SequenceID id ) -> SequenceTrack *;
        MKT_NODISCARD auto FindTrack( SequenceTrackType type, SequenceID binding, eastl::string_view property = {} ) -> SequenceTrack *;
        MKT_NODISCARD auto FindMarker( eastl::string_view name ) const -> const SequenceMarker *;

        /** The nearest frame's time. */
        MKT_NODISCARD auto SnapToFrame( Tick time ) const -> Tick;
        MKT_NODISCARD auto NewID() -> SequenceID;

        auto operator==( const SequenceDocument & ) const -> bool = default;

    private:
        // [Internal usage]
        MKT_NODISCARD static auto Read( const filesystem::Path &path ) -> eastl::shared_ptr<const SequenceDocument>;

    public:
        /** One frame of the timeline: 800 ticks are 30 frames a second. It is a grid to set keys on; playing
         * goes on between its lines. */
        Tick mFrameLength{ kTicksPerSecond / 30 };
        TickRange mRange{ 0, kTicksPerSecond * 5 };
        eastl::vector<SequenceBinding> mBindings{};
        eastl::vector<SequenceTrack> mTracks{};
        eastl::vector<SequenceMarker> mMarkers{};

    private:
        SequenceID mNextID{ 1 };
    };

}// namespace mikoto::sequencer

#endif// MIKOTO_SEQUENCER_SEQUENCE_DOCUMENT_HH
