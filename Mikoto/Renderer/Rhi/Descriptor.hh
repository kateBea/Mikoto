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

#ifndef MIKOTO_RENDERER_RHI_DESCRIPTOR_HH
#define MIKOTO_RENDERER_RHI_DESCRIPTOR_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/fixed_vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/Shader.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/DeviceObject.hh>

// See shaders: slang/ResourceBindings.slang

#define MKT_DEFAULT_REGISTER_SPACE 0

#define MKT_STRUCTURED_SRV_BINDING 0
#define MKT_STRUCTURED_UAV_BINDING 1

#define MKT_SAMPLER_BINDING 2

#define MKT_TEXTURE_SRV_BINDING 3
#define MKT_TEXTURE_UAV_BINDING 4

#define MKT_BUFFER_DEVICE_ADDRESS_BINDING 5

#define MKT_ACCELERATION_STRUCTURE_BINDING 6

#define MKT_SHADER_TRUE 1U
#define MKT_SHADER_FALSE 0U

namespace mikoto::renderer::rhi {

    class IAccelerationStructure;
    class IBindingLayout;

    /**
     * Declares one slot in a conventional resource-binding layout.
     */
    struct BindingLayoutItem {
        /** Gives an item the next register of its kind that is free. */
        static constexpr core::u32 kNextRegister{ ~0u };

        core::u32 mSlot{};
        /** The number in the HLSL register ( t2, b0 ) on D3D12; the other backends go by the slot. */
        core::u32 mRegister{ kNextRegister };

        Format mFormat{ Format::eUnknown };
        ResourceType mType{ ResourceType::eInvalid };
        TextureDimension mDimension{ TextureDimension::eInvalid };

        /**
         * Performs the operation represented by Sampler.
         */
        MKT_NODISCARD static auto Sampler( core::u32 slot ) -> BindingLayoutItem;

        /**
         * Performs the operation represented by TextureSRV.
         */
        MKT_NODISCARD static auto TextureSRV( core::u32 slot ) -> BindingLayoutItem;

        /**
         * Performs the operation represented by ConstantBuffer.
         */
        MKT_NODISCARD static auto ConstantBuffer( core::u32 slot ) -> BindingLayoutItem;

        /**
         * Performs the operation represented by StructuredSRV.
         */
        MKT_NODISCARD static auto StructuredSRV(core::u32 slot) -> BindingLayoutItem;

        /**
         * Performs the operation represented by StructuredUAV.
         */
        MKT_NODISCARD static auto StructuredUAV(core::u32 slot) -> BindingLayoutItem;
    };

    /**
     * Assigns one resource view or sampler to a binding-table slot.
     */
    struct BindingTableItem {
        BufferRange mRange{};
        core::u32 mBindingIndex{};
        core::Resource* mResource{};

        ResourceType mResourceType{ ResourceType::eInvalid };
        Format mFormat{ Format::eUnknown };
        TextureDimension mDimension{ TextureDimension::eInvalid };
        TextureSubresourceSet mSubResourceSet{};

        /**
         * Performs the operation represented by None.
         */
        static auto None(core::u32 slot = 0) -> BindingTableItem;

        /**
         * Performs the operation represented by ConstantBuffer.
         */
        static auto ConstantBuffer(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer ) -> BindingTableItem;

        /**
         * Performs the operation represented by TextureSRV.
         */
        static auto TextureSRV(core::u32 slot, ITexture* texture, Format format = Format::eUnknown,
            TextureSubresourceSet subResources = kAllSubResources, TextureDimension dimension = TextureDimension::eInvalid) -> BindingTableItem;

        /**
         * Performs the operation represented by TextureUAV.
         */
        static auto TextureUAV(core::u32 slot, ITexture* texture, Format format = Format::eUnknown,
            TextureSubresourceSet subResources = TextureSubresourceSet(0, 1, 0, TextureSubresourceSet::kAllArraySlices),
            TextureDimension dimension = TextureDimension::eInvalid) -> BindingTableItem;

        /**
         * Performs the operation represented by TypedBufferSRV.
         */
        static auto TypedBufferSRV(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer) -> BindingTableItem;

        /**
         * Performs the operation represented by TypedBufferUAV.
         */
        static auto TypedBufferUAV(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer) -> BindingTableItem;

        /**
         * Performs the operation represented by Sampler.
         */
        static auto Sampler(core::u32 slot, ISampler* sampler) -> BindingTableItem;

        /**
         * Performs the operation represented by StructuredSRV.
         */
        static auto StructuredSRV(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer) -> BindingTableItem;

        /**
         * Performs the operation represented by StructuredUAV.
         */
        static auto StructuredUAV(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer) -> BindingTableItem;

        /**
         * Performs the operation represented by RawBufferSRV.
         */
        static auto RawBufferSRV(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer) -> BindingTableItem;

        /**
         * Performs the operation represented by RawBufferUAV.
         */
        static auto RawBufferUAV(core::u32 slot, IBuffer* buffer, BufferRange range = kEntireBuffer) -> BindingTableItem;

        /**
         * Creates a binding table item for a ray-tracing acceleration structure.
         *
         * @param slot The shader register or binding slot index.
         * @param structure Pointer to the acceleration structure to bind.
         * @returns A configured binding table item for the specified acceleration structure resource.
         */
        MKT_NODISCARD static auto AccelerationStructure( core::u32 slot, IAccelerationStructure* structure ) -> BindingTableItem;

    };

    /**
     * Describes the slots and shader visibility of a binding layout.
     */
    struct BindingLayoutDescription {
        /** For Vulkan this maps to descriptor sets */
        core::u32 mRegisterSpace{};

        eastl::vector<BindingLayoutItem> mBindings{};
        ShaderFlags mStageVisibility{ ShaderFlagsBits::Vertex };

        auto SetRegisterSpace( core::u32 group ) -> BindingLayoutDescription&;

        auto AddItem( const BindingLayoutItem& item ) -> BindingLayoutDescription&;

        auto SetShaderVisibility( ShaderFlags visibility ) -> BindingLayoutDescription&;
    };

    /**
     * Declares one bindless descriptor array.
     */
    struct BindlessLayoutItem {
        core::u32 mSlot{};
        core::u32 mMaxCapacity{};

        ResourceType mResourceType{ ResourceType::eInvalid };

        /**
         * Performs the operation represented by Samplers.
         */
        MKT_NODISCARD static auto Samplers(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by TextureSRV.
         */
        MKT_NODISCARD static auto TextureSRV(core::u32 slot, core::u32 maxCapacity ) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by TextureUAV.
         */
        MKT_NODISCARD static auto TextureUAV(core::u32 slot, core::u32 maxCapacity ) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by ConstantBuffer.
         */
        MKT_NODISCARD static auto ConstantBuffer(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by RawBufferSRV.
         */
        MKT_NODISCARD static auto RawBufferSRV(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by RawBufferUAV.
         */
        MKT_NODISCARD static auto RawBufferUAV(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by StructuredSRV.
         */
        MKT_NODISCARD static auto StructuredSRV(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by StructuredUAV.
         */
        MKT_NODISCARD static auto StructuredUAV(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;

        /**
         * Performs the operation represented by AccelerationStructure.
         */
        MKT_NODISCARD static auto AccelerationStructure(core::u32 slot, core::u32 maxCapacity) -> BindlessLayoutItem;
    };

    /**
     * Layout of a bindless descriptor table for APIs that support it natively.
     */
    struct DescriptorTableLayoutDescription {
        eastl::string mName{};
        core::u32 mRegisterSpace{};
        ShaderFlags mStageVisibility{ ShaderFlagsBits::Vertex };

        eastl::fixed_vector<BindlessLayoutItem, kMaxBindlessRegisterSpaces> mSlots{};

        auto SetDebugName( eastl::string_view name ) -> DescriptorTableLayoutDescription&;

        auto SetRegisterSpace( core::u32 registerSpace ) -> DescriptorTableLayoutDescription&;

        auto SetVisibility( ShaderFlags visibility ) -> DescriptorTableLayoutDescription&;

        auto AddBindlessItem( const BindlessLayoutItem& item ) -> DescriptorTableLayoutDescription&;
    };

    /**
     * Resource values to write to a conventional binding table.
     */
    struct BindingTableDescription {
        eastl::vector<BindingTableItem> mBindings{};

        /** On D3D12, items have to come in the order of the layout. */
        auto AddItem(const BindingTableItem& value) -> BindingTableDescription&;
    };

    /**
     * Mutable table of resources matching an @ref IBindingLayout.
     *
     * The layout is immutable, while the resources assigned to its slots may be updated.
     */
    class IBindingTable : public DeviceObject {
    public:
        using DeviceObject::Initialize;

    protected:
        /**
         * Creates the backend binding-table allocation.
         */
        auto Initialize() -> void override = 0;

        /**
         * Releases the backend binding-table allocation.
         */
        auto Destroy() -> void override = 0;
    };

    using BindingTableHandle = core::Ref<IBindingTable>;

    /**
     * Resizable bindless form of an @ref IBindingTable.
     */
    class IDescriptorTable : public IBindingTable {
    public:
        /**
         * The caller must retain the descriptor and its resource until all GPU
         * submissions using this index have completed.
         */
        virtual auto ReleaseIndex( DescriptorTableIndex index, ResourceType type, core::u32 slot ) -> void = 0;

        MKT_NODISCARD virtual auto GetBindingLayout() const -> core::Ref<IBindingLayout> = 0;

        /**
         * Returns the number of descriptors allocated for @p slot.
         */
        MKT_NODISCARD virtual auto GetCapacity( core::u32 slot ) const -> core::u32 = 0;
    };

    using DescriptorTableHandle = core::Ref<IDescriptorTable>;

}

#endif// MIKOTO_RENDERER_RHI_DESCRIPTOR_HH
