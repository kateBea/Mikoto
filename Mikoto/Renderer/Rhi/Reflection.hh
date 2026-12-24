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

#ifndef MIKOTO_RENDERER_RHI_REFLECTION_HH
#define MIKOTO_RENDERER_RHI_REFLECTION_HH

// What a compiled shader expects, and pipeline layouts made of it. This is for projects that use the RHI
// directly: the frame graph has one fixed layout for every pipeline and never asks.

#include <initializer_list>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Resource.hh>
#include <Core/Types.hh>

#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/Pipeline.hh>
#include <Renderer/Rhi/Shader.hh>
#include <Renderer/Rhi/Types.hh>

namespace mikoto::renderer::rhi {

    class IGpuDevice;

    /** A member of a constant buffer or of the push constants. */
    struct ShaderField {
        eastl::string mName{};
        core::u32 mOffset{};
        core::u32 mSize{};
    };

    /** A resource a shader declares. */
    struct ShaderBinding {
        /** Empty when the compiler dropped the names. */
        eastl::string mName{};
        ResourceType mType{ ResourceType::eInvalid };

        /** Vulkan's set and binding; the register space and the register in DXIL. */
        core::u32 mSet{};
        core::u32 mBinding{};
        /** How many there are of an array; 0 for one without a size. */
        core::u32 mCount{ 1 };

        ShaderFlags mStages{};

        // Of a constant buffer.
        core::u32 mSize{};
        eastl::vector<ShaderField> mFields{};
    };

    /** A value a vertex shader reads from a vertex buffer. */
    struct ShaderVertexInput {
        /** The variable in SPIR-V, the semantic in DXIL. */
        eastl::string mName{};
        /** Tells apart semantics of one name, such as TEXCOORD0 and TEXCOORD1. */
        core::u32 mSemanticIndex{};
        core::u32 mLocation{};
        /** As the shader reads it: whole 32-bit or 16-bit numbers. */
        Format mFormat{ Format::eUnknown };
    };

    /** What a compiled shader expects of its pipeline. */
    struct ShaderInterface {
        eastl::vector<ShaderBinding> mBindings{};

        /** DXIL doesn't tell push constants from other constant buffers, so there they are a binding. */
        core::u32 mPushConstantsSize{};
        eastl::vector<ShaderField> mPushConstants{};

        /** Of a vertex shader, by location; without what the pipeline makes, such as the vertex's number. */
        eastl::vector<ShaderVertexInput> mVertexInputs{};
        /** Of a compute, task or mesh shader. */
        core::uint3 mThreadGroupSize{};

        /** Null when the shader has nothing of the name. */
        MKT_NODISCARD auto FindBinding( eastl::string_view name ) const -> const ShaderBinding *;
    };

    /** Vertex inputs that lie together in one buffer, one after another. */
    struct VertexStream {
        eastl::vector<eastl::string_view> mInputs{};
        InputRate mRate{ InputRate::ePerVertex };
    };

    /** What the shaders don't say. */
    struct ReflectionOptions {
        /** How many descriptors an array without a size gets. */
        core::u32 mUnsizedArrayCapacity{ 1024 };
        /** Which buffer each vertex input comes from; without any, all of them lie in one. */
        eastl::vector<VertexStream> mVertexStreams{};
        /** The constant buffer that holds the push constants in DXIL. It has to use the first register of
         * space 0 that is free after the other constant buffers. */
        eastl::string_view mPushConstants{ "PushConstants" };
    };

    /** A resource for the shader's variable of that name. */
    struct NamedResource {
        eastl::string_view mName{};
        core::Resource *mResource{};

        template<typename ResourceObject>
        NamedResource( const eastl::string_view name, core::Ref<ResourceObject> resource )
            : mName{ name }, mResource{ resource.GetPtr() } {
        }
    };

    /** The layouts of a pipeline, made of its shaders. They are the same objects a project makes by hand,
     * so pipelines and command lists can't tell the difference. */
    struct ReflectedLayouts {
        PipelineLayoutHandle mPipelineLayout{};
        /** Empty when the vertex shader reads no vertex buffer. */
        InputLayoutHandle mInputLayout{};

        /** What the shaders expect together. */
        ShaderInterface mInterface{};
        /** One for each set the shaders use, in ascending order. */
        eastl::vector<BindingLayoutHandle> mBindingLayouts{};

        IGpuDevice *mDevice{};

        /** The resources of one set, by the names in the shader. Every name of the set has to be there, and
         * no other. */
        MKT_NODISCARD auto CreateTable( core::u32 set, std::initializer_list<NamedResource> resources ) const -> BindingTableHandle;

        /** Null when the shaders don't use @p set. */
        MKT_NODISCARD auto FindBindingLayout( core::u32 set ) const -> BindingLayoutHandle;
    };

    /** Makes the layouts @p shaders need together. On Vulkan and D3D12; throws when the shaders contradict
     * each other or need something a layout can't express. A set with an array or a ray-tracing scene
     * becomes a descriptor table's layout. */
    MKT_NODISCARD auto ReflectLayouts( IGpuDevice &device, eastl::span<const ShaderModuleHandle> shaders, const ReflectionOptions &options = {} ) -> ReflectedLayouts;
    MKT_NODISCARD auto ReflectLayouts( IGpuDevice &device, std::initializer_list<ShaderModuleHandle> shaders, const ReflectionOptions &options = {} ) -> ReflectedLayouts;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_REFLECTION_HH
