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

#ifndef MIKOTO_ASSETS_ANIMATION_FACTORY_HH
#define MIKOTO_ASSETS_ANIMATION_FACTORY_HH

#include <Assets/AssetAnimation.hh>

namespace mikoto::asset {

    /** A clip found in a file before it is imported. */
    struct AnimationSourceClip {
        eastl::string mName{};
        core::u32 mIndex{};
        core::u32 mChannels{};
        core::f32 mDuration{};
    };

    /** CPU authoring path for animation-only sources; runtime assets use baked Ozz data. */
    class AnimationFactory final {
    public:
        /** Lists source takes without creating render models or GPU resources.
         * @param source FBX, glTF/GLB, BVH or another Assimp animation source.
         * @return Source-order clip names, durations in seconds and channel counts.
         */
        MKT_NODISCARD static auto GetSourceClips( const filesystem::Path &source ) -> eastl::vector<AnimationSourceClip>;

        /** Bakes a take against an existing compatible skeleton; no automatic retargeting.
         * @param description Clip, target rig, sampling rate and time range to bake.
         * @param skeleton Immutable target skeleton, borrowed until baking completes.
         * @return Owned animation asset, ready to save or play independently of the source model.
         */
        MKT_NODISCARD static auto Import( const AnimationImportDescription &description,
            const animation::Skeleton &skeleton ) -> core::Ref<Animation>;
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_ANIMATION_FACTORY_HH
