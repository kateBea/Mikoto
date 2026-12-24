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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/vector.h>

#if defined( MKT_USE_PACKAGED_SPIRV_REFLECT )
#include <spirv-reflect/spirv_reflect.h>
#else
#include <spirv_reflect.h>
#endif

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Rhi/Vulkan/VulkanReflection.hh>

namespace mikoto::renderer::vulkan {

    using namespace mikoto::core;
    using namespace mikoto::renderer::rhi;

    /** Holds what spirv-reflect made of the code. */
    class ReflectedModule final : public INonCopyable {
    public:
        explicit ReflectedModule( const eastl::span<const u32> code, const eastl::string &sourceName ) {
            if ( spvReflectCreateShaderModule( code.size_bytes(), code.data(), &mModule ) != SPV_REFLECT_RESULT_SUCCESS ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot reflect the SPIR-V of '{}'.", sourceName ) );
            }
        }

        MKT_NODISCARD auto Get() const -> const SpvReflectShaderModule * {
            return &mModule;
        }

        ~ReflectedModule() {
            spvReflectDestroyShaderModule( &mModule );
        }

    private:
        SpvReflectShaderModule mModule{};
    };

    // spirv-reflect lists everything in two steps: how many, then which.
    template<typename Item, typename Enumerate>
    static auto List( const ReflectedModule &module, const eastl::string &entryPoint, const Enumerate enumerate ) -> eastl::vector<Item *> {
        u32 count{};
        enumerate( module.Get(), entryPoint.c_str(), &count, nullptr );
        eastl::vector<Item *> items( count );
        enumerate( module.Get(), entryPoint.c_str(), &count, items.data() );
        return items;
    }

    // Slang marks the buffer, GLSL's readonly each member of it.
    static auto IsReadOnly( const SpvReflectDescriptorBinding &binding ) -> bool {
        const auto isMarked{ []( const SpvReflectDecorationFlags flags ) {
            return ( flags & SPV_REFLECT_DECORATION_NON_WRITABLE ) != 0;
        } };
        const eastl::span members{ binding.block.members, binding.block.member_count };

        return isMarked( binding.decoration_flags ) || ( !members.empty() && eastl::all_of( members.begin(), members.end(), [&isMarked]( const SpvReflectBlockVariable &member ) {
            return isMarked( member.decoration_flags );
        } ) );
    }

    static auto GetResourceType( const SpvReflectDescriptorBinding &binding, const eastl::string &sourceName ) -> ResourceType {
        switch ( binding.descriptor_type ) {
            case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
                return ResourceType::eSampler;
            case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                return ResourceType::eTexture_SRV;
            case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:
                return ResourceType::eTexture_UAV;
            case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
                return ResourceType::eTypedBuffer_SRV;
            case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
                return ResourceType::eTypedBuffer_UAV;
            case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
                return ResourceType::eConstantBuffer;
            case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
                return IsReadOnly( binding ) ? ResourceType::eStructuredBuffer_SRV : ResourceType::eStructuredBuffer_UAV;
            case SPV_REFLECT_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR:
                return ResourceType::eRayTracingAccelStruct;
            case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
                MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' in '{}' joins a texture and its sampler; declare a texture2D and a sampler instead.", binding.name, sourceName ) );
            default:
                MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' in '{}' is a kind of resource the RHI doesn't have.", binding.name, sourceName ) );
        }
    }

    static auto GetVertexFormat( const SpvReflectFormat format ) -> Format {
        switch ( format ) {
            case SPV_REFLECT_FORMAT_R32_SFLOAT:
                return Format::eR32_FLOAT;
            case SPV_REFLECT_FORMAT_R32G32_SFLOAT:
                return Format::eRG32_FLOAT;
            case SPV_REFLECT_FORMAT_R32G32B32_SFLOAT:
                return Format::eRGB32_FLOAT;
            case SPV_REFLECT_FORMAT_R32G32B32A32_SFLOAT:
                return Format::eRGBA32_FLOAT;
            case SPV_REFLECT_FORMAT_R32_SINT:
                return Format::eR32_SINT;
            case SPV_REFLECT_FORMAT_R32G32_SINT:
                return Format::eRG32_SINT;
            case SPV_REFLECT_FORMAT_R32G32B32_SINT:
                return Format::eRGB32_SINT;
            case SPV_REFLECT_FORMAT_R32G32B32A32_SINT:
                return Format::eRGBA32_SINT;
            case SPV_REFLECT_FORMAT_R32_UINT:
                return Format::eR32_UINT;
            case SPV_REFLECT_FORMAT_R32G32_UINT:
                return Format::eRG32_UINT;
            case SPV_REFLECT_FORMAT_R32G32B32_UINT:
                return Format::eRGB32_UINT;
            case SPV_REFLECT_FORMAT_R32G32B32A32_UINT:
                return Format::eRGBA32_UINT;
            case SPV_REFLECT_FORMAT_R16_SFLOAT:
                return Format::eR16_FLOAT;
            case SPV_REFLECT_FORMAT_R16G16_SFLOAT:
                return Format::eRG16_FLOAT;
            case SPV_REFLECT_FORMAT_R16G16B16A16_SFLOAT:
                return Format::eRGBA16_FLOAT;
            case SPV_REFLECT_FORMAT_R16_SINT:
                return Format::eR16_SINT;
            case SPV_REFLECT_FORMAT_R16G16_SINT:
                return Format::eRG16_SINT;
            case SPV_REFLECT_FORMAT_R16G16B16A16_SINT:
                return Format::eRGBA16_SINT;
            case SPV_REFLECT_FORMAT_R16_UINT:
                return Format::eR16_UINT;
            case SPV_REFLECT_FORMAT_R16G16_UINT:
                return Format::eRG16_UINT;
            case SPV_REFLECT_FORMAT_R16G16B16A16_UINT:
                return Format::eRGBA16_UINT;
            default:
                return Format::eUnknown;
        }
    }

    // How far a block reaches, and what is in it.
    static auto ReadFields( const SpvReflectBlockVariable &block, eastl::vector<ShaderField> &fields ) -> u32 {
        u32 end{};

        for ( const auto &member: eastl::span{ block.members, block.member_count } ) {
            fields.push_back( { .mName = member.name ? member.name : "", .mOffset = member.offset, .mSize = member.size } );
            end = eastl::max( end, member.offset + member.size );
        }

        return end;
    }

    // A block without a variable of its own goes by its type's name.
    static auto GetName( const SpvReflectDescriptorBinding &binding ) -> cstr {
        const auto unnamed{ !binding.name || *binding.name == 0 };
        const auto *type{ binding.type_description ? binding.type_description->type_name : nullptr };
        return !unnamed ? binding.name : type ? type : "";
    }

    static auto ReadBindings( const ReflectedModule &module, const eastl::string &entryPoint, const eastl::string &sourceName, ShaderInterface &shaderInterface ) -> void {
        for ( const auto *source: List<SpvReflectDescriptorBinding>( module, entryPoint, spvReflectEnumerateEntryPointDescriptorBindings ) ) {
            ShaderBinding binding{
                .mName = GetName( *source ),
                .mType = GetResourceType( *source, sourceName ),
                .mSet = source->set,
                .mBinding = source->binding,
                .mCount = source->count,
            };

            if ( binding.mType == ResourceType::eConstantBuffer ) {
                binding.mSize = ReadFields( source->block, binding.mFields );
            }

            shaderInterface.mBindings.push_back( eastl::move( binding ) );
        }
    }

    static auto ReadVertexInputs( const ReflectedModule &module, const eastl::string &entryPoint, ShaderInterface &shaderInterface ) -> void {
        for ( const auto *input: List<SpvReflectInterfaceVariable>( module, entryPoint, spvReflectEnumerateEntryPointInputVariables ) ) {
            if ( ( input->decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN ) == 0 ) {
                shaderInterface.mVertexInputs.push_back( { .mName = input->name ? input->name : "", .mLocation = input->location, .mFormat = GetVertexFormat( input->format ) } );
            }
        }

        eastl::sort( shaderInterface.mVertexInputs.begin(), shaderInterface.mVertexInputs.end(), []( const ShaderVertexInput &left, const ShaderVertexInput &right ) {
            return left.mLocation < right.mLocation;
        } );
    }

    auto ReflectSpirv( const eastl::span<const u32> code, const eastl::string &entryPoint, const eastl::string &sourceName ) -> ShaderInterface {
        const ReflectedModule module{ code, sourceName };
        const auto *entry{ spvReflectGetEntryPoint( module.Get(), entryPoint.c_str() ) };

        if ( !entry ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' has no entry point '{}'.", sourceName, entryPoint ) );
        }

        ShaderInterface shaderInterface{};
        shaderInterface.mThreadGroupSize = { entry->local_size.x, entry->local_size.y, entry->local_size.z };
        ReadBindings( module, entryPoint, sourceName, shaderInterface );

        for ( const auto *block: List<SpvReflectBlockVariable>( module, entryPoint, spvReflectEnumerateEntryPointPushConstantBlocks ) ) {
            shaderInterface.mPushConstantsSize = eastl::max( shaderInterface.mPushConstantsSize, ReadFields( *block, shaderInterface.mPushConstants ) );
        }

        if ( entry->shader_stage == SPV_REFLECT_SHADER_STAGE_VERTEX_BIT ) {
            ReadVertexInputs( module, entryPoint, shaderInterface );
        }

        return shaderInterface;
    }
}// namespace mikoto::renderer::vulkan
