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

#ifndef MIKOTO_ASSETS_EXR_IMAGE_HH
#define MIKOTO_ASSETS_EXR_IMAGE_HH

#include <EASTL/string.h>
#include <EASTL/utility.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {

    /** How an EXR channel stores its samples ( OpenEXR's PixelType; UINT is not used here ). */
    enum class ExrPixelType : core::u32 {
        eHalf = 1, // 16-bit float: AOVs, previews
        eFloat = 2,// 32-bit float: reference radiance
    };

    /** One channel of an EXR image: its name ( "R", "albedo.G" ) and width x height samples, row by row from the top. */
    struct ExrChannel {
        eastl::string mName{};
        eastl::vector<core::f32> mSamples{};
    };

    /**
     * A scene-linear image as OpenEXR stores it: any number of named float channels.
     * @details The engine writes the path tracer's references and their AOVs this way
     * ( phase 83-0 ) and reads them back to compare; RGB channels are named R, G and B, AOV
     * layers "layer.R" and so on, as OpenEXR's multi-layer convention does.
     */
    struct ExrImage {
        core::u32 mWidth{};
        core::u32 mHeight{};
        eastl::vector<ExrChannel> mChannels{};

        // Text attributes kept in the header, such as how a reference was rendered.
        eastl::vector<eastl::pair<eastl::string, eastl::string>> mAttributes{};

        /** The text attribute named @p name, or null. */
        MKT_NODISCARD auto FindAttribute( eastl::string_view name ) const -> const eastl::string *;

        /** The channel named @p name, or null. */
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> const ExrChannel *;

        /** Adds a layer's R, G and B channels from interleaved floats ( @p stride floats per pixel, RGB first ).
         * @param layer Prefix of the channel names; empty for the beauty image's R, G, B. */
        auto AddRgb( eastl::string_view layer, const core::f32 *pixels, core::u32 stride ) -> void;

        /** Interleaved RGB floats of a layer ( 3 per pixel ), the layout image metrics take; empty if a channel is missing. */
        MKT_NODISCARD auto GetRgb( eastl::string_view layer = {} ) const -> eastl::vector<core::f32>;
    };

    /**
     * Writes an uncompressed single-part scanline OpenEXR file.
     * @throws RuntimeException When the image is empty, a channel has the wrong size, or the file cannot be written.
     */
    auto WriteExr( const filesystem::Path &path, const ExrImage &image, ExrPixelType type ) -> void;

    /**
     * Reads an uncompressed single-part scanline OpenEXR file of HALF or FLOAT channels: the files
     * WriteExr writes. Compressed or tiled files ( from other tools ) are refused.
     * @throws RuntimeException When the file is missing, malformed or uses an unsupported feature.
     */
    MKT_NODISCARD auto ReadExr( const filesystem::Path &path ) -> ExrImage;

}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_EXR_IMAGE_HH
