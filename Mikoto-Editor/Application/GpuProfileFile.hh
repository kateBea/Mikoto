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

#ifndef MIKOTO_EDITOR_GPU_PROFILE_FILE_HH
#define MIKOTO_EDITOR_GPU_PROFILE_FILE_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <nlohmann/json_fwd.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Core/GpuProfileSummary.hh>

namespace mikoto::editor {

    /** Frames of the GPU profiler with where they were taken, as saved to a file. */
    struct GpuProfileDocument {
        eastl::string mDevice{};
        eastl::string mGraphicsApi{};
        eastl::string mDriver{};

        // The scene view then. Files of older versions don't say.
        eastl::string mScene{};
        core::uint2 mResolution{};
        core::float3 mCameraPosition{};
        core::float3 mCameraRotation{};
        eastl::string mSettings{}; /**< The renderer's settings and the camera's, as a project file has them. */

        eastl::vector<renderer::GpuFrameCapture> mFrames{}; /**< Newest first. */
    };

    inline constexpr eastl::string_view kGpuProfileExtension{ "mktgpu" };

    /** Writes @p document as JSON; false when the file cannot be written. */
    MKT_NODISCARD auto SaveGpuProfile( const filesystem::Path &path, const GpuProfileDocument &document ) -> bool;

    /** Reads what SaveGpuProfile wrote; empty when the file is not one of those. */
    MKT_NODISCARD auto LoadGpuProfile( const filesystem::Path &path ) -> eastl::optional<GpuProfileDocument>;

    /** A summary for tools: groups and passes with their times in milliseconds. */
    MKT_NODISCARD auto DescribeGpuProfile( const renderer::GpuProfileSummary &summary ) -> nlohmann::json;

    /** A summary as a Markdown table, to paste into a message. */
    MKT_NODISCARD auto FormatGpuProfile( const renderer::GpuProfileSummary &summary ) -> eastl::string;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_GPU_PROFILE_FILE_HH
