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

#ifndef MIKOTO_ANIMATION_ANIMATION_RIG_HH
#define MIKOTO_ANIMATION_ANIMATION_RIG_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Animation/Skeleton.hh>

namespace mikoto::animation {

    // Joints are given by name here, so a rig serves every skeleton that has them.

    /** A run of joints, one hanging from the other: an arm, a spine, a tail. Clips go from one character
     * to another through the chains both have. */
    struct RigChain {
        eastl::string mName{};
        eastl::string mRoot{};
        eastl::string mTip{};

        auto operator==( const RigChain & ) const -> bool = default;
    };

    /** A joint that can be sent somewhere, by the name scripts and the Inspector use. */
    struct RigGoal {
        eastl::string mName{};
        eastl::string mJoint{};
        core::f32 mPosition{ 1.0f };
        core::f32 mRotation{};

        auto operator==( const RigGoal & ) const -> bool = default;
    };

    /** What a solver moves. */
    enum class RigSolverType : core::u8 {
        eLimb,  /**< two bones bend until the goal's joint is there: an arm, a leg */
        eLookAt, /**< a chain turns until its tip faces the goal */
        eFeet,  /**< feet stand on the ground under them and the hips give way */
        eBody,  /**< the hips lean toward goals the limbs can't reach */
        eChain, /**< any number of joints reach for the goal: a tail, a tentacle */
        eCount
    };

    /** One step of the rig: moves a chain of joints to its goals. Solvers run in the rig's order. */
    struct RigSolver {
        eastl::string mName{};
        RigSolverType mType{ RigSolverType::eLimb };
        bool mEnabled{ true };

        core::f32 mWeight{ 1.0f };
        /** A graph's parameter or a clip's curve that scales the weight; empty for none. */
        eastl::string mWeightName{};

        /** Limb, look at and chain use the first; feet and body all of them. */
        eastl::vector<eastl::string> mGoals{};
        /** Look at and chain. */
        eastl::string mChain{};

        /** Look at: how far it turns away from straight ahead, in degrees. */
        core::f32 mLimit{ 75.0f };
        /** Look at and feet: seconds to follow. */
        core::f32 mFollow{ 0.12f };
        /** Feet: the highest step up or down, in meters. */
        core::f32 mReach{ 0.45f };
        /** Feet: the steepest ground a foot tilts to, in degrees. */
        core::f32 mTilt{ 35.0f };

        auto operator==( const RigSolver & ) const -> bool = default;
    };

    /** How much a mask lets through to a joint and to everything below it. */
    struct RigMaskJoint {
        eastl::string mJoint{};
        core::f32 mWeight{ 1.0f };

        auto operator==( const RigMaskJoint & ) const -> bool = default;
    };

    /** Part of a body. Each entry counts for the joint and all below it, until another says otherwise. */
    struct RigMask {
        eastl::string mName{};
        eastl::vector<RigMaskJoint> mJoints{};

        auto operator==( const RigMask & ) const -> bool = default;
    };

    /** One solid part of the ragdoll: a capsule that moves with a joint, hung from the part above. */
    struct RigBody {
        eastl::string mJoint{};

        // The capsule's ends, in the joint's space.
        core::float3 mStart{};
        core::float3 mEnd{};
        core::f32 mRadius{ 0.05f };
        core::f32 mMass{ 1.0f };

        /**
         * How far it moves against the part above, in degrees: about its hinge and sideways, both ways
         * from the middle of its range, which is mBend from the rest pose, and about its own length.
         */
        core::f32 mSwing{ 30.0f };
        core::f32 mSide{ 30.0f };
        core::f32 mTwist{ 20.0f };
        core::f32 mBend{};
        /** The hinge it bends about, in the joint's space. */
        core::float3 mBendAxis{ 1.0f, 0.0f, 0.0f };

        auto operator==( const RigBody & ) const -> bool = default;
    };

    /** What a skeleton can do beyond playing clips: reach, look, stand on uneven ground, fall. One file
     * for every character with that skeleton. */
    class AnimationRig final {
    public:
        static constexpr const char *kExtension{ ".mktrig" };

        /** The rig a character has without choosing one: the file named after its model, or else what
         * Create makes, with the feet left alone. Shared by the characters of a model. */
        MKT_NODISCARD static auto GetDefault( const filesystem::Path &model, const Skeleton &skeleton ) -> eastl::shared_ptr<const AnimationRig>;

        /** Where the rig of @p model lies. */
        MKT_NODISCARD static auto GetDefaultPath( const filesystem::Path &model ) -> filesystem::Path;

        /** Chains, goals, solvers, masks and a ragdoll for a person's skeleton; an empty rig for another. */
        MKT_NODISCARD static auto Create( const Skeleton &skeleton ) -> AnimationRig;

        /** The rig at @p path, shared; null when it can't be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationRig>;

        /** Has everything that uses @p path follow @p rig without writing it. */
        static auto Preview( const filesystem::Path &path, const AnimationRig &rig ) -> void;

        /** Reads the file again the next time someone asks for the rig. */
        static auto Reload( const filesystem::Path &path ) -> void;
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        MKT_NODISCARD auto Save( const filesystem::Path &path ) const -> bool;

        /** A goal on @p joint with the solver that moves it; null when the joint isn't on the skeleton. */
        auto AddGoal( const Skeleton &skeleton, core::i32 joint ) -> const RigGoal *;
        /** A capsule from @p joint to the next one down. */
        auto AddBody( const Skeleton &skeleton, core::i32 joint ) -> void;
        auto RemoveGoal( eastl::string_view name ) -> void;

        MKT_NODISCARD auto FindChain( eastl::string_view name ) const -> const RigChain *;
        MKT_NODISCARD auto FindGoal( eastl::string_view name ) const -> const RigGoal *;
        MKT_NODISCARD auto FindMask( eastl::string_view name ) const -> const RigMask *;

        auto operator==( const AnimationRig & ) const -> bool = default;

    public:
        /** The character it was made with, shown in the rig editor. */
        filesystem::Path mModel{};
        /** The joint that carries the body; clips from another character move it by the legs' length. */
        eastl::string mHips{};

        eastl::vector<RigChain> mChains{};
        eastl::vector<RigGoal> mGoals{};
        eastl::vector<RigSolver> mSolvers{};
        eastl::vector<RigMask> mMasks{};
        eastl::vector<RigBody> mBodies{};

    private:
        // [Internal usage]
        MKT_NODISCARD static auto Read( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationRig>;
    };

    /** The names an automatic rig gives its goals. */
    inline constexpr eastl::string_view kLookGoal{ "LookAt" };
}// namespace mikoto::animation

#endif// MIKOTO_ANIMATION_ANIMATION_RIG_HH
