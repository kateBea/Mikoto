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

#ifndef MIKOTO_ANIMATION_CLIP_SETTINGS_HH
#define MIKOTO_ANIMATION_CLIP_SETTINGS_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::animation {

    /** A moment in a clip that scripts hear of: a footstep, a blow landing. */
    struct ClipEvent {
        eastl::string mName{};
        core::f32 mTime{};
        core::f32 mValue{};

        auto operator==( const ClipEvent & ) const -> bool = default;
    };

    /** A curve's value at a time in seconds. */
    struct ClipCurveKey {
        core::f32 mTime{};
        core::f32 mValue{};

        auto operator==( const ClipCurveKey & ) const -> bool = default;
    };

    /** A number that changes along a clip, such as how far a hand may leave the weapon. */
    struct ClipCurve {
        eastl::string mName{};
        eastl::vector<ClipCurveKey> mKeys{};

        /** Puts a key at @p time, over one that is there. */
        auto SetKey( core::f32 time, core::f32 value ) -> void;
        MKT_NODISCARD auto Sample( core::f32 time ) const -> core::f32;

        auto operator==( const ClipCurve & ) const -> bool = default;
    };

    /**
     * Adds a curve that a model file brings, without the keys a straight line makes up for. One that stays at zero is left
     * out, unless @p keepsZero, and so is a second one of a name.
     */
    auto AddCurve( eastl::vector<ClipCurve> &curves, ClipCurve curve, bool keepsZero ) -> void;

    /** What becomes of the way a clip carries its character. */
    enum class RootMotion : core::u8 {
        eKeep,   /**< the pose walks away from the actor, as the clip has it */
        eExtract, /**< the actor moves instead */
        eDrop,   /**< on the spot */
        eCount
    };

    /** What a model file can't say about one of its clips: root motion, events and curves. Saved in `.mktclips` files. */
    struct ClipSettings {
        eastl::string mClip{};
        RootMotion mRootMotion{ RootMotion::eKeep };
        /** Turning too, not only moving. */
        bool mRootTurns{};
        eastl::vector<ClipEvent> mEvents{};
        eastl::vector<ClipCurve> mCurves{};

        MKT_NODISCARD auto IsPlain() const -> bool;

        auto operator==( const ClipSettings & ) const -> bool = default;
    };

    /** What was set for a model's clips. It lies beside the model, so importing that again keeps it. */
    class ClipSettingsFile final {
    public:
        static constexpr const char *kExtension{ ".mktclips" };

        /** The settings of @p model, shared; null when it has none. */
        MKT_NODISCARD static auto Load( const filesystem::Path &model ) -> eastl::shared_ptr<const ClipSettingsFile>;
        MKT_NODISCARD static auto GetPath( const filesystem::Path &model ) -> filesystem::Path;
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        /** Forgets what was previewed, so the file counts again. */
        static auto Reload( const filesystem::Path &model ) -> void;

        /** Has the characters that use @p model follow these without writing them. */
        auto Preview( const filesystem::Path &model ) const -> void;
        MKT_NODISCARD auto Save( const filesystem::Path &model ) const -> bool;

        /** The settings of @p clip, made when it has none. */
        MKT_NODISCARD auto Edit( eastl::string_view clip ) -> ClipSettings &;
        MKT_NODISCARD auto Find( eastl::string_view clip ) const -> const ClipSettings *;

        auto operator==( const ClipSettingsFile & ) const -> bool = default;

    private:
        // [Internal usage]
        MKT_NODISCARD static auto Read( const filesystem::Path &path ) -> eastl::shared_ptr<const ClipSettingsFile>;

    private:
        eastl::vector<ClipSettings> mClips{};
    };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_CLIP_SETTINGS_HH
