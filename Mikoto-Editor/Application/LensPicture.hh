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

#ifndef MIKOTO_EDITOR_APPLICATION_LENS_PICTURE_HH
#define MIKOTO_EDITOR_APPLICATION_LENS_PICTURE_HH

#include <EASTL/optional.h>

#include <Core/Types.hh>
#include <Math/Math.hh>

namespace mikoto::editor {

    /** How a camera's lens is shown beside its settings. */
    enum class LensPicture : core::u8 {
        eViewfinder,   /**< a small scene as the lens sees it */
        eFromAbove,    /**< the angle of the view */
        eFocalLengths, /**< the ring of a lens, to turn with the mouse */
        eNone,

        eCount,
    };

    /** The angles of view that a camera can have, in degrees. */
    inline constexpr core::float2 kFieldOfViewRange{ 1.0f, 170.0f };

    /** What the picture shows. */
    struct LensView {
        bool mIsPerspective{ true };
        core::f32 mFieldOfView{ 45.0f }; /**< from bottom to top, in degrees */
        core::f32 mHeight{ 10.0f };      /**< without perspective: what the picture shows from bottom to top */
    };

    /**
     * Draws it across the whole width. There is no ring without perspective.
     * @return The field of view that the ring was turned to just now.
     */
    auto DrawLensPicture( LensPicture picture, const LensView &view ) -> eastl::optional<core::f32>;
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_LENS_PICTURE_HH
