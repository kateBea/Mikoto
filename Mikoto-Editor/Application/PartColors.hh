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

#ifndef MIKOTO_EDITOR_APPLICATION_PART_COLORS_HH
#define MIKOTO_EDITOR_APPLICATION_PART_COLORS_HH

#include <imgui.h>

#include <Core/Types.hh>

/** Colors that are easy to tell apart, for the parts of a whole. */
namespace mikoto::editor::part_color {
    inline constexpr core::float3 kBlue{ 0.20f, 0.55f, 0.93f };
    inline constexpr core::float3 kOrange{ 0.91f, 0.40f, 0.14f };
    inline constexpr core::float3 kTeal{ 0.0f, 0.66f, 0.53f };
    inline constexpr core::float3 kAmber{ 0.82f, 0.56f, 0.02f };
    inline constexpr core::float3 kPink{ 0.89f, 0.30f, 0.55f };
    inline constexpr core::float3 kViolet{ 0.58f, 0.45f, 0.90f };
    inline constexpr core::float3 kGreen{ 0.44f, 0.66f, 0.22f };
}// namespace mikoto::editor::part_color

#endif// MIKOTO_EDITOR_APPLICATION_PART_COLORS_HH
