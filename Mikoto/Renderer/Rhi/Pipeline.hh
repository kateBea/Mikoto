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

#ifndef MIKOTO_RENDERER_RHI_PIPELINE_HH
#define MIKOTO_RENDERER_RHI_PIPELINE_HH

#include <EASTL/span.h>
#include <EASTL/vector.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/fixed_hash_map.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Resource.hh>

#include <Memory/BufferSpan.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/Shader.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/Rhi/Descriptor.hh>
#include <Renderer/Rhi/DeviceObject.hh>
#include <Renderer/Rhi/AccelerationStructure.hh>

namespace mikoto::renderer::rhi {

    /**
     * Describes vertex-buffer bindings and shader input attributes.
     */
    struct InputLayoutCreateDescription {
        ShaderModuleHandle mShaderModule{};
        eastl::fixed_vector<VertexBindingDescription, kMaxVertexBindings> mVertexBindingDescriptions{};
        eastl::fixed_vector<VertexAttributeDescription, kMaxVertexAttributes> mVertexAttributeDescriptions{};

        auto SetShader( ShaderModuleHandle shader ) -> InputLayoutCreateDescription&;

        auto SetBindings( eastl::span<const VertexBindingDescription> items ) -> InputLayoutCreateDescription&;

        auto SetAttributes( eastl::span<const VertexAttributeDescription> items ) -> InputLayoutCreateDescription&;

        auto PushBinding( const VertexBindingDescription& desc ) -> InputLayoutCreateDescription&;

        auto PushAttribute( const VertexAttributeDescription& desc ) -> InputLayoutCreateDescription&;
    };

    /**
     * Backend-specific representation of a vertex input layout.
     */
    class IInputLayout : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /**
         * Returns the number of declared vertex attributes.
         */
        MKT_NODISCARD virtual auto GetNumAttributes() const -> core::u32 = 0;

        /**
         * Returns the vertex attribute at @p index.
         */
        MKT_NODISCARD virtual auto GetAttributeDescription(core::u32 index) const -> const VertexAttributeDescription& = 0;
    };

    using InputLayoutHandle = core::Ref<IInputLayout>;

    /**
     * Layout of a conventional or bindless resource-binding set.
     */
    class IBindingLayout : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /**
         * Returns the API register space or descriptor-set index.
         */
        MKT_NODISCARD virtual auto GetRegisterSpace() const -> core::u32 = 0;

        /**
         * Returns whether this layout represents bindless descriptor arrays.
         */
        MKT_NODISCARD virtual auto IsBindless() const -> bool = 0;

    protected:
        /**
         * Creates the native binding-layout object.
         */
        auto Initialize() -> void override = 0;

        /**
         * Releases the native binding-layout object.
         */
        auto Destroy() -> void override = 0;
    };

    using BindingLayoutHandle = core::Ref<IBindingLayout>;

    struct PipelineLayoutCreateDescription;

    /**
     * Combines binding layouts and push-constant visibility for a pipeline.
     */
    class IPipelineLayout : public DeviceObject {
    public:
        using DeviceObject::Initialize;

        /** The binding layouts and push-constant block the layout was created with. */
        MKT_NODISCARD virtual auto GetDescription() const -> const PipelineLayoutCreateDescription& = 0;

    protected:
        /**
         * Creates the native pipeline-layout object.
         */
        auto Initialize() -> void override = 0;

        /**
         * Releases the native pipeline-layout object.
         */
        auto Destroy() -> void override = 0;
    };

    using PipelineLayoutHandle = core::Ref<IPipelineLayout>;

    /**
     * Creation parameters for an @ref IPipelineLayout.
     */
    struct PipelineLayoutCreateDescription {
        core::usize mPushConstantsSize{ kMaxPushConstantSize };
        ShaderFlags mPushConstantsVisibility{ ShaderFlagsBits::All };
        eastl::fixed_vector<BindingLayoutHandle, kMaxBindingLayouts> mBindingLayouts{};

        auto SetPushConstantSize( core::usize size ) -> PipelineLayoutCreateDescription&;

        auto SetPushConstantsVisibility( ShaderFlags stage ) -> PipelineLayoutCreateDescription&;

        auto AddBindingLayout( BindingLayoutHandle layout ) -> PipelineLayoutCreateDescription&;
    };

    /**
     * Base interface for immutable graphics, compute and ray-tracing pipelines.
     */
    class IPipeline : public DeviceObject {
    public:
        /**
         * Returns the pipeline bind point.
         */
        MKT_NODISCARD virtual auto GetPipelineType() const -> PipelineType = 0;

        /**
         * Returns the layout used to bind resources to this pipeline.
         */
        MKT_NODISCARD virtual auto GetPipelineLayout() const -> PipelineLayoutHandle = 0;

        /**
         * Performs the operation represented by IPipeline.
         */
        ~IPipeline() override = default;
    };

    using PipelineHandle = core::Ref<IPipeline>;

    /**
     * Shader and layout configuration for a compute pipeline.
     */
    struct ComputePipelineDescription {
        ShaderModuleHandle mStage{};
        PipelineLayoutHandle mPipelineLayout{};

        auto SetComputeStage( ShaderModuleHandle handle ) -> ComputePipelineDescription&;

        auto SetPipelineLayout( PipelineLayoutHandle handle ) -> ComputePipelineDescription&;
    };

    /**
     * Controls how fragment output combines with an existing render target.
     * RGB and alpha have separate factors and operations.
     */
    struct BlendState {
        bool mEnabled{ true };

        BlendFactor mSrcColorFactor{ BlendFactor::eSrcAlpha };
        BlendFactor mDstColorFactor{ BlendFactor::eOneMinusSrcAlpha };
        BlendOperation mColorOperation{ BlendOperation::eAdd };

        BlendFactor mSrcAlphaFactor{ BlendFactor::eOne };
        BlendFactor mDstAlphaFactor{ BlendFactor::eOneMinusSrcAlpha };
        BlendOperation mAlphaOperation{ BlendOperation::eAdd };

        ColorWriteMask mWriteMask{ ColorWriteMask::eRGBA };

        /**
         * Enables or disables blending without changing its factors.
         * @param value Whether fragments blend with the current target.
         * @returns This blend state for chained configuration.
         */
        auto SetEnabled( bool value ) -> BlendState&;

        /**
         * Sets the factor multiplying the fragment's RGB output.
         * @param value Source RGB blend factor.
         * @returns This blend state for chained configuration.
         */
        auto SetSrcColorFactor( BlendFactor value ) -> BlendState&;

        /**
         * Sets the factor multiplying the target's existing RGB.
         * @param value Destination RGB blend factor.
         * @returns This blend state for chained configuration.
         */
        auto SetDstColorFactor( BlendFactor value ) -> BlendState&;

        /**
         * Sets how the weighted source and destination RGB are combined.
         * @param value RGB blend operation.
         * @returns This blend state for chained configuration.
         */
        auto SetColorOperation( BlendOperation value ) -> BlendState&;

        /**
         * Sets the factor multiplying the fragment's alpha.
         * @param value Source alpha factor; use Zero, One, or an alpha factor.
         * @returns This blend state for chained configuration.
         */
        auto SetSrcAlphaFactor( BlendFactor value ) -> BlendState&;

        /**
         * Sets the factor multiplying the target's existing alpha.
         * @param value Destination alpha factor; use Zero, One, or an alpha factor.
         * @returns This blend state for chained configuration.
         */
        auto SetDstAlphaFactor( BlendFactor value ) -> BlendState&;

        /**
         * Sets how the weighted source and destination alpha are combined.
         * @param value Alpha blend operation.
         * @returns This blend state for chained configuration.
         */
        auto SetAlphaOperation( BlendOperation value ) -> BlendState&;

        /**
         * Selects writable color channels, including when blending is disabled.
         * @param value Channels that fragment output may update.
         * @returns This blend state for chained configuration.
         */
        auto SetWriteMask( ColorWriteMask value ) -> BlendState&;
    };

    /**
     * Immutable graphics pipeline state and attached shader modules.
     */
    struct GraphicsPipelineDescription {
        bool mEnableDepthTest{ true };
        bool mEnableDepthWrite{ true };
        bool mEnableDepthClamp{ false }; /**< nothing is cut off at the near and far planes ( SetDepthClamp ) */
        bool mEnableStencilTest{ false };

        BlendState mAlphaBlendState{};
        bool mEnableSampleRateShading{ false };

        /** The first target's alpha decides how many samples a fragment covers: smooth edges for cut-out materials. */
        bool mAlphaToCoverage{ false };

        core::f32 mPolygonLineWidth{ 1.0f };

        Multisampling mMultisampling{ Multisampling::eMsaaX1 };
        CullMode mCullMode{ CullMode::eNone };
        PolygonMode mPolygonMode{ PolygonMode::eFill };
        PrimitiveTopology mPrimitiveTopology{ PrimitiveTopology::eTriangleList };
        WindingOrder mWindingOrder{ WindingOrder::eCounterClockwise };
        CompareOp mDepthCompareOp{ CompareOp::eLessOrEqual };

        // Resources
        InputLayoutHandle mInputLayout{};
        PipelineLayoutHandle mPipelineLayout{};

        /** Shaders */
        eastl::fixed_hash_map<ShaderType, ShaderModuleHandle, kMaxShaders> mShaders{};

        Format mDepthFormat{};
        eastl::fixed_vector<Format, kMaxColorFormats> mColorFormats{};

        auto SetPipelineLayout( PipelineLayoutHandle handle ) -> GraphicsPipelineDescription&;

        auto SetInputLayout( InputLayoutHandle handle ) -> GraphicsPipelineDescription&;

        auto SetPolygonMode( PolygonMode mode ) -> GraphicsPipelineDescription&;

        auto SetTopology( PrimitiveTopology topology ) -> GraphicsPipelineDescription&;

        auto SetMultisampling( Multisampling msaa ) -> GraphicsPipelineDescription&;
        auto SetAlphaToCoverage( bool enabled ) -> GraphicsPipelineDescription&;

        /** Replaces the shader of the same stage. */
        auto AddShader( ShaderModuleHandle handle ) -> GraphicsPipelineDescription&;

        auto SetCullMode( CullMode mode ) -> GraphicsPipelineDescription&;

        /**
         * Sets the blending factors, operations, and write mask for all color attachments.
         * @param state Blend configuration, including whether blending is enabled.
         * @returns This description for chained configuration.
         */
        auto SetAlphaBlendState( const BlendState& state ) -> GraphicsPipelineDescription&;

        /**
         * Enables or disables the current blend state, preserving its other settings.
         * @param value Whether fragments blend with the current color attachments.
         * @returns This description for chained configuration.
         */
        auto SetBlendEnable( bool value ) -> GraphicsPipelineDescription&;

        auto SetDepthTest( bool value ) -> GraphicsPipelineDescription&;

        auto SetDepthWrite( bool value ) -> GraphicsPipelineDescription&;

        /** Draws what lies in front of the near plane or behind the far one at that plane's depth, instead of cutting it off. */
        auto SetDepthClamp( bool value ) -> GraphicsPipelineDescription&;

        auto SetDepthFormat( Format format ) -> GraphicsPipelineDescription&;

        auto AddColorFormat( Format format ) -> GraphicsPipelineDescription&;

        auto SetWindingOrder( WindingOrder order ) -> GraphicsPipelineDescription&;
    };

    /**
     * Immutable graphics pipeline created from @ref GraphicsPipelineDescription.
     */
    class GraphicsPipeline : public IPipeline {
    public:
        /**
         * Creates a graphics-pipeline wrapper.
         *
         * @param desc Immutable graphics-pipeline description.
         */
        explicit GraphicsPipeline(const GraphicsPipelineDescription& desc);

        /**
         * Returns the immutable description used to create this pipeline.
         */
        MKT_NODISCARD auto GetDescription() const noexcept -> const GraphicsPipelineDescription&;

        /**
         * Returns the layout used by this graphics pipeline.
         *
         * @returns The pipeline layout.
         */
        MKT_NODISCARD auto GetPipelineLayout() const -> PipelineLayoutHandle override;

        /**
         * Returns type of pipeline.
         *
         * @returns The pipeline type.
         */
        MKT_NODISCARD auto GetPipelineType() const -> PipelineType override;

    protected:
        GraphicsPipelineDescription mDesc{};
    };

    /**
     * Immutable compute pipeline created from @ref ComputePipelineDescription.
     */
    class ComputePipeline : public IPipeline {
    public:
        /**
         * Creates a compute-pipeline wrapper.
         *
         * @param desc Immutable compute-pipeline description.
         */
        explicit ComputePipeline(const ComputePipelineDescription& desc);

        /**
         * Returns the immutable description used to create this pipeline.
         */
        MKT_NODISCARD auto GetDescription() const noexcept -> const ComputePipelineDescription&;

        /**
         * Returns the layout used by this compute pipeline.
         *
         * @returns The pipeline layout.
         */
        MKT_NODISCARD auto GetPipelineLayout() const -> PipelineLayoutHandle override;

        /**
         * Returns type of pipeline.
         *
         * @returns The pipeline type.
         */
        MKT_NODISCARD auto GetPipelineType() const -> PipelineType override;

    protected:
        ComputePipelineDescription mDesc{};
    };

    /** The shaders of a ray-tracing pipeline. Triangles only: one hit group. */
    struct RayTracingPipelineDescription {
        ShaderModuleHandle mRayGeneration{};
        ShaderModuleHandle mMiss{};
        ShaderModuleHandle mClosestHit{};

        eastl::string mRayGenerationEntry{ "RayGeneration" };
        eastl::string mMissEntry{ "Miss" };
        eastl::string mClosestHitEntry{ "ClosestHit" };
        eastl::string mHitGroupName{ "TriangleHitGroup" };

        core::u32 mPayloadBytes{ 32 };
        core::u32 mRecursionDepth{ 3 };

        PipelineLayoutHandle mPipelineLayout{};
    };

    /** Owns the ray-tracing pipeline and its shader-group definitions.
     *
     * Uses the same pipeline layout and command-list binding operations as
     * graphics and compute. Resources and constants belong to the caller.
     */
    class RayTracingPipeline : public IPipeline {
    public:
        /** Retains the immutable shader and pipeline-layout description.
         *
         * @param description Ray-tracing pipeline configuration.
         */
        explicit RayTracingPipeline( const RayTracingPipelineDescription& description );

        /** Returns the immutable shader entries, hit-group name and layout.
         *
         * @return Description retained by this pipeline.
         */
        MKT_NODISCARD auto GetDescription() const -> const RayTracingPipelineDescription&;

        /** Identifies the ray-tracing bind point.
         *
         * @return PipelineType::eRayTracing.
         */
        MKT_NODISCARD auto GetPipelineType() const -> PipelineType override;

        /** Returns the layout shared by resource and constant binding.
         *
         * @return The layout supplied when the pipeline was created.
         */
        MKT_NODISCARD auto GetPipelineLayout() const -> PipelineLayoutHandle override;

        ~RayTracingPipeline() override = default;

    protected:
        RayTracingPipelineDescription mDescription{};
    };

    using RayTracingPipelineHandle = core::Ref<RayTracingPipeline>;
}// namespace mikoto::renderer::rhi

#endif// MIKOTO_RENDERER_RHI_PIPELINE_HH

