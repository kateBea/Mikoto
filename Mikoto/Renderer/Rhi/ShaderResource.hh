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

#ifndef MIKOTO_RENDERER_RHI_SHADER_RESOURCE_HH
#define MIKOTO_RENDERER_RHI_SHADER_RESOURCE_HH

#include <mutex>

#include <EASTL/atomic.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/DeviceObject.hh>

namespace mikoto::renderer::rhi {

    class DescriptorHeap;

    /** The arrays shaders index. */
    enum class DescriptorKind : core::u8 {
        eSampler,
        eTexture,
        eStorageTexture,
        eBuffer,
        eStorageBuffer,
        eAccelerationStructure,

        eCount,
    };

    /**
     * Something shaders find by a number: a texture, buffer, sampler or acceleration structure.
     * It keeps its places in the device's DescriptorHeap from the first time somebody asks until it goes.
     */
    class ShaderResource : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /** Command lists say it when they record a copy into the resource. */
        auto MarkCopied() -> void;

        /** Whether anything was ever copied into it, for checks in Debug builds. */
        MKT_NODISCARD auto IsCopied() const -> bool;

        /** Gives the places back. */
        ~ShaderResource() override;

    protected:
        explicit ShaderResource() = default;

    private:
        // [Internal types]
        friend class DescriptorHeap;

        static constexpr core::u32 kNoDescriptor{ ~core::u32{} };

        struct Descriptor {
            DescriptorKind mKind{};
            core::u32 mMip{};
            core::u32 mIndex{};
        };

    private:
        DescriptorHeap *mHeap{};

        std::mutex mDescriptorMutex{};
        eastl::vector<Descriptor> mDescriptors{};

        // The two that nearly everybody asks for, without the lock: reading all of it, and writing mip 0.
        eastl::atomic<core::u32> mReadIndex{ kNoDescriptor };
        eastl::atomic<core::u32> mWriteIndex{ kNoDescriptor };

        eastl::atomic<bool> mIsCopied{};
    };
}

#endif// MIKOTO_RENDERER_RHI_SHADER_RESOURCE_HH
