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

#ifndef MIKOTO_SCENE_COMPONENTS_MORPH_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_MORPH_COMPONENTS_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    /** How much of a morph target shows: 0 nothing, 1 all of it. */
    struct MorphWeight {
        eastl::string mName{};
        core::f32 mValue{};

        auto operator==( const MorphWeight & ) const -> bool = default;
    };

    /**
     * The morph targets of a model, such as the expressions of a face. It speaks for the meshes of its actor and of those
     * below it: whatever the parts of a face are, one name moves them all.
     */
    class MorphTargetsComponent {
    public:
        MorphTargetsComponent() = default;

        auto SetWeight( eastl::string_view name, core::f32 value ) -> void;
        /** Leaves the target to the model and the clips again. */
        auto ResetWeight( eastl::string_view name ) -> void;
        auto ResetWeights() -> void;

        /** Null for one that nobody has set. */
        MKT_NODISCARD auto FindWeight( eastl::string_view name ) const -> const core::f32 *;
        /** Only those that were set. */
        MKT_NODISCARD auto GetWeights() const -> eastl::span<const MorphWeight>;

        ~MorphTargetsComponent() = default;

    private:
        eastl::vector<MorphWeight> mWeights{};
    };

    /** Closes the eyes now and then while the game runs. Beside a MorphTargetsComponent. */
    struct BlinkComponent {
        /** Empty: the ones that sound like it. */
        eastl::vector<eastl::string> mTargets{};
        core::f32 mInterval{ 4.0f };  /**< seconds from one to the next, on average */
        core::f32 mDuration{ 0.18f }; /**< seconds that one takes */
        core::f32 mAmount{ 1.0f };

        auto Sanitize() -> void;
    };

    /** Opens the mouth as loud as an AudioSourceComponent speaks. Beside a MorphTargetsComponent. */
    struct LipSyncComponent {
        /** Empty: the one that sounds like an open mouth. */
        eastl::vector<eastl::string> mTargets{};
        core::u64 mSource{}; /**< the actor that speaks; 0 is the component's own, or the first below it */
        core::f32 mAmount{ 1.0f };
        core::f32 mSmoothing{ 0.05f }; /**< seconds the mouth takes to follow */

        auto Sanitize() -> void;
    };

    /**
     * What a mesh with morph targets is drawn with. Made by the MorphSystem, never saved or copied. A revision of 0 means
     * that nothing was shown yet.
     */
    struct MorphedMeshComponent {
        eastl::vector<core::f32> mWeights{}; /**< one for each of the mesh's targets */
        core::f32 mReach{};                  /**< how far they move a vertex together at most, in the mesh's units */
        core::u64 mRevision{};
    };

    /** The targets among @p names that close both eyes; empty when none sounds like it. */
    MKT_NODISCARD auto FindBlinkTargets( eastl::span<const eastl::string> names ) -> eastl::vector<eastl::string>;
    /** The target among @p names that opens the mouth; empty when none sounds like it. */
    MKT_NODISCARD auto FindMouthTargets( eastl::span<const eastl::string> names ) -> eastl::vector<eastl::string>;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_MORPH_COMPONENTS_HH
