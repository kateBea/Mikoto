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

#ifndef MIKOTO_RHI_OPEN_GL_OPEN_GL_CONTEXT_PROVIDER_HH
#define MIKOTO_RHI_OPEN_GL_OPEN_GL_CONTEXT_PROVIDER_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>

#include <Rhi/ContextProvider.hh>

namespace mikoto::platform {
    class IOpenGLWindowContext;
}

namespace mikoto::rhi::opengl {

    /** The window's context and the functions loaded through it. */
    class ContextProvider final : public rhi::IContextProvider {
    public:
        explicit ContextProvider( const rhi::ContextProviderCreateInfo &createInfo );

        /** On the thread that will use the context. */
        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        MKT_NODISCARD auto CreateDevice( const rhi::GpuDeviceCreateInfo &createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> override;

        MKT_NODISCARD auto GetGraphicsApi() const -> rhi::GraphicsAPI override;
        MKT_NODISCARD auto GetValidationLevel() const -> rhi::ValidationLevel override;
        MKT_NODISCARD auto GetCrashDiagnosticsLevel() const -> rhi::CrashDiagnosticsLevel override;

        /** The window's, which also lets it go. */
        MKT_NODISCARD auto GetContext() const -> platform::IOpenGLWindowContext *;

        /** OpenGL ES instead of desktop OpenGL. */
        MKT_NODISCARD auto IsEs() const -> bool;

        ~ContextProvider() override = default;

    private:
        // [Internal usage]
        auto SetupDebugCallback() -> void;

    private:
        rhi::ContextProviderCreateInfo mCreateInfo{};
        platform::IOpenGLWindowContext *mContext{};
        bool mIsEs{};
    };
}// namespace mikoto::rhi::opengl

#endif// MIKOTO_RHI_OPEN_GL_OPEN_GL_CONTEXT_PROVIDER_HH
