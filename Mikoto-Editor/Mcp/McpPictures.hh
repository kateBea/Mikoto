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


#ifndef MIKOTO_MCP_MCP_PICTURES_HH
#define MIKOTO_MCP_MCP_PICTURES_HH

#include <filesystem>
#include <string>

#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor::mcp {

    /** A PNG as agents get it. */
    struct EncodedPicture {
        std::string mData{}; /**< Base64. */
        core::i32 mWidth{};
        core::i32 mHeight{};
    };

    /** Where a view can save a picture of itself, in the system's temporary folder. */
    MKT_NODISCARD auto MakeCapturePath() -> std::filesystem::path;

    /** Reads a picture and makes it at most @p maxWidth wide. Nothing while the file is missing or still being written. */
    MKT_NODISCARD auto ReadPicture( const std::filesystem::path& path, core::i32 maxWidth ) -> eastl::optional<EncodedPicture>;
}// namespace mikoto::editor::mcp

#endif// MIKOTO_MCP_MCP_PICTURES_HH
