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

#include <Core/Platform.hh>
#include <Core/Profiler.hh>

#include <Rhi/ContextProvider.hh>
#include <Rhi/Null/NullDevice.hh>
#include <Rhi/OpenGL/OpenGLContextProvider.hh>
#include <Rhi/Vulkan/VulkanContextProvider.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Rhi/D3D11/D3D11ContextProvider.hh>
#include <Rhi/D3D12/D3D12ContextProvider.hh>
#endif

namespace mikoto::rhi {

    auto IContextProvider::Create( const ContextProviderCreateInfo& createInfo ) -> eastl::unique_ptr<IContextProvider> {
        MKT_BEGIN_PROFILER();

        switch ( createInfo.mApi ) {
            case GraphicsAPI::eOpenGL:
            case GraphicsAPI::eOpenGLES:
                return eastl::make_unique<opengl::ContextProvider>( createInfo );
            case GraphicsAPI::eVulkan:
                return eastl::make_unique<vulkan::ContextProvider>( createInfo );
#if defined( MIKOTO_PLATFORM_WINDOWS )
            case GraphicsAPI::eD3D11:
                return eastl::make_unique<d3d11::ContextProvider>( createInfo );
            case GraphicsAPI::eD3D12:
                return eastl::make_unique<d3d12::ContextProvider>( createInfo );
#endif
            case GraphicsAPI::eNull:
                return eastl::make_unique<null::ContextProvider>( createInfo );
            default:;
        }

        return nullptr;
    }
}// namespace mikoto::rhi
