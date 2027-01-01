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

#ifndef MIKOTO_RUNTIME_GAME_ICON_HH
#define MIKOTO_RUNTIME_GAME_ICON_HH

#include <filesystem>

#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::runtime {

    /** A square picture, four bytes for each pixel: red, green, blue and alpha, from the top. */
    struct IconPicture {
        core::u32 mSize{};
        eastl::vector<core::ubyte> mPixels{};
    };

    /** Reads a picture and makes it every size that a program's icon has, the largest first. Bars of nothing make it square. Throws if it can't be read. */
    MKT_NODISCARD auto ReadIcon( const std::filesystem::path &file ) -> eastl::vector<IconPicture>;

    /** As the bytes of a PNG file. */
    MKT_NODISCARD auto MakePng( const IconPicture &picture ) -> eastl::vector<core::ubyte>;
}// namespace mikoto::runtime

#endif// MIKOTO_RUNTIME_GAME_ICON_HH
