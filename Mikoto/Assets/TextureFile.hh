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

#ifndef MIKOTO_ASSETS_TEXTURE_FILE_HH
#define MIKOTO_ASSETS_TEXTURE_FILE_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/Image.hh>

namespace mikoto::asset {

    /**
     * A 2D KTX2 file whose levels can be read one by one. Only its table of contents is held, so
     * asking what a texture has costs a small read.
     * https://registry.khronos.org/KTX/specs/2.0/ktxspec.v2.html
     */
    class TextureFile final {
    public:
        TextureFile() = default;

        /** @returns Nothing when the file is missing, damaged or of a kind that has no levels to pick from. */
        MKT_NODISCARD static auto Open( const filesystem::Path &path ) -> eastl::optional<TextureFile>;

        /**
         * Reads a level and every smaller one.
         * @returns An image whose first level is the one asked for.
         * @throws core::RuntimeException When the file changed or can't be read.
         */
        MKT_NODISCARD auto Read( core::u32 firstLevel ) const -> ImageHandle;

        MKT_NODISCARD auto GetWidth( core::u32 level = 0 ) const -> core::u32;
        MKT_NODISCARD auto GetHeight( core::u32 level = 0 ) const -> core::u32;

        MKT_NODISCARD auto GetFormat() const -> ImageFormat;
        MKT_NODISCARD auto GetLevelCount() const -> core::u32;

        /** What a level and every smaller one take in memory. */
        MKT_NODISCARD auto GetBytes( core::u32 firstLevel ) const -> core::usize;

        /** What the file was made from ( WriteImageCompressed ); empty when it doesn't say. */
        MKT_NODISCARD auto GetStamp() const -> eastl::string_view;

    private:
        // [Internal types]
        struct Level {
            core::u64 mOffset{};
            core::u64 mStoredBytes{};
            core::u64 mBytes{};
        };

    private:
        // [Internal usage]
        auto ReadStamp( eastl::string_view keyValues ) -> void;

    private:
        filesystem::Path mPath{};
        eastl::string mStamp{};

        ImageFormat mFormat{ ImageFormat::eInvalid };
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<Level> mLevels{};

        bool mIsCompressed{};
    };
}

#endif// MIKOTO_ASSETS_TEXTURE_FILE_HH
