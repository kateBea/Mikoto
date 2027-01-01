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

#include <EASTL/string_view.h>

#include <volk.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>

#include <Rhi/Types.hh>
#include <Rhi/Vulkan/VulkanHelpers.hh>

namespace mikoto::rhi::vulkan {

    using namespace mikoto::core;

    auto GetBlendFactor( rhi::BlendFactor factor ) -> VkBlendFactor {
        switch ( factor ) {
            case rhi::BlendFactor::eZero:
                return VK_BLEND_FACTOR_ZERO;
            case rhi::BlendFactor::eOne:
                return VK_BLEND_FACTOR_ONE;
            case rhi::BlendFactor::eSrcColor:
                return VK_BLEND_FACTOR_SRC_COLOR;
            case rhi::BlendFactor::eOneMinusSrcColor:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            case rhi::BlendFactor::eDstColor:
                return VK_BLEND_FACTOR_DST_COLOR;
            case rhi::BlendFactor::eOneMinusDstColor:
                return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
            case rhi::BlendFactor::eSrcAlpha:
                return VK_BLEND_FACTOR_SRC_ALPHA;
            case rhi::BlendFactor::eOneMinusSrcAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            case rhi::BlendFactor::eDstAlpha:
                return VK_BLEND_FACTOR_DST_ALPHA;
            case rhi::BlendFactor::eOneMinusDstAlpha:
                return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
            case rhi::BlendFactor::eSrcAlphaSaturate:
                return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Invalid blend factor." );
        }
    }

    auto GetBlendOp( rhi::BlendOperation operation ) -> VkBlendOp {
        switch ( operation ) {
            case rhi::BlendOperation::eAdd:
                return VK_BLEND_OP_ADD;
            case rhi::BlendOperation::eSubtract:
                return VK_BLEND_OP_SUBTRACT;
            case rhi::BlendOperation::eReverseSubtract:
                return VK_BLEND_OP_REVERSE_SUBTRACT;
            case rhi::BlendOperation::eMin:
                return VK_BLEND_OP_MIN;
            case rhi::BlendOperation::eMax:
                return VK_BLEND_OP_MAX;
            default:
                MKT_THROW_INVALID_ARGUMENT( "Invalid blend operation." );
        }
    }

    auto GetColorWriteMask( rhi::ColorWriteMask writeMask ) -> VkColorComponentFlags {
        const auto bits{ static_cast<core::u8>( writeMask ) };

        if ( bits > 0x0F ) {
            MKT_THROW_INVALID_ARGUMENT( "Invalid color write mask." );
        }

        VkColorComponentFlags mask{};

        if ( bits & 0x01 ) {
            mask |= VK_COLOR_COMPONENT_R_BIT;
        }

        if ( bits & 0x02 ) {
            mask |= VK_COLOR_COMPONENT_G_BIT;
        }

        if ( bits & 0x04 ) {
            mask |= VK_COLOR_COMPONENT_B_BIT;
        }

        if ( bits & 0x08 ) {
            mask |= VK_COLOR_COMPONENT_A_BIT;
        }

        return mask;
    }

    auto GetGpuDeviceType( rhi::GpuDeviceType type ) -> VkPhysicalDeviceType {
        switch ( type ) {
            case rhi::GpuDeviceType::eDiscrete:
                return VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            case rhi::GpuDeviceType::eIntegrated:
                return VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
            case rhi::GpuDeviceType::eSoftwareRasterizer:
                return VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU;
            default:;
        }

        return VK_PHYSICAL_DEVICE_TYPE_OTHER;
    }

    auto GetResultString( VkResult result ) -> const char * {


        switch ( result ) {
#define MKT_CASE( x ) \
    case x:           \
        return #x;
            MKT_CASE( VK_SUCCESS )
            MKT_CASE( VK_NOT_READY )
            MKT_CASE( VK_TIMEOUT )
            MKT_CASE( VK_EVENT_SET )
            MKT_CASE( VK_EVENT_RESET )
            MKT_CASE( VK_INCOMPLETE )
            MKT_CASE( VK_ERROR_OUT_OF_HOST_MEMORY )
            MKT_CASE( VK_ERROR_OUT_OF_DEVICE_MEMORY )
            MKT_CASE( VK_ERROR_INITIALIZATION_FAILED )
            MKT_CASE( VK_ERROR_DEVICE_LOST )
            MKT_CASE( VK_ERROR_MEMORY_MAP_FAILED )
            MKT_CASE( VK_ERROR_LAYER_NOT_PRESENT )
            MKT_CASE( VK_ERROR_EXTENSION_NOT_PRESENT )
            MKT_CASE( VK_ERROR_FEATURE_NOT_PRESENT )
            MKT_CASE( VK_ERROR_INCOMPATIBLE_DRIVER )
            MKT_CASE( VK_ERROR_TOO_MANY_OBJECTS )
            MKT_CASE( VK_ERROR_FORMAT_NOT_SUPPORTED )
            MKT_CASE( VK_ERROR_FRAGMENTED_POOL )
            MKT_CASE( VK_ERROR_UNKNOWN )
#undef MKT_CASE
            default:
                return "UNKNOWN_VK_RESULT";
        }
    }

    auto GetFormat( rhi::Format format ) -> VkFormat {


        switch ( format ) {
            case rhi::Format::eUnknown:
                return VK_FORMAT_UNDEFINED;

            // 8-bit UNORM
            case rhi::Format::eR8_UNORM:
                return VK_FORMAT_R8_UNORM;
            case rhi::Format::eRG8_UNORM:
                return VK_FORMAT_R8G8_UNORM;
            case rhi::Format::eRGBA8_UNORM:
                return VK_FORMAT_R8G8B8A8_UNORM;
            case rhi::Format::eBGRA8_UNORM:
                return VK_FORMAT_B8G8R8A8_UNORM;

            // No format leaves alpha out; views read it as it is.
            case rhi::Format::eBGRX8_UNORM:
                return VK_FORMAT_B8G8R8A8_UNORM;

            // 8-bit UNORM, read as linear light
            case rhi::Format::eSRGBA8_UNORM:
                return VK_FORMAT_R8G8B8A8_SRGB;
            case rhi::Format::eSBGRA8_UNORM:
            case rhi::Format::eSBGRX8_UNORM:
                return VK_FORMAT_B8G8R8A8_SRGB;

            // 8-bit SNORM
            case rhi::Format::eR8_SNORM:
                return VK_FORMAT_R8_SNORM;
            case rhi::Format::eRG8_SNORM:
                return VK_FORMAT_R8G8_SNORM;
            case rhi::Format::eRGBA8_SNORM:
                return VK_FORMAT_R8G8B8A8_SNORM;

            // 8-bit UINT / SINT
            case rhi::Format::eR8_UINT:
                return VK_FORMAT_R8_UINT;
            case rhi::Format::eR8_SINT:
                return VK_FORMAT_R8_SINT;
            case rhi::Format::eRG8_UINT:
                return VK_FORMAT_R8G8_UINT;
            case rhi::Format::eRG8_SINT:
                return VK_FORMAT_R8G8_SINT;
            case rhi::Format::eRGBA8_UINT:
                return VK_FORMAT_R8G8B8A8_UINT;
            case rhi::Format::eRGBA8_SINT:
                return VK_FORMAT_R8G8B8A8_SINT;

            // 16-bit UNORM / SNORM
            case rhi::Format::eR16_UNORM:
                return VK_FORMAT_R16_UNORM;
            case rhi::Format::eRG16_UNORM:
                return VK_FORMAT_R16G16_UNORM;
            case rhi::Format::eRGBA16_UNORM:
                return VK_FORMAT_R16G16B16A16_UNORM;

            case rhi::Format::eR16_SNORM:
                return VK_FORMAT_R16_SNORM;
            case rhi::Format::eRG16_SNORM:
                return VK_FORMAT_R16G16_SNORM;
            case rhi::Format::eRGBA16_SNORM:
                return VK_FORMAT_R16G16B16A16_SNORM;

            // 16-bit UINT / SINT
            case rhi::Format::eR16_UINT:
                return VK_FORMAT_R16_UINT;
            case rhi::Format::eR16_SINT:
                return VK_FORMAT_R16_SINT;
            case rhi::Format::eRG16_UINT:
                return VK_FORMAT_R16G16_UINT;
            case rhi::Format::eRG16_SINT:
                return VK_FORMAT_R16G16_SINT;
            case rhi::Format::eRGBA16_UINT:
                return VK_FORMAT_R16G16B16A16_UINT;
            case rhi::Format::eRGBA16_SINT:
                return VK_FORMAT_R16G16B16A16_SINT;

            // 16-bit FLOAT
            case rhi::Format::eR16_FLOAT:
                return VK_FORMAT_R16_SFLOAT;
            case rhi::Format::eRG16_FLOAT:
                return VK_FORMAT_R16G16_SFLOAT;
            case rhi::Format::eRGBA16_FLOAT:
                return VK_FORMAT_R16G16B16A16_SFLOAT;

            // 32-bit FLOAT
            case rhi::Format::eR32_FLOAT:
                return VK_FORMAT_R32_SFLOAT;
            case rhi::Format::eRG32_FLOAT:
                return VK_FORMAT_R32G32_SFLOAT;
            case rhi::Format::eRGB32_FLOAT:
                return VK_FORMAT_R32G32B32_SFLOAT;
            case rhi::Format::eRGBA32_FLOAT:
                return VK_FORMAT_R32G32B32A32_SFLOAT;

            // 32-bit UINT / SINT
            case rhi::Format::eR32_UINT:
                return VK_FORMAT_R32_UINT;
            case rhi::Format::eR32_SINT:
                return VK_FORMAT_R32_SINT;
            case rhi::Format::eRG32_UINT:
                return VK_FORMAT_R32G32_UINT;
            case rhi::Format::eRG32_SINT:
                return VK_FORMAT_R32G32_SINT;
            case rhi::Format::eRGB32_UINT:
                return VK_FORMAT_R32G32B32_UINT;
            case rhi::Format::eRGB32_SINT:
                return VK_FORMAT_R32G32B32_SINT;
            case rhi::Format::eRGBA32_UINT:
                return VK_FORMAT_R32G32B32A32_UINT;
            case rhi::Format::eRGBA32_SINT:
                return VK_FORMAT_R32G32B32A32_SINT;

            // Packed formats. Vulkan names the highest bits first, the others the lowest.
            case rhi::Format::eBGRA4_UNORM:
                return VK_FORMAT_A4R4G4B4_UNORM_PACK16;
            case rhi::Format::eB5G6R5_UNORM:
                return VK_FORMAT_R5G6B5_UNORM_PACK16;
            case rhi::Format::eB5G5R5A1_UNORM:
                return VK_FORMAT_A1R5G5B5_UNORM_PACK16;
            case rhi::Format::eR10G10B10A2_UNORM:
                return VK_FORMAT_A2B10G10R10_UNORM_PACK32;

            case rhi::Format::eR11G11B10_FLOAT:
                return VK_FORMAT_B10G11R11_UFLOAT_PACK32;

            // Depth formats
            case rhi::Format::eD16:
                return VK_FORMAT_D16_UNORM;
            case rhi::Format::eD24S8:
                return VK_FORMAT_D24_UNORM_S8_UINT;
            case rhi::Format::eD32:
                return VK_FORMAT_D32_SFLOAT;
            case rhi::Format::eD32S8:
                return VK_FORMAT_D32_SFLOAT_S8_UINT;

            // BC compressed
            case rhi::Format::eBC1_UNORM:
                return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
            case rhi::Format::eBC1_UNORM_SRGB:
                return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
            case rhi::Format::eBC2_UNORM:
                return VK_FORMAT_BC2_UNORM_BLOCK;
            case rhi::Format::eBC2_UNORM_SRGB:
                return VK_FORMAT_BC2_SRGB_BLOCK;
            case rhi::Format::eBC3_UNORM:
                return VK_FORMAT_BC3_UNORM_BLOCK;
            case rhi::Format::eBC3_UNORM_SRGB:
                return VK_FORMAT_BC3_SRGB_BLOCK;
            case rhi::Format::eBC4_UNORM:
                return VK_FORMAT_BC4_UNORM_BLOCK;
            case rhi::Format::eBC4_SNORM:
                return VK_FORMAT_BC4_SNORM_BLOCK;
            case rhi::Format::eBC5_UNORM:
                return VK_FORMAT_BC5_UNORM_BLOCK;
            case rhi::Format::eBC5_SNORM:
                return VK_FORMAT_BC5_SNORM_BLOCK;
            case rhi::Format::eBC6H_UFLOAT:
                return VK_FORMAT_BC6H_UFLOAT_BLOCK;
            case rhi::Format::eBC6H_SFLOAT:
                return VK_FORMAT_BC6H_SFLOAT_BLOCK;
            case rhi::Format::eBC7_UNORM:
                return VK_FORMAT_BC7_UNORM_BLOCK;
            case rhi::Format::eBC7_UNORM_SRGB:
                return VK_FORMAT_BC7_SRGB_BLOCK;
            case rhi::Format::eASTC4X4_UNORM:
                return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
            case rhi::Format::eASTC4X4_UNORM_SRGB:
                return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
            case rhi::Format::eNV12:
                return VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;

            case rhi::Format::eCount:
            default:
                return VK_FORMAT_UNDEFINED;
        }
    }

    auto GetAspectMask( VkFormat format ) -> VkImageAspectFlags {
        switch ( format ) {
            // Color formats
            case VK_FORMAT_R8_UNORM:
            case VK_FORMAT_R8G8B8A8_UNORM:
            case VK_FORMAT_B8G8R8A8_UNORM:
            case VK_FORMAT_R16G16B16A16_SFLOAT:
            case VK_FORMAT_R32G32B32A32_SFLOAT:
                return VK_IMAGE_ASPECT_COLOR_BIT;

                // Depth-only formats
            case VK_FORMAT_D16_UNORM:
            case VK_FORMAT_D32_SFLOAT:
                return VK_IMAGE_ASPECT_DEPTH_BIT;

                // Depth + Stencil formats
            case VK_FORMAT_D24_UNORM_S8_UINT:
            case VK_FORMAT_D32_SFLOAT_S8_UINT:
                return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;

                // Stencil-only formats (rare)
            case VK_FORMAT_S8_UINT:
                return VK_IMAGE_ASPECT_STENCIL_BIT;

            default:
                return VK_IMAGE_ASPECT_COLOR_BIT;
        }
    }

    auto GetStageMask( rhi::PipelineStageFlags stages ) -> VkPipelineStageFlags2 {
        // All means all queue commands, not every optional extension stage bit.
        if ( stages == rhi::PipelineStageFlagsBits::All ) {
            return VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        }

        VkPipelineStageFlags2 result{ VK_PIPELINE_STAGE_2_NONE };

        if ( stages & rhi::PipelineStageFlagsBits::VideoDecode ) {
            result |= VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR;
        }

        if ( stages & rhi::PipelineStageFlagsBits::VideoEncode ) {
            result |= VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Top ) {
            result |= VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::DrawIndirect ) {
            result |= VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::VertexInput ) {
            result |= VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::IndexInput ) {
            result |= VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::VertexShader ) {
            result |= VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::HullShader ) {
            result |= VK_PIPELINE_STAGE_2_TESSELLATION_CONTROL_SHADER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::DomainShader ) {
            result |= VK_PIPELINE_STAGE_2_TESSELLATION_EVALUATION_SHADER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::GeometryShader ) {
            result |= VK_PIPELINE_STAGE_2_GEOMETRY_SHADER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::PixelShader ) {
            result |= VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::EarlyFragmentTests ) {
            result |= VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::LateFragmentTests ) {
            result |= VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::RenderTarget ) {
            result |= VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::ComputeShader ) {
            result |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Transfer ) {
            result |= VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Bottom ) {
            result |= VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Host ) {
            result |= VK_PIPELINE_STAGE_2_HOST_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::AllGraphics ) {
            result |= VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::AllCommands ) {
            result |= VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Copy ) {
            result |= VK_PIPELINE_STAGE_2_COPY_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Resolve ) {
            result |= VK_PIPELINE_STAGE_2_RESOLVE_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Blit ) {
            result |= VK_PIPELINE_STAGE_2_BLIT_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::Clear ) {
            result |= VK_PIPELINE_STAGE_2_CLEAR_BIT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::TaskShader ) {
            result |= VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::MeshShader ) {
            result |= VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT;
        }

        if ( stages & rhi::PipelineStageFlagsBits::AccelerationStructureBuild ) {
            result |= VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        }

        if ( stages & rhi::PipelineStageFlagsBits::RayTracingShader ) {
            result |= VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR;
        }

        return result;
    }

    auto GetAccessMask( rhi::BarrierAccessFlags accesses ) -> VkAccessFlags2 {
        VkAccessFlags2 result{ VK_ACCESS_2_NONE };

        if ( accesses & rhi::BarrierAccessFlagsBits::VideoDecodeRead ) {
            result |= VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::VideoDecodeWrite ) {
            result |= VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::VideoEncodeRead ) {
            result |= VK_ACCESS_2_VIDEO_ENCODE_READ_BIT_KHR;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::StructuredBufferRead ) {
            result |= VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::IndirectCommandRead ) {
            result |= VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::IndexRead ) {
            result |= VK_ACCESS_2_INDEX_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::VertexAttributeRead ) {
            result |= VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ConstantBuffer ) {
            result |= VK_ACCESS_2_UNIFORM_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ShaderSampledRead ) {
            result |= VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ShaderStorageRead ) {
            result |= VK_ACCESS_2_SHADER_STORAGE_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ShaderStorageWrite ) {
            result |= VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ColorAttachmentRead ) {
            result |= VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ColorAttachmentWrite ) {
            result |= VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::DepthStencilRead ) {
            result |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::DepthStencilWrite ) {
            result |= VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::TransferRead ) {
            result |= VK_ACCESS_2_TRANSFER_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::TransferWrite ) {
            result |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ResolveRead ) {
            result |= VK_ACCESS_2_TRANSFER_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::ResolveWrite ) {
            result |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::HostRead ) {
            result |= VK_ACCESS_2_HOST_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::HostWrite ) {
            result |= VK_ACCESS_2_HOST_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::MemoryRead ) {
            result |= VK_ACCESS_2_MEMORY_READ_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::MemoryWrite ) {
            result |= VK_ACCESS_2_MEMORY_WRITE_BIT;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::AccelerationStructureRead ) {
            result |= VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::AccelerationStructureWrite ) {
            result |= VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        }

        if ( accesses & rhi::BarrierAccessFlagsBits::AccelerationStructureBuildInputRead ) {
            result |= VK_ACCESS_2_SHADER_READ_BIT;
        }

        return result;
    }

    auto GetMipmapMode( rhi::SamplerMipmapMode mode ) -> VkSamplerMipmapMode {
        if ( mode == rhi::SamplerMipmapMode::eNearest ) {
            return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        }

        if ( mode == rhi::SamplerMipmapMode::eLinear ) {
            return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        }

        return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    }

    auto GetIndexType( rhi::Format format ) -> VkIndexType {
        switch ( format ) {
            case rhi::Format::eR16_UINT:
                return VK_INDEX_TYPE_UINT16;

            case rhi::Format::eR32_UINT:
                return VK_INDEX_TYPE_UINT32;

#if defined( VK_EXT_index_type_uint8 ) || defined( VK_VERSION_1_3 )
            case rhi::Format::eR8_UINT:
                return VK_INDEX_TYPE_UINT8_EXT;
#endif

            default:
                // You should never hit this if your API is correct
                MKT_ASSERT( false, "Invalid format for index buffer" );
                return VK_INDEX_TYPE_UINT32;
        }
    }

    auto GetPolygonMode( rhi::PolygonMode mode ) -> VkPolygonMode {
        switch ( mode ) {
            case rhi::PolygonMode::eLines:
                return VK_POLYGON_MODE_LINE;
            case rhi::PolygonMode::ePoint:
                return VK_POLYGON_MODE_POINT;
            case rhi::PolygonMode::eFill:
                return VK_POLYGON_MODE_FILL;
            default:;
        }

        return VK_POLYGON_MODE_MAX_ENUM;
    }

    auto GetAspectMask( rhi::Format format ) -> VkImageAspectFlags {
        switch ( format ) {
            case rhi::Format::eD16:
            case rhi::Format::eD32:
                return VK_IMAGE_ASPECT_DEPTH_BIT;

            case rhi::Format::eD24S8:
            case rhi::Format::eD32S8:
                return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;

            case rhi::Format::eX24G8_UINT:
            case rhi::Format::eX32G8_UINT:
                return VK_IMAGE_ASPECT_STENCIL_BIT;

            default:
                return VK_IMAGE_ASPECT_COLOR_BIT;
        }
    }

    auto GetShaderModuleStage( rhi::ShaderType stage ) -> VkShaderStageFlagBits {
        switch ( stage ) {
            case rhi::ShaderType::eVertex:
                return VK_SHADER_STAGE_VERTEX_BIT;

            case rhi::ShaderType::ePixel:
                return VK_SHADER_STAGE_FRAGMENT_BIT;

            case rhi::ShaderType::eTask:
                return VK_SHADER_STAGE_TASK_BIT_EXT;
            case rhi::ShaderType::eMesh:
                return VK_SHADER_STAGE_MESH_BIT_EXT;
            case rhi::ShaderType::eCompute:
                return VK_SHADER_STAGE_COMPUTE_BIT;

            case rhi::ShaderType::eGeometry:
                return VK_SHADER_STAGE_GEOMETRY_BIT;

            case rhi::ShaderType::eDomain:
                return VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;

            case rhi::ShaderType::eHull:
                return VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;

            case rhi::ShaderType::eRayGeneration:
                return VK_SHADER_STAGE_RAYGEN_BIT_KHR;

            case rhi::ShaderType::eMiss:
                return VK_SHADER_STAGE_MISS_BIT_KHR;

            case rhi::ShaderType::eClosestHit:
                return VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;

            default:
                return VK_SHADER_STAGE_FLAG_BITS_MAX_ENUM;
        }
    }

    auto GetShaderModuleStage( VkShaderStageFlagBits stage ) -> rhi::ShaderType {
        switch ( stage ) {
            case VK_SHADER_STAGE_VERTEX_BIT:
                return rhi::ShaderType::eVertex;

            case VK_SHADER_STAGE_FRAGMENT_BIT:
                return rhi::ShaderType::ePixel;

            case VK_SHADER_STAGE_TASK_BIT_EXT:
                return rhi::ShaderType::eTask;
            case VK_SHADER_STAGE_MESH_BIT_EXT:
                return rhi::ShaderType::eMesh;
            case VK_SHADER_STAGE_COMPUTE_BIT:
                return rhi::ShaderType::eCompute;

            case VK_SHADER_STAGE_GEOMETRY_BIT:
                return rhi::ShaderType::eGeometry;

            case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT:
                return rhi::ShaderType::eHull;

            case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT:
                return rhi::ShaderType::eDomain;

            case VK_SHADER_STAGE_RAYGEN_BIT_KHR:
                return rhi::ShaderType::eRayGeneration;

            case VK_SHADER_STAGE_MISS_BIT_KHR:
                return rhi::ShaderType::eMiss;

            case VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:
                return rhi::ShaderType::eClosestHit;

            default:
                return rhi::ShaderType::eInvalid;
        }
    }

    auto GetCompareOp( rhi::CompareOp op ) -> VkCompareOp {
        switch ( op ) {
            case rhi::CompareOp::eNever:
                return VK_COMPARE_OP_NEVER;

            case rhi::CompareOp::eLess:
                return VK_COMPARE_OP_LESS;

            case rhi::CompareOp::eEqual:
                return VK_COMPARE_OP_EQUAL;

            case rhi::CompareOp::eLessOrEqual:
                return VK_COMPARE_OP_LESS_OR_EQUAL;

            case rhi::CompareOp::eGreater:
                return VK_COMPARE_OP_GREATER;

            case rhi::CompareOp::eNotEqual:
                return VK_COMPARE_OP_NOT_EQUAL;

            case rhi::CompareOp::eGreaterOrEqual:
                return VK_COMPARE_OP_GREATER_OR_EQUAL;

            case rhi::CompareOp::eAlways:
                return VK_COMPARE_OP_ALWAYS;

            default:
                return VK_COMPARE_OP_ALWAYS;
        }
    }

    auto GetInputRate( rhi::InputRate rate ) -> VkVertexInputRate {
        switch ( rate ) {
            case rhi::InputRate::ePerVertex:
                return VK_VERTEX_INPUT_RATE_VERTEX;
            case rhi::InputRate::ePerInstance:
                return VK_VERTEX_INPUT_RATE_INSTANCE;
            default:
                return VK_VERTEX_INPUT_RATE_VERTEX;// fallback
        }
    }

    auto GetCullMode( rhi::CullMode mode ) -> VkCullModeFlags {
        switch ( mode ) {
            case rhi::CullMode::eNone:
                return VK_CULL_MODE_NONE;
            case rhi::CullMode::eCullFront:
                return VK_CULL_MODE_FRONT_BIT;
            case rhi::CullMode::eCullBack:
                return VK_CULL_MODE_FRONT_AND_BACK;
            default:;
        }

        return VK_CULL_MODE_NONE;
    }

    auto GetWindingOrder( rhi::WindingOrder order ) -> VkFrontFace {
        switch ( order ) {
            case rhi::WindingOrder::eClockwise:
                return VK_FRONT_FACE_CLOCKWISE;
            case rhi::WindingOrder::eCounterClockwise:
                return VK_FRONT_FACE_COUNTER_CLOCKWISE;
        }

        return VK_FRONT_FACE_COUNTER_CLOCKWISE;
    }

    auto GetSampleCount( rhi::Multisampling msaa ) -> VkSampleCountFlagBits {
        switch ( msaa ) {
            case rhi::Multisampling::eMsaaX1:
                return VK_SAMPLE_COUNT_1_BIT;

            case rhi::Multisampling::eMsaaX2:
                return VK_SAMPLE_COUNT_2_BIT;

            case rhi::Multisampling::eMsaaX4:
                return VK_SAMPLE_COUNT_4_BIT;

            case rhi::Multisampling::eMsaaX8:
                return VK_SAMPLE_COUNT_8_BIT;

            case rhi::Multisampling::eMsaaX16:
                return VK_SAMPLE_COUNT_16_BIT;

            default:
                return VK_SAMPLE_COUNT_1_BIT;
        }
    }

    auto GetTopology( rhi::PrimitiveTopology topology ) -> VkPrimitiveTopology {
        switch ( topology ) {
            case rhi::PrimitiveTopology::ePointList:
                return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;

            case rhi::PrimitiveTopology::eLineList:
                return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;

            case rhi::PrimitiveTopology::eLineStrip:
                return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;

            case rhi::PrimitiveTopology::eTriangleList:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            case rhi::PrimitiveTopology::eTriangleStrip:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;

            case rhi::PrimitiveTopology::eTriangleFan:
                return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;

            default:
                return VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
        }
    }

    auto GetDescriptorType( rhi::ResourceType type ) -> VkDescriptorType {
        switch ( type ) {
            case rhi::ResourceType::eTexture_SRV:
                return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;

            case rhi::ResourceType::eTexture_UAV:
                return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;

            case rhi::ResourceType::eTypedBuffer_SRV:
                return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;

            case rhi::ResourceType::eTypedBuffer_UAV:
                return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;

            case rhi::ResourceType::eStructuredBuffer_SRV:
            case rhi::ResourceType::eRawBuffer_SRV:
                return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;

            case rhi::ResourceType::eStructuredBuffer_UAV:
            case rhi::ResourceType::eRawBuffer_UAV:
                return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;

            case rhi::ResourceType::eConstantBuffer:
            case rhi::ResourceType::eVolatileConstantBuffer:
                return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;

            case rhi::ResourceType::eSampler:
                return VK_DESCRIPTOR_TYPE_SAMPLER;

            case rhi::ResourceType::eRayTracingAccelStruct:
                return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;

            case rhi::ResourceType::ePushConstants:
            case rhi::ResourceType::eInvalid:
            case rhi::ResourceType::eSamplerFeedbackTexture_UAV:
            default:
                MKT_ASSERT( false, "Invalid or unsupported ResourceType for descriptor" );
                return VK_DESCRIPTOR_TYPE_MAX_ENUM;
        }
    }

    auto GetArraLayerCount( rhi::TextureDimension dimension, core::u32 requestedLayers ) -> core::u32 {
        switch ( dimension ) {
            case rhi::TextureDimension::eTexture1D:
            case rhi::TextureDimension::eTexture2D:
            case rhi::TextureDimension::eTexture2DMS:
            case rhi::TextureDimension::eTexture3D:
                return 1;

            case rhi::TextureDimension::eTextureCube:
                return 6;

            case rhi::TextureDimension::eTexture1DArray:
            case rhi::TextureDimension::eTexture2DArray:
            case rhi::TextureDimension::eTexture2DMSArray:
                return requestedLayers;

            case rhi::TextureDimension::eTextureCubeArray:
                // Must be a multiple of 6 for cubemap arrays
                return requestedLayers * 6;

            case rhi::TextureDimension::eInvalid:
            default:
                return 0;
        }
    }

    auto GetImageUsage( rhi::TextureUsageFlags flags ) -> VkImageUsageFlags {
        VkImageUsageFlags result{};

        if ( flags & rhi::TextureUsageFlagsBits::UnorderedAccess ) {
            result |= VK_IMAGE_USAGE_STORAGE_BIT;
        }

        if ( flags & rhi::TextureUsageFlagsBits::RenderTarget ) {
            result |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        }

        // Vulkan has one attachment usage for depth, stencil and combined depth-stencil targets
        // ( the D3D backends accept all three too ).
        constexpr auto kDepthStencilTargets{ rhi::TextureUsageFlagsBits::DepthTarget |
                                             rhi::TextureUsageFlagsBits::StencilTarget |
                                             rhi::TextureUsageFlagsBits::DepthStencilTarget };

        if ( flags & kDepthStencilTargets ) {
            result |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        }

        if ( flags & rhi::TextureUsageFlagsBits::ShaderResource ) {
            result |= VK_IMAGE_USAGE_SAMPLED_BIT;
        }

        if ( flags & rhi::TextureUsageFlagsBits::CopySource ) {
            result |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        }

        if ( flags & rhi::TextureUsageFlagsBits::CopyDest ) {
            result |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        }

        return result;
    }

    auto GetSamplerFilter( rhi::SamplerFilter filter ) -> VkFilter {
        switch ( filter ) {
            case rhi::SamplerFilter::eNearest:
                return VK_FILTER_NEAREST;
            case rhi::SamplerFilter::eLinear:
                return VK_FILTER_LINEAR;
            default:
                // Empty
                ;
        }

        return VK_FILTER_NEAREST;
    }

    auto GetSamplerWrap( rhi::SamplerWrapMode wrap ) -> VkSamplerAddressMode {
        switch ( wrap ) {
            case rhi::SamplerWrapMode::eClampToEdge:
                return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            case rhi::SamplerWrapMode::eClampToBorder:
                return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
            case rhi::SamplerWrapMode::eRepeat:
                return VK_SAMPLER_ADDRESS_MODE_REPEAT;
            default:
                // Empty
                ;
        }

        return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }

    auto GetQueueName( rhi::QueueType type ) -> eastl::string_view {
        switch ( type ) {
            case rhi::QueueType::eGraphics:
                return "Graphics";
            case rhi::QueueType::eCompute:
                return "Compute";
            case rhi::QueueType::eTransfer:
                return "Transfer";
            case rhi::QueueType::ePresent:
                return "Present";
            case rhi::QueueType::eVideoDecode:
                return "Video decode";
            case rhi::QueueType::eVideoEncode:
                return "Video encode";
            default:;
        }

        return eastl::string_view{};
    }

    auto GetViewType( rhi::TextureDimension dimensions ) -> VkImageViewType {
        switch ( dimensions ) {
            case rhi::TextureDimension::eTexture1D:
                return VK_IMAGE_VIEW_TYPE_1D;

            case rhi::TextureDimension::eTextureCube:
                return VK_IMAGE_VIEW_TYPE_CUBE;

            case rhi::TextureDimension::eTexture2D:
                return VK_IMAGE_VIEW_TYPE_2D;

            case rhi::TextureDimension::eTexture3D:
                return VK_IMAGE_VIEW_TYPE_3D;

            case rhi::TextureDimension::eTexture1DArray:
                return VK_IMAGE_VIEW_TYPE_1D_ARRAY;

            case rhi::TextureDimension::eTexture2DArray:
                return VK_IMAGE_VIEW_TYPE_2D_ARRAY;

            case rhi::TextureDimension::eTextureCubeArray:
                return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
            default:;
        }

        MKT_ASSERT( false, "Unknown TextureDimension" );
        return VK_IMAGE_VIEW_TYPE_2D;
    }

    auto GetTextureType( rhi::TextureDimension dimensions ) -> VkImageType {
        switch ( dimensions ) {
            case rhi::TextureDimension::eTexture1D:
            case rhi::TextureDimension::eTexture1DArray:
                return VK_IMAGE_TYPE_1D;

            case rhi::TextureDimension::eTexture2D:
            case rhi::TextureDimension::eTexture2DArray:
            case rhi::TextureDimension::eTextureCube:
            case rhi::TextureDimension::eTextureCubeArray:
            case rhi::TextureDimension::eTexture2DMS:
            case rhi::TextureDimension::eTexture2DMSArray:
                return VK_IMAGE_TYPE_2D;

            case rhi::TextureDimension::eTexture3D:
                return VK_IMAGE_TYPE_3D;
            default:;
        }

        return VK_IMAGE_TYPE_2D;
    }

    // One value for the process, as there is one device: 
    // descriptors and barriers must agree on it.
    static bool gUsesGeneralLayout{};

    auto SetGeneralLayoutEnabled( bool enabled ) -> void {
        gUsesGeneralLayout = enabled;
    }

    auto GetImageLayout( rhi::TextureLayoutFlags layout ) -> VkImageLayout {
        if ( layout == rhi::TextureLayoutBits::VideoDecodeOutput ) {
            return VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR;
        }

        if ( layout == rhi::TextureLayoutBits::VideoDecodeReference ) {
            return VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
        }

        if ( layout == rhi::TextureLayoutBits::VideoEncodeSource ) {
            return VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR;
        }

        if ( layout == rhi::TextureLayoutBits::Unknown ) {
            return VK_IMAGE_LAYOUT_UNDEFINED;
        }

        if ( layout == rhi::TextureLayoutBits::Present ) {
            return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        }

        if ( gUsesGeneralLayout ) {
            return VK_IMAGE_LAYOUT_GENERAL;
        }

        if ( layout == rhi::TextureLayoutBits::RenderTarget ) {
            return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }

        if ( layout == rhi::TextureLayoutBits::ShaderResource ) {
            return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }

        if ( layout == rhi::TextureLayoutBits::DepthStencil ) {
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        }

        if ( layout == rhi::TextureLayoutBits::DepthStencilReadOnly ) {
            return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        }

        if ( layout == rhi::TextureLayoutBits::General || layout == rhi::TextureLayoutBits::UnorderedAccess ) {
            return VK_IMAGE_LAYOUT_GENERAL;
        }

        if ( layout == rhi::TextureLayoutBits::CopyDest || layout == rhi::TextureLayoutBits::ResolveDest ) {
            return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        }

        if ( layout == rhi::TextureLayoutBits::CopySource || layout == rhi::TextureLayoutBits::ResolveSource ) {
            return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        }

        return VK_IMAGE_LAYOUT_UNDEFINED;
    }

    auto GetShaderStageFlags( rhi::ShaderFlags visibility ) -> VkShaderStageFlags {
        if ( visibility == rhi::ShaderFlagsBits::All ) {
            return VK_SHADER_STAGE_ALL;
        }

        VkShaderStageFlags flags{};

        if ( visibility & rhi::ShaderFlagsBits::Vertex ) {
            flags |= VK_SHADER_STAGE_VERTEX_BIT;
        }

        if ( visibility & rhi::ShaderFlagsBits::Pixel ) {
            flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
        }

        if ( visibility & rhi::ShaderFlagsBits::Compute ) {
            flags |= VK_SHADER_STAGE_COMPUTE_BIT;
        }

        if ( visibility & rhi::ShaderFlagsBits::Task ) {
            flags |= VK_SHADER_STAGE_TASK_BIT_EXT;
        }

        if ( visibility & rhi::ShaderFlagsBits::Mesh ) {
            flags |= VK_SHADER_STAGE_MESH_BIT_EXT;
        }

        if ( visibility & rhi::ShaderFlagsBits::Geometry ) {
            flags |= VK_SHADER_STAGE_GEOMETRY_BIT;
        }

        if ( visibility & rhi::ShaderFlagsBits::Hull ) {
            flags |= VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
            flags |= VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
        }

        if ( visibility & rhi::ShaderFlagsBits::RayGeneration ) {
            flags |= VK_SHADER_STAGE_RAYGEN_BIT_KHR;
        }

        if ( visibility & rhi::ShaderFlagsBits::Miss ) {
            flags |= VK_SHADER_STAGE_MISS_BIT_KHR;
        }

        if ( visibility & rhi::ShaderFlagsBits::ClosestHit ) {
            flags |= VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
        }

        return flags;
    }

    // ==================================================================================================================
    // Initializers
    // ==================================================================================================================

    auto initializers::ApplicationInfo() -> VkApplicationInfo {
        VkApplicationInfo ret{ VK_STRUCTURE_TYPE_APPLICATION_INFO };

        return ret;
    }

    auto initializers::DebugUtilsMessengerCreateInfoEXT() -> VkDebugUtilsMessengerCreateInfoEXT {
        VkDebugUtilsMessengerCreateInfoEXT ret{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        return ret;
    }

    auto initializers::DynamicRenderingFeature() -> VkPhysicalDeviceDynamicRenderingFeatures {
        VkPhysicalDeviceDynamicRenderingFeatures ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES };
        return ret;
    }

    auto initializers::PhysicalDeviceFeatures2() -> VkPhysicalDeviceFeatures2 {
        VkPhysicalDeviceFeatures2 ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        return ret;
    }

    auto initializers::DeviceCreateInfo() -> VkDeviceCreateInfo {
        VkDeviceCreateInfo ret{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
        return ret;
    }

    auto initializers::PhysicalDeviceVulkan13Features() -> VkPhysicalDeviceVulkan13Features {
        VkPhysicalDeviceVulkan13Features ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
        return ret;
    }

    auto initializers::PhysicalDeviceVulkan12Features() -> VkPhysicalDeviceVulkan12Features {
        VkPhysicalDeviceVulkan12Features ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
        return ret;
    }

    auto initializers::PhysicalDeviceVulkan11Features() -> VkPhysicalDeviceVulkan11Features {
        VkPhysicalDeviceVulkan11Features ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
        return ret;
    }

    auto initializers::DeviceQueueCreateInfo() -> VkDeviceQueueCreateInfo {
        VkDeviceQueueCreateInfo ret{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
        return ret;
    }

    auto initializers::DescriptorPoolCreateInfo() -> VkDescriptorPoolCreateInfo {
        VkDescriptorPoolCreateInfo ret{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        return ret;
    }

    auto initializers::SwapchainCreateInfoKHR() -> VkSwapchainCreateInfoKHR {
        VkSwapchainCreateInfoKHR ret{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
        return ret;
    }

    auto initializers::ImageViewCreateInfo() -> VkImageViewCreateInfo {
        VkImageViewCreateInfo ret{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        return ret;
    }

    auto initializers::RenderingAttachmentInfo() -> VkRenderingAttachmentInfo {
        VkRenderingAttachmentInfo ret{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        return ret;
    }

    auto initializers::PresentInfoKHR() -> VkPresentInfoKHR {
        VkPresentInfoKHR ret{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        return ret;
    }

    auto initializers::SamplerCreateInfo() -> VkSamplerCreateInfo {
        VkSamplerCreateInfo ret{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        return ret;
    }

    auto initializers::ImageCreateInfo() -> VkImageCreateInfo {
        VkImageCreateInfo ret{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        return ret;
    }

    auto initializers::RenderingInfo() -> VkRenderingInfo {
        VkRenderingInfo ret{ VK_STRUCTURE_TYPE_RENDERING_INFO };
        return ret;
    }

    auto initializers::CommandBufferBeginInfo() -> VkCommandBufferBeginInfo {
        VkCommandBufferBeginInfo ret{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        return ret;
    }

    auto initializers::SemaphoreTypeCreateInfo() -> VkSemaphoreTypeCreateInfo {
        VkSemaphoreTypeCreateInfo ret{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
        };
        return ret;
    }

    auto initializers::ImageBlit2() -> VkImageBlit2 {
        VkImageBlit2 ret{ VK_STRUCTURE_TYPE_IMAGE_BLIT_2 };
        return ret;
    }

    auto initializers::ImageCopy2() -> VkImageCopy2 {
        VkImageCopy2 ret{ VK_STRUCTURE_TYPE_IMAGE_COPY_2 };
        return ret;
    }

    auto initializers::ShaderModuleCreateInfo() -> VkShaderModuleCreateInfo {
        VkShaderModuleCreateInfo ret{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        return ret;
    }

    auto initializers::PipelineShaderStageCreateInfo() -> VkPipelineShaderStageCreateInfo {
        VkPipelineShaderStageCreateInfo ret{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
        return ret;
    }

    auto initializers::FramebufferCreateInfo() -> VkFramebufferCreateInfo {
        VkFramebufferCreateInfo ret{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        return ret;
    }

    auto initializers::PipelineRenderingCreateInfo() -> VkPipelineRenderingCreateInfo {
        VkPipelineRenderingCreateInfo ret{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
        return ret;
    }

    auto initializers::GraphicsPipelineCreateInfo() -> VkGraphicsPipelineCreateInfo {
        VkGraphicsPipelineCreateInfo ret{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        return ret;
    }

    auto initializers::PipelineVertexInputStateCreateInfo() -> VkPipelineVertexInputStateCreateInfo {
        VkPipelineVertexInputStateCreateInfo ret{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        return ret;
    }

    auto initializers::PipelineLayoutCreateInfo() -> VkPipelineLayoutCreateInfo {
        VkPipelineLayoutCreateInfo ret{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        return ret;
    }

    auto initializers::ComputePipelineCreateInfo() -> VkComputePipelineCreateInfo {
        VkComputePipelineCreateInfo ret{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        return ret;
    }

    auto initializers::BufferCreateInfo() -> VkBufferCreateInfo {
        VkBufferCreateInfo ret{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        return ret;
    }

    auto initializers::WriteDescriptorSet() -> VkWriteDescriptorSet {
        VkWriteDescriptorSet ret{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        return ret;
    }

    auto initializers::PipelineCacheCreateInfo() -> VkPipelineCacheCreateInfo {
        VkPipelineCacheCreateInfo ret{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
        return ret;
    }

    auto initializers::CommandPoolCreateInfo() -> VkCommandPoolCreateInfo {
        VkCommandPoolCreateInfo ret{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        return ret;
    }

    auto initializers::FenceCreateInfo( VkFenceCreateFlags flags ) -> VkFenceCreateInfo {
        VkFenceCreateInfo ret{
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = flags,
        };

        return ret;
    }

    auto initializers::CommandBufferAllocateInfo() -> VkCommandBufferAllocateInfo {
        VkCommandBufferAllocateInfo ret{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };

        return ret;
    }

    auto initializers::InstanceCreateInfo() -> VkInstanceCreateInfo {
        VkInstanceCreateInfo ret{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };

        return ret;
    }

    auto initializers::SemaphoreCreateInfo() -> VkSemaphoreCreateInfo {
        VkSemaphoreCreateInfo ret{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };

        return ret;
    }

    // Allocate image memory and describe compatible views.
    auto initializers::ImageFormatListCreateInfo() -> VkImageFormatListCreateInfo {
        VkImageFormatListCreateInfo ret{ VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO };
        return ret;
    }

    auto initializers::MemoryDedicatedAllocateInfo() -> VkMemoryDedicatedAllocateInfo {
        VkMemoryDedicatedAllocateInfo ret{ VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
        return ret;
    }

    auto initializers::MemoryAllocateInfo() -> VkMemoryAllocateInfo {
        VkMemoryAllocateInfo ret{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        return ret;
    }

    auto initializers::ImageViewUsageCreateInfo() -> VkImageViewUsageCreateInfo {
        VkImageViewUsageCreateInfo ret{ VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO };
        return ret;
    }

    // Describe video profiles and query device support.
    auto initializers::QueueFamilyProperties2() -> VkQueueFamilyProperties2 {
        VkQueueFamilyProperties2 ret{ VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2 };
        return ret;
    }

    auto initializers::QueueFamilyVideoPropertiesKHR() -> VkQueueFamilyVideoPropertiesKHR {
        VkQueueFamilyVideoPropertiesKHR ret{ VK_STRUCTURE_TYPE_QUEUE_FAMILY_VIDEO_PROPERTIES_KHR };
        return ret;
    }

    auto initializers::VideoProfileListInfoKHR() -> VkVideoProfileListInfoKHR {
        VkVideoProfileListInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR };
        return ret;
    }

    auto initializers::PhysicalDeviceVideoFormatInfoKHR() -> VkPhysicalDeviceVideoFormatInfoKHR {
        VkPhysicalDeviceVideoFormatInfoKHR ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR };
        return ret;
    }

    auto initializers::VideoFormatPropertiesKHR() -> VkVideoFormatPropertiesKHR {
        VkVideoFormatPropertiesKHR ret{ VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR };
        return ret;
    }

    auto initializers::VideoDecodeH264ProfileInfoKHR() -> VkVideoDecodeH264ProfileInfoKHR {
        VkVideoDecodeH264ProfileInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PROFILE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoProfileInfoKHR() -> VkVideoProfileInfoKHR {
        VkVideoProfileInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoDecodeH264CapabilitiesKHR() -> VkVideoDecodeH264CapabilitiesKHR {
        VkVideoDecodeH264CapabilitiesKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_CAPABILITIES_KHR };
        return ret;
    }

    auto initializers::VideoDecodeCapabilitiesKHR() -> VkVideoDecodeCapabilitiesKHR {
        VkVideoDecodeCapabilitiesKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR };
        return ret;
    }

    auto initializers::VideoCapabilitiesKHR() -> VkVideoCapabilitiesKHR {
        VkVideoCapabilitiesKHR ret{ VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR };
        return ret;
    }

    // Create video sessions and their parameter bindings.
    auto initializers::VideoSessionCreateInfoKHR() -> VkVideoSessionCreateInfoKHR {
        VkVideoSessionCreateInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoSessionMemoryRequirementsKHR() -> VkVideoSessionMemoryRequirementsKHR {
        VkVideoSessionMemoryRequirementsKHR ret{ VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR };
        return ret;
    }

    auto initializers::BindVideoSessionMemoryInfoKHR() -> VkBindVideoSessionMemoryInfoKHR {
        VkBindVideoSessionMemoryInfoKHR ret{ VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR };
        return ret;
    }

    auto initializers::VideoDecodeH264SessionParametersAddInfoKHR() -> VkVideoDecodeH264SessionParametersAddInfoKHR {
        VkVideoDecodeH264SessionParametersAddInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR };
        return ret;
    }

    auto initializers::VideoDecodeH264SessionParametersCreateInfoKHR() -> VkVideoDecodeH264SessionParametersCreateInfoKHR {
        VkVideoDecodeH264SessionParametersCreateInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoSessionParametersCreateInfoKHR() -> VkVideoSessionParametersCreateInfoKHR {
        VkVideoSessionParametersCreateInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR };
        return ret;
    }

    // Record video pictures and coding scopes.
    auto initializers::VideoPictureResourceInfoKHR() -> VkVideoPictureResourceInfoKHR {
        VkVideoPictureResourceInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoDecodeH264DpbSlotInfoKHR() -> VkVideoDecodeH264DpbSlotInfoKHR {
        VkVideoDecodeH264DpbSlotInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR };
        return ret;
    }

    auto initializers::VideoReferenceSlotInfoKHR() -> VkVideoReferenceSlotInfoKHR {
        VkVideoReferenceSlotInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR };
        return ret;
    }

    auto initializers::VideoBeginCodingInfoKHR() -> VkVideoBeginCodingInfoKHR {
        VkVideoBeginCodingInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR };
        return ret;
    }

    auto initializers::VideoCodingControlInfoKHR() -> VkVideoCodingControlInfoKHR {
        VkVideoCodingControlInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR };
        return ret;
    }

    auto initializers::VideoDecodeH264PictureInfoKHR() -> VkVideoDecodeH264PictureInfoKHR {
        VkVideoDecodeH264PictureInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PICTURE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoDecodeInfoKHR() -> VkVideoDecodeInfoKHR {
        VkVideoDecodeInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR };
        return ret;
    }

    auto initializers::VideoEndCodingInfoKHR() -> VkVideoEndCodingInfoKHR {
        VkVideoEndCodingInfoKHR ret{ VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR };
        return ret;
    }

    auto initializers::PhysicalDeviceClusterAccelerationStructurePropertiesNV() -> VkPhysicalDeviceClusterAccelerationStructurePropertiesNV {
        VkPhysicalDeviceClusterAccelerationStructurePropertiesNV ret{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CLUSTER_ACCELERATION_STRUCTURE_PROPERTIES_NV };
        return ret;
    }

}// namespace mikoto::rhi::vulkan
