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

#ifndef MIKOTO_FRAME_GRAPH_FG_DESCRIPTIONS_HH
#define MIKOTO_FRAME_GRAPH_FG_DESCRIPTIONS_HH

#include <variant>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unordered_map.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <FrameGraph/FGTypes.hh>

#include <Memory/BufferSpan.hh>

#include <Rhi/Buffer.hh>
#include <Rhi/Denoiser.hh>
#include <Rhi/Descriptor.hh>
#include <Rhi/Pipeline.hh>
#include <Rhi/Texture.hh>
#include <Rhi/Types.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::graphics {

    /** A denoiser for the graph to make. */
    struct FGDenoiserDescription : rhi::DenoiserDescription {
        eastl::string mName{};

        auto SetName( eastl::string_view name ) -> FGDenoiserDescription &;
        auto SetType( rhi::ImageDenoiserType type ) -> FGDenoiserDescription &;
        auto SetQuality( rhi::ImageDenoiserQuality quality ) -> FGDenoiserDescription &;
        auto SetPreset( rhi::RayReconstructionPreset preset ) -> FGDenoiserDescription &;
        auto SetInputSize( core::uint2 size ) -> FGDenoiserDescription &;
        auto SetOutputSize( core::uint2 size ) -> FGDenoiserDescription &;
        auto SetGuides( bool provided ) -> FGDenoiserDescription &;
    };

    /** What a denoiser reads and writes in a frame. */
    struct FGDenoiserDispatch {
        /** Noisy colour. */
        FGTextureHandle mColor{};

        // Guides.
        FGTextureHandle mDiffuseAlbedo{};
        FGTextureHandle mSpecularAlbedo{};
        FGTextureHandle mNormalRoughness{};
        FGTextureHandle mDepth{};
        FGTextureHandle mMotion{};
        FGTextureHandle mSpecularHitDistance{};
        FGTextureHandle mExposure{}; /**< one pixel, in place of the frame's own */

        FGTextureHandle mOutput{};
        rhi::DenoiserFrameParameters mFrame{};
    };

    /** A sampler for the graph to make. */
    using FGSamplerDescription = rhi::SamplerCreateDescription;

    /** A pipeline for the graph to make. Its layout is the graph's own, the same for every pipeline. */
    struct FGPipelineDescription {
        eastl::string mName{};

        rhi::Multisampling mMultisampling{ rhi::Multisampling::eMsaaX1 };
        bool mAlphaToCoverage{};
        rhi::PrimitiveTopology mTopology{ rhi::PrimitiveTopology::eTriangleList };
        rhi::PipelineType mPipelineType{ rhi::PipelineType::eInvalid };

        eastl::fixed_hash_map<FGStageType, filesystem::Path,
            core::as<core::u32>( FGStageType::eCount )>
            mShaders{};

        rhi::PolygonMode mPolygonMode{ rhi::PolygonMode::eFill };
        rhi::CullMode mCullMode{ rhi::CullMode::eNone };

        rhi::Format mDepthFormat{};
        eastl::fixed_vector<rhi::Format, rhi::kMaxColorFormats> mColorFormats{};

        core::u32 mRayPayloadBytes{ 32 };
        core::u32 mRayRecursionDepth{ 1 };
        eastl::fixed_hash_map<FGStageType, eastl::string, core::as<core::u32>( FGStageType::eCount )> mEntryPoints{};

        /** Preprocessor macros for every stage, after the device's own ( ShaderLibrary ). */
        eastl::vector<shaders::ShaderMacro> mMacros{};

        bool mEnableDepthTest{ true };
        bool mEnableDepthWrite{ true };
        bool mEnableDepthClamp{}; /**< nothing is cut off at the near and far planes ( rhi::GraphicsPipelineDescription ) */
        rhi::BlendState mAlphaBlendState{};

        /**
         * Fixed resource slots and vertex input, for graphs without bindless tables
         * (FrameGraph::IsBindless). Bindless graphs reject them.
         */
        eastl::vector<rhi::BindingLayoutItem> mBindings{};
        rhi::ShaderFlags mBindingVisibility{ rhi::ShaderFlagsBits::All };
        eastl::vector<rhi::VertexBindingDescription> mVertexStreams{};
        eastl::vector<rhi::VertexAttributeDescription> mVertexAttributes{};

        auto SetCullMode( rhi::CullMode mode ) -> FGPipelineDescription &;
        auto SetPolygonMode( rhi::PolygonMode mode ) -> FGPipelineDescription &;

        auto SetMultisampling( rhi::Multisampling msaa ) -> FGPipelineDescription &;
        auto SetAlphaToCoverage( bool enabled ) -> FGPipelineDescription &;

        auto SetDepthTest( bool value ) -> FGPipelineDescription &;
        auto SetDepthWrite( bool value ) -> FGPipelineDescription &;
        auto SetDepthClamp( bool value ) -> FGPipelineDescription &;
        auto SetDepthFormat( rhi::Format format ) -> FGPipelineDescription &;

        auto SetAlphaBlendState( const rhi::BlendState &state ) -> FGPipelineDescription &;
        auto SetBlendEnable( bool value ) -> FGPipelineDescription &;

        auto AddColorFormat( rhi::Format format ) -> FGPipelineDescription &;
        auto SetName( eastl::string_view name ) -> FGPipelineDescription &;
        auto SetPipelineType( rhi::PipelineType type ) -> FGPipelineDescription &;
        auto PushShader( const filesystem::Path &path, FGStageType stage, eastl::string_view entryPoint = "main" ) -> FGPipelineDescription &;
        auto AddMacro( eastl::string_view name, eastl::string_view value = "1" ) -> FGPipelineDescription &;
        auto SetTopology( rhi::PrimitiveTopology ) -> FGPipelineDescription &;

        auto AddBinding( const rhi::BindingLayoutItem &item ) -> FGPipelineDescription &;
        auto SetBindingVisibility( rhi::ShaderFlags visibility ) -> FGPipelineDescription &;
        auto AddVertexStream( const rhi::VertexBindingDescription &stream ) -> FGPipelineDescription &;
        auto AddVertexAttribute( const rhi::VertexAttributeDescription &attribute ) -> FGPipelineDescription &;
    };

    /** A buffer for the graph to make. */
    struct FGBufferDescription {
        eastl::string mName{};
        rhi::Format mFormat{ rhi::Format::eUnknown };

        core::u32 mElementCount{};
        core::u32 mElementSizeBytes{}; /**< If we do not know the size of individual elements this is equal to the whole range */

        rhi::HeapType mHeapType{ rhi::HeapType::eDeviceLocal };
        rhi::BufferUsageFlags mBufferUsageFlags{ rhi::BufferUsageFlagsBits::Structured };

        memory::BufferSpanHandle mInitialContents{};

        auto SetName( eastl::string_view name ) -> FGBufferDescription &;
        auto SetInitialData( memory::BufferSpanHandle data ) -> FGBufferDescription &;
        auto SetUsage( rhi::BufferUsageFlags flags ) -> FGBufferDescription &;
        auto SetFormat( rhi::Format format ) -> FGBufferDescription &;
        auto SetSizeBytes( core::usize byteSize ) -> FGBufferDescription &;
        auto SetElementsSize( core::u32 elementCount, core::usize elementSizeBytes ) -> FGBufferDescription &;
        auto SetHeapType( rhi::HeapType heap ) -> FGBufferDescription &;
    };

    /** A ray-tracing scene for the graph to make. */
    struct FGAccelerationStructureDescription {
        eastl::string mName{};
    };

    /** A shader table for the graph to make. */
    struct FGShaderTableDescription {
        eastl::string mName{};
        FGPipelineHandle mPipeline{};
    };

    /** A vertex/index buffer pair that bottom-level builds read positions and indices from. */
    struct FGAccelerationSource {
        FGBufferHandle mVertices{};
        FGBufferHandle mIndices{};
    };

    /**
     * One mesh range in a build source and its TLAS instance transform. Indices are
     * relative to the range's first vertex, found at mVertexOffset bytes into the source.
     */
    struct FGAccelerationGeometry {
        core::u32 mSource{}; /**< Index into the sources passed to the build. */

        // Range of indices and vertices.
        core::u32 mFirstIndex{};
        core::u32 mIndexCount{};
        core::u32 mVertexOffset{};
        core::u32 mVertexCount{};
        core::u32 mVertexStride{ 12 };
        bool mIsTubes{}; /**< rhi::AccelStructureCreateDescription::mIsTubes */

        // Instance.
        eastl::array<float, 12> mTransform{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
        core::u32 mInstanceID{};
        core::u8 mMask{ 0xFF };
        bool mIsDoubleSided{ true };
        bool mIsOpaque{ true };

        core::u64 mRevision{};// Nonzero local-shape identity permits reuse of an unchanged BLAS.

        /** Nonzero: the shape itself, whose vertices change ( its revision then changes too ). Its structure stays and is built again in place. */
        core::u64 mShape{};
        /** Whether that structure may only move its boxes to the new vertices. */
        rhi::AccelStructureUpdate mUpdate{ rhi::AccelStructureUpdate::eNever };
        /** Optional per-triangle opacity, part of the shape's identity: the revision covers it. */
        rhi::OpacityMicromapHandle mOpacityMicromap{};

        /** Its bottom level is made elsewhere ( VirtualRayGeometry ), and nothing above but the instance counts. */
        bool mIsMadeElsewhere{};
        rhi::AccelStructureHandle mBottomLevel{}; /**< that one; none: rays don't meet it for now */
    };

    /** A texture for the graph to make. Without a usage shaders can read it; what the passes declare comes on top. */
    using FGTextureDescription = rhi::TextureCreateDescription;

    /** What a resource is made from; nothing for one from outside. */
    using FGResourceDescription = std::variant<
        std::monostate,
        rhi::BufferCreateDescription,
        rhi::TextureCreateDescription,
        rhi::SamplerCreateDescription,
        rhi::DenoiserDescription,
        FGPipelineDescription,
        FGShaderTableDescription,
        FGAccelerationStructureDescription>;

}// namespace mikoto::graphics

#endif// MIKOTO_FRAME_GRAPH_FG_DESCRIPTIONS_HH
