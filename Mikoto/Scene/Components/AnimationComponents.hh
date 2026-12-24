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

#ifndef MIKOTO_SCENE_COMPONENTS_ANIMATION_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_ANIMATION_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Animation/KeyframeClip.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Scene/Components/RenderingComponents.hh>

namespace mikoto::scene {
    class Actor;

    /**
     * Authored clip data is copied/serialized. Playback and preview snapshots
     * belong to this scene instance, never to a shared imported model asset.
     */
    class KeyframeAnimationComponent {
    public:
        KeyframeAnimationComponent() = default;
        KeyframeAnimationComponent( const KeyframeAnimationComponent &other );
        KeyframeAnimationComponent( KeyframeAnimationComponent && ) noexcept = default;

        auto operator=( const KeyframeAnimationComponent &other ) -> KeyframeAnimationComponent &;
        auto operator=( KeyframeAnimationComponent && ) noexcept -> KeyframeAnimationComponent & = default;

        auto Pause() -> void;
        auto Stop( Actor &entity ) -> void;
        auto Apply( Actor &entity ) const -> void;
        auto Play( Actor &entity, bool preview ) -> void;
        auto Seek( Actor &entity, core::f64 frame ) -> void;
        auto Update( Actor &entity, core::f64 seconds ) -> void;
        auto RestoreLightProperties( LightComponent &light ) const -> void;

        MKT_NODISCARD auto IsPlaying() const -> bool;
        MKT_NODISCARD auto IsPreviewing() const -> bool;
        MKT_NODISCARD auto GetFrame() const -> core::f64;
        MKT_NODISCARD auto GetRestTransform() const -> const core::float4x4 &;

        MKT_NODISCARD static auto ReadProperty( const Actor &entity, animation::KeyframeChannel channel ) -> core::float3;

    public:
        animation::KeyframeClip mClip{};

    private:
        // [Internal usage]
        auto CaptureRest( const Actor &entity ) -> void;

    private:
        // What the actor looked like before the animation.
        core::float4x4 mRestTransform{ 1.0f };
        std::array<core::float3, 3> mRestLightColors{};
        std::array<core::f32, 3> mRestLightIntensities{};

        // Playback.
        core::f64 mFrame{};
        bool mPlaying{};
        bool mPreviewing{};

        bool mHasSnapshot{};
        bool mHadLight{};
    };

    /** Sends a goal of the character's rig to an actor, or to a point when it names none. */
    struct AnimatorGoal {
        eastl::string mName{};
        core::u64 mActor{};
        /** Absolute; only for a goal without an actor, which scripts set and scenes don't save. */
        core::double3 mPoint{};
        core::f32 mWeight{ 1.0f };

        auto operator==( const AnimatorGoal & ) const -> bool = default;
    };

    /** Animates the armatures below its actor. */
    class AnimatorComponent {
    public:
        explicit AnimatorComponent( core::u64 ID = 0 );

        AnimatorComponent( const AnimatorComponent &other ) = default;
        AnimatorComponent( AnimatorComponent &&other ) = default;

        auto operator=( const AnimatorComponent &other ) -> AnimatorComponent & = default;
        auto operator=( AnimatorComponent &&other ) -> AnimatorComponent & = default;

        auto SetAnimatorID( core::u64 ID ) -> void;

        /** Adds a goal, or replaces the one of its name. */
        auto SetGoal( const AnimatorGoal &goal ) -> void;
        auto RemoveGoal( eastl::string_view name ) -> void;

        /** Whether clips that carry their character away move the actor, or its character controller. */
        auto SetRootMotion( bool moves ) -> void;

        MKT_NODISCARD auto HasRootMotion() const -> bool;
        MKT_NODISCARD auto GetAnimatorID() const -> core::u64;
        MKT_NODISCARD auto GetGoals() const -> const eastl::vector<AnimatorGoal> &;

        ~AnimatorComponent() = default;

    private:
        core::u64 mAnimatorID{};
        eastl::vector<AnimatorGoal> mGoals{};
        bool mRootMotion{ true };
    };

    /** Ties a skinned mesh to the animator that moves it. */
    class SkinnedMeshRenderer {
    public:
        explicit SkinnedMeshRenderer( core::u64 ID = 0 );

        SkinnedMeshRenderer( const SkinnedMeshRenderer &other ) = default;
        SkinnedMeshRenderer( SkinnedMeshRenderer &&other ) = default;

        auto operator=( const SkinnedMeshRenderer &other ) -> SkinnedMeshRenderer & = default;
        auto operator=( SkinnedMeshRenderer &&other ) -> SkinnedMeshRenderer & = default;

        auto SetAnimatorID( core::u64 id ) -> void;

        MKT_NODISCARD auto GetAnimatorID() const -> core::u64;

        ~SkinnedMeshRenderer() = default;

    private:
        core::u64 mAnimatorID{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_ANIMATION_COMPONENTS_HH
