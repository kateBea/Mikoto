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

#ifndef MIKOTO_ASSETS_ASEPRITE_FILE_HH
#define MIKOTO_ASSETS_ASEPRITE_FILE_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {

    /** A run of frames with a name, as its author marked it. */
    struct AsepriteTag {
        eastl::string mName{};

        /** The frames in the order they are shown: backward or there and back where the tag says so. */
        eastl::vector<core::u32> mFrames{};

        /** Played this many times; 0 is forever. */
        core::u32 mRepeat{};
    };

    /** A name its author gave a picture, for scripts to hear when it shows. */
    struct AsepriteEvent {
        core::u32 mFrame{};
        eastl::string mName{};
    };

    /**
     * A drawing of Aseprite ( .aseprite, .ase ): its frames as they look, all visible layers put together.
     * https://github.com/aseprite/aseprite/blob/main/docs/ase-file-specs.md
     */
    struct AsepriteFile {
        core::uint2 mSize{};

        /** Every frame's pixels, one frame after the other: RGBA, 8 bits each, the top row first. */
        eastl::vector<core::u8> mPixels{};

        /** How long each frame shows. */
        eastl::vector<core::f32> mSeconds{};

        eastl::vector<AsepriteTag> mTags{};

        /** From the user data of a frame's cels. */
        eastl::vector<AsepriteEvent> mEvents{};

        /** @throws core::RuntimeException when the file can't be read or isn't one of Aseprite's. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> AsepriteFile;
    };

    /** Whether the file's name says that it is one. */
    MKT_NODISCARD auto IsAsepriteFile( const filesystem::Path &path ) -> bool;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_ASEPRITE_FILE_HH
