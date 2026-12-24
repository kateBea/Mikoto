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

#ifndef MIKOTO_RENDERER_POSTPROCESS_CHROMATIC_ABERRATION_HH
#define MIKOTO_RENDERER_POSTPROCESS_CHROMATIC_ABERRATION_HH

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /**
     * Lateral chromatic aberration ( ChromaticAberration_Helpers.slang ): each wavelength's image is
     * scaled about the frame's centre by its own magnification, so edges fringe into a rainbow that
     * grows towards the corners. Applied to HDR colour before tone mapping.
     */
    struct ChromaticAberrationSettings {
        /**
         * The fringe's width at a corner, in percent of the half-diagonal ( about 11 px at 1080p for
         * 1 % ). Past 3 % the 16 wavelength samples start to separate.
         */
        static constexpr core::f32 kMaxIntensity{ 3.0f };
        static constexpr core::f32 kDefaultIntensity{ 0.5f };
        /** Field height where the fringe starts: 0 the centre, 1 a corner. */
        static constexpr core::f32 kMaxStartOffset{ 0.95f };

        bool mEnabled{};
        core::f32 mIntensity{ kDefaultIntensity };
        core::f32 mStartOffset{};

        MKT_NODISCARD auto IsActive() const -> bool {
            return mEnabled && mIntensity > 0.0f;
        }

        MKT_NODISCARD auto Clamped() const -> ChromaticAberrationSettings {
            return ChromaticAberrationSettings{
                .mEnabled = mEnabled,
                .mIntensity = eastl::clamp( mIntensity, 0.0f, kMaxIntensity ),
                .mStartOffset = eastl::clamp( mStartOffset, 0.0f, kMaxStartOffset ),
            };
        }
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_POSTPROCESS_CHROMATIC_ABERRATION_HH
