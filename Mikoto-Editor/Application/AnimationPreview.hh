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

#ifndef MIKOTO_EDITOR_APPLICATION_ANIMATION_PREVIEW_HH
#define MIKOTO_EDITOR_APPLICATION_ANIMATION_PREVIEW_HH

#include <Assets/AssetAnimation.hh>

namespace mikoto::editor {

    /** Gets the shared Xbot thumbnail model, independent of the import target skeleton.
     * @return Bundled character source path.
     */
    MKT_NODISCARD auto GetAnimationPreviewModelPath() -> filesystem::Path;

    /** Inspects a visible source on an import worker, without creating GPU geometry.
     * @param path Model source to inspect.
     * @return True for an animation-only source with no render meshes.
     */
    MKT_NODISCARD auto IsAnimationPreviewSource( const filesystem::Path &path ) -> bool;

    /** Samples a humanoid pose onto Xbot for a cached editor thumbnail.
     * Rest-space rotation deltas preserve Xbot's proportions; this does not change imported clips.
     * @param source Raw animation file or baked animation path.
     * @param skeleton Xbot's target skeleton.
     * @param animation Optional baked clip; compatible clips are reused directly.
     * @return Owned preview clip, compatible with the supplied skeleton.
     */
    MKT_NODISCARD auto GetAnimationPreview( const filesystem::Path &source,
        const animation::Skeleton &skeleton, core::Ref<asset::Animation> animation = {} ) -> core::Ref<asset::Animation>;
}

#endif// MIKOTO_EDITOR_APPLICATION_ANIMATION_PREVIEW_HH
