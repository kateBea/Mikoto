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

#ifndef MIKOTO_RENDERER_RHI_DEVICE_OBJECT_HH
#define MIKOTO_RENDERER_RHI_DEVICE_OBJECT_HH

#include <type_traits>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>
#include <Core/Profiler.hh>

#include <Memory/GpuAllocations.hh>

#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    class IGpuDevice;

    /**
     * Type-erased native backend handle returned by an RHI resource.
     */
    struct Object {
        /** What the native object is stored as. */
        enum class Type {
            Pointer,
            Integer,
            None
        };

        Type mType{ Type::None };
        void* mPointer{ nullptr };
        core::u64 mInteger{ 0 };

        /**
         * Wraps a native pointer handle.
         *
         * @param p Native pointer handle.
         */
        explicit Object(void* p);

        /**
         * Wraps a native integer handle.
         *
         * @param i Native integer handle.
         */
        explicit Object(core::u64 i);
        Object() = default;

        /**
         * Converts a pointer-native handle to @p T.
         *
         * @returns The typed pointer, or null when this object holds an integer handle.
         * @tparam T pointed-to native backend type.
         */
        template<typename T>
        operator T*() const {
            if (mType == Type::Pointer) {
                return core::as<T*>(mPointer);
            }

            return nullptr;
        }
    };

    /**
     * Common base for RHI resources owned by an @ref IGpuDevice.
     *
     * It centralizes device ownership, debug names and native-handle access.
     */
    class DeviceObject : public core::INonCopyable, public core::INonMoveable, public core::Resource {
    public:
        /**
         * Creates an uninitialized device object.
         */
        explicit DeviceObject() = default;

        /**
         * Associates the object with a device and initializes its backend resource.
         */
        auto Initialize( IGpuDevice* device ) -> void;

        /**
         * Sets the human-readable debug label for this resource.
         */
        virtual auto SetDebugName( eastl::string_view name ) -> void;

        /**
         * Returns the debug label assigned to this resource.
         */
        MKT_NODISCARD auto GetDebugName() const -> eastl::string_view;

        /**
         * Returns a mutable native backend handle of the requested type.
         * @param type Requested native-object type.
         */
        MKT_NODISCARD virtual auto GetNativeHandle( ObjectType type ) -> Object;

        /**
         * Returns a native backend handle without mutating this resource.
         */
        MKT_NODISCARD virtual auto GetNativeHandle( ObjectType type ) const -> Object;

        /**
         * Returns the memory heap selected for this resource.
         */
        MKT_NODISCARD auto GetHeapType() const -> HeapType;

        /**
         * Destroys the device object.
         */
        MKT_NODISCARD auto GetOwningDevice() const -> IGpuDevice*;

        /**
         * Returns the fallback debug label for this resource type.
         */
        MKT_NODISCARD static auto GetDefaultDebugName() -> eastl::string_view;

        ~DeviceObject() override = default;

    protected:
        /**
         * Constructs a device object with its allocation and resource classes.
         * @param heapType Heap class used by the object.
         * @param resourceType Resource class represented by the object.
         */
        DeviceObject( HeapType heapType, ResourceType resourceType );

        /**
         * Creates the backend resource after its device has been assigned.
         */
        auto Initialize() -> void override = 0;

        /** Hands the object to its device, which destroys it once no recording can use it. */
        auto OnUnreferenced() const noexcept -> void override;

        /**
         * Releases the native backend resource owned by this object.
         */
        auto Destroy() -> void override = 0;

    protected:
        /** For what recordings never name, or what has to be gone at once: command lists, queues, swap chains and their images. */
        bool mIsDestroyedAtOnce{};

        IGpuDevice* mDevice{};
        eastl::string mDebugName{};
        ResourceType mResourceType{ ResourceType::eInvalid };

        // By default, the resource is device local
        // lives in memory "only accessible by device"
        HeapType mHeapType{ HeapType::eDeviceLocal };
        AccessType mCpuAccess{ AccessType::eNone };

        /** Lists the memory of an object that has some of its own on the graphics card, for the Stats panel. */
        memory::GpuAllocationRecord mMemoryRecord{};

    private:
        friend class ResourceLifetimes;

        static constexpr core::u64 kNotRetired{ ~core::u64{} };

    private:
        // The newest recording when the last handle went, under the lock of ResourceLifetimes.
        mutable core::u64 mRetiredAt{ kNotRetired };
    };

    using DeviceObjectHandle = core::Ref<DeviceObject>;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_DEVICE_OBJECT_HH

