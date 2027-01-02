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

#ifndef MIKOTO_RHI_CONTEXT_PROVIDER_HH
#define MIKOTO_RHI_CONTEXT_PROVIDER_HH

#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Rhi/CrashDiagnostics.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Types.hh>

namespace mikoto::platform {
    class IWindow;
}

namespace mikoto::rhi {

    // How much the API's own layers check. Every level needs the layers installed.
    enum struct ValidationLevel : core::u8 {
        eOff,

        // API usage
        eCore,

        // Adds GPU-assisted, synchronization and best-practice checks. Slow.
        eGpuAssisted
    };

    // What a graphics API has to know before it makes a device.
    struct ContextProviderCreateInfo {
        GraphicsAPI mApi{ GraphicsAPI::eInvalid };
        ValidationLevel mValidation{ ValidationLevel::eOff };
        CrashDiagnosticsLevel mCrashDiagnostics{ CrashDiagnosticsLevel::eBasic };

        // Vulkan: whether its devices show pictures in windows, which takes extensions of the instance.
        bool mPresentsToWindows{};

        // Only OpenGL reads it: its functions load through the window's context.
        platform::IWindow* mWindow{};
    };

    /**
     * What a graphics API has once, whatever the number of devices: Vulkan's instance, DXGI's factory,
     * OpenGL's context, and the list of GPU Devices to choose from.
     *
     * Each backend keeps its own things in it and gives them to its devices, which hold on to the
     * provider. So it goes after the last of them.
     */
    class IContextProvider {
    public:
        virtual auto Initialize() -> void = 0;

        // After every device is gone.
        virtual auto Shutdown() -> void = 0;

        // Returns a valid device for the current API unitialized, client is responsible for this.
        MKT_NODISCARD virtual auto CreateDevice( const GpuDeviceCreateInfo& createInfo ) -> eastl::unique_ptr<IGpuDevice> = 0;

        MKT_NODISCARD virtual auto GetGraphicsApi() const -> GraphicsAPI = 0;
        MKT_NODISCARD virtual auto GetValidationLevel() const -> ValidationLevel = 0;
        MKT_NODISCARD virtual auto GetCrashDiagnosticsLevel() const -> CrashDiagnosticsLevel = 0;

        // Null when this platform doesn't have the API.
        MKT_NODISCARD static auto Create( const ContextProviderCreateInfo& createInfo ) -> eastl::unique_ptr<IContextProvider>;

        virtual ~IContextProvider() = default;
    };
}// namespace mikoto::rhi

#endif// MIKOTO_RHI_CONTEXT_PROVIDER_HH
