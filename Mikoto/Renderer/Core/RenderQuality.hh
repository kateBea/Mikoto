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

#ifndef MIKOTO_RENDERER_CORE_RENDER_QUALITY_HH
#define MIKOTO_RENDERER_CORE_RENDER_QUALITY_HH

#include <Core/Types.hh>

namespace mikoto::renderer {

    /** How much is spent on the picture. Saved by number and known to scripts in this order: new ones go at the end. */
    enum class RenderQuality : core::u8 {
        eLow,
        eMedium,
        eHigh,
        eUltra,
        eCustom, /**< the settings match none of the others */
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_RENDER_QUALITY_HH
