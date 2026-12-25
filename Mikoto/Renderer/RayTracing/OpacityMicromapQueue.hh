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

#ifndef MIKOTO_RENDERER_RAY_TRACING_OPACITY_MICROMAP_QUEUE_HH
#define MIKOTO_RENDERER_RAY_TRACING_OPACITY_MICROMAP_QUEUE_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/RayTracing/OpacityMicromapBaker.hh>

namespace mikoto::renderer {

    /** A cut-out surface to bake. Holds copies, so its mesh and material may go meanwhile. */
    struct OpacityMicromapRequest {
        core::u64 mKey{};
        filesystem::Path mImagePath{}; /**< The base colour's image; empty: untextured. */

        eastl::vector<core::float2> mUvs{};
        eastl::vector<core::float4> mColors{};
        eastl::vector<core::u32> mIndices{};

        OpacityMicromapInputs mInputs{}; /**< Everything but the arrays and the image. */
    };

    /** What a bake found: empty when the surface has nothing transparent, or its image cannot be read. */
    struct OpacityMicromapResult {
        core::u64 mKey{};
        eastl::optional<rhi::OpacityMicromapCreateDescription> mMicromap{};
    };

    /**
     * Bakes opacity micromaps on the workers.
     *
     * Surfaces that share an image are baked by one job, which decodes it once and lets it go
     * again. Used from one thread.
     */
    class OpacityMicromapQueue final {
    public:
        /** Takes a surface. Nothing starts before Submit. */
        auto Add( OpacityMicromapRequest request ) -> void;

        /** Starts what was added. */
        auto Submit() -> void;

        /** Returns the results once every bake is done, and forgets them; nothing before that. */
        MKT_NODISCARD auto TakeResults() -> eastl::vector<OpacityMicromapResult>;

    private:
        // [Internal types]
        struct Batch;

    private:
        eastl::unordered_map<eastl::string, eastl::vector<OpacityMicromapRequest>> mAdded{};

        // Shared with the jobs, which may outlive the world.
        eastl::shared_ptr<Batch> mRunning{};
    };

}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_RAY_TRACING_OPACITY_MICROMAP_QUEUE_HH
