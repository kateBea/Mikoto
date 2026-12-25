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

#ifndef MIKOTO_RENDERER_RHI_OPENGL_OPENGL_QUERY_POOL_HH
#define MIKOTO_RENDERER_RHI_OPENGL_OPENGL_QUERY_POOL_HH

#include <EASTL/vector.h>

#include <Renderer/Rhi/OpenGL/OpenGLDevice.hh>
#include <Renderer/Rhi/QueryPool.hh>

namespace mikoto::renderer::opengl {

    /** Queries of one kind. OpenGL counts one thing per query object, so a query with several values has several. */
    class QueryPool final : public rhi::IQueryPool {
    public:
        explicit QueryPool( const rhi::QueryPoolDescription &description, eastl::shared_ptr<DeviceState> state );

        auto Reset( core::u32 first, core::u32 count ) -> void override;

        // On the context's thread, while a command list plays back.
        auto End( core::u32 index ) const -> void;
        auto Begin( core::u32 index ) const -> void;
        auto WriteTimestamp( core::u32 index ) const -> void;

        MKT_NODISCARD auto GetDescription() const -> const rhi::QueryPoolDescription & override;
        MKT_NODISCARD auto Read( core::u32 first, eastl::span<core::u64> values ) const -> bool override;

        MKT_NODISCARD static auto GetCapabilities( rhi::QueryType type, rhi::QueueType queue ) -> rhi::QueryCapabilities;

        ~QueryPool() override;

    private:
        // [Internal usage]
        auto Destroy() -> void override;
        auto Initialize() -> void override;

        auto SelectTargets() -> void;

    private:
        eastl::shared_ptr<DeviceState> mState{};

        eastl::vector<GLenum> mTargets{}; /**< What each value of a query counts. */
        eastl::vector<GLuint> mQueries{}; /**< One per target, for one query after another. */

        rhi::QueryPoolDescription mDescription{};
    };
}// namespace mikoto::renderer::opengl

#endif// MIKOTO_RENDERER_RHI_OPENGL_OPENGL_QUERY_POOL_HH
