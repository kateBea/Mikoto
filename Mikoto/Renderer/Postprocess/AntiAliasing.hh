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

#ifndef MIKOTO_RENDERER_POSTPROCESS_ANTI_ALIASING_HH
#define MIKOTO_RENDERER_POSTPROCESS_ANTI_ALIASING_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::renderer {

    /** How jagged edges are smoothed. Saved by number: new ones go at the end. */
    enum class AntiAliasing : core::u32 {
        eNone,
        eMsaa,     /**< several samples on the edges of meshes: sharp, nothing trails */
        eTemporal, /**< each picture blended with the last ones ( TemporalModule ): everything on screen */
        eDlaa,     /**< the same by NVIDIA's network, on RTX cards; TAA elsewhere */
        eSmaa,     /**< from one picture, by the shape of its edges ( SmaaModule ): cheap, on every card */
        eCount,
    };

    /** How much temporal anti-aliasing spends. */
    enum class TemporalQuality : core::u32 {
        eMedium, /**< the plain blend, a little soft in motion */
        eHigh,   /**< sharpened, and textures read half a level finer */
        eUltra,  /**< the last pictures kept at twice the size: least blur in motion, about four times the work */
        eCount,
    };

    /** Temporal anti-aliasing. */
    struct TemporalAntiAliasingSettings {
        TemporalQuality mQuality{ TemporalQuality::eHigh };

        /** Brings back contrast the blend takes, from 0 to 1. Not used at medium quality. */
        core::f32 mSharpness{ 0.5f };

        MKT_NODISCARD auto operator==( const TemporalAntiAliasingSettings & ) const -> bool = default;
    };
}

#endif// MIKOTO_RENDERER_POSTPROCESS_ANTI_ALIASING_HH
