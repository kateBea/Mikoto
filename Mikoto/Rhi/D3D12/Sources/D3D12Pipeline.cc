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

#include <cstring>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Rhi/Pipeline.hh>
#include <Rhi/Types.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )

// D3D12 extension library.
#include <Platform/Windows/Windows.hh>

#include <directx/d3d12.h>
#include <directx/d3dx12.h>
#include <wrl.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>

#include <Rhi/D3D12/D3D12Device.hh>
#include <Rhi/D3D12/D3D12Pipeline.hh>
#include <Rhi/D3D12/D3D12Shader.hh>
#include <Rhi/D3D12/Direct3D12Helpers.hh>
#include <Rhi/Utility.hh>

namespace mikoto::rhi::d3d12 {

    using namespace mikoto::core;

    using Microsoft::WRL::ComPtr;

    // Goes up whenever the same description of ours becomes another one of D3D12. Otherwise every
    // stored pipeline would be looked up under its old name, refused, and never stored again.
    static constexpr u32 kPipelineKeyVersion{ 1 };

    // Two numbers say where a ray met a triangle.
    static constexpr UINT kAttributeBytes{ 2 * sizeof( f32 ) };

    // 64-bit FNV-1a. http://www.isthe.com/chongo/tech/comp/fnv/index.html
    static constexpr u64 kHashOffset{ 14695981039346656037ull };
    static constexpr u64 kHashPrime{ 1099511628211ull };

    static auto CheckRT( HRESULT result ) -> void {
        if ( FAILED( result ) ) {
            MKT_THROW_RUNTIME_ERROR( "D3D12 ray-tracing operation failed." );
        }
    }

    static auto RayDevice( rhi::IGpuDevice* device ) -> ComPtr<ID3D12Device5> {
        ComPtr<ID3D12Device5> result{};
        CheckRT( static_cast<Device*>( device )->GetDevice()->QueryInterface( IID_PPV_ARGS( &result ) ) );
        return result;
    }

    static auto HashBytes( u64 hash, const void* data, const usize size ) -> u64 {
        for ( const auto byte: eastl::span{ static_cast<const u8*>( data ), size } ) {
            hash = ( hash ^ byte ) * kHashPrime;
        }

        return hash;
    }

    template<typename Value>
        requires( std::is_arithmetic_v<Value> || std::is_enum_v<Value> )
    static auto HashValue( const u64 hash, const Value value ) -> u64 {
        return HashBytes( hash, &value, sizeof( value ) );
    }

    static auto HashShader( const u64 hash, const rhi::ShaderModuleHandle& shader ) -> u64 {
        return HashBytes( HashValue( hash, shader->GetType() ), shader->GetContents(), shader->GetContentsByteSize() );
    }

    static auto HashLayout( const u64 hash, const rhi::PipelineLayoutHandle& layout ) -> u64 {
        if ( layout.IsEmpty() ) {
            return hash;
        }

        const auto signature{ core::checked_cast<const PipelineLayout*>( layout.GetPtr() )->GetSignature() };
        return HashBytes( hash, signature.data(), signature.size() );
    }

    static auto GetPipelineKey( const rhi::ComputePipelineDescription& description ) -> u64 {
        return HashLayout( HashShader( HashValue( kHashOffset, kPipelineKeyVersion ), description.mStage ), description.mPipelineLayout );
    }

    // What the library's names stand for. Leaving something out is safe: the library compares the whole
    // description before it hands a pipeline out, and one that differs is made as if it weren't there.
    static auto GetPipelineKey( const rhi::GraphicsPipelineDescription& description, const eastl::span<const D3D12_INPUT_ELEMENT_DESC> inputs ) -> u64 {
        auto key{ HashLayout( HashValue( kHashOffset, kPipelineKeyVersion ), description.mPipelineLayout ) };
        const auto add{ [&key]( const auto... values ) {
            ( ( key = HashValue( key, values ) ), ... );
        } };

        for ( usize type{}; type < static_cast<usize>( rhi::ShaderType::eCount ); ++type ) {
            const auto shader{ description.mShaders.find( static_cast<rhi::ShaderType>( type ) ) };

            if ( shader != description.mShaders.end() ) {
                key = HashShader( key, shader->second );
            }
        }

        for ( const auto& input: inputs ) {
            key = HashBytes( key, input.SemanticName, std::strlen( input.SemanticName ) );
            add( input.SemanticIndex, input.Format, input.InputSlot, input.AlignedByteOffset, input.InputSlotClass );
        }

        for ( const auto format: description.mColorFormats ) {
            add( format );
        }

        const auto& blend{ description.mAlphaBlendState };
        add( blend.mEnabled, blend.mSrcColorFactor, blend.mDstColorFactor, blend.mColorOperation );
        add( blend.mSrcAlphaFactor, blend.mDstAlphaFactor, blend.mAlphaOperation, blend.mWriteMask );
        add( description.mPrimitiveTopology, description.mPolygonMode, description.mCullMode, description.mWindingOrder, description.mMultisampling, description.mAlphaToCoverage );
        add( description.mDepthFormat, description.mDepthCompareOp, description.mEnableDepthTest, description.mEnableDepthWrite, description.mEnableDepthClamp, description.mEnableStencilTest );
        return key;
    }

    /** Empty without such a stage. */
    static auto GetBytecode( const rhi::GraphicsPipelineDescription& description, const rhi::ShaderType type ) -> CD3DX12_SHADER_BYTECODE {
        const auto stage{ description.mShaders.find( type ) };

        if ( stage == description.mShaders.end() ) {
            return { nullptr, 0 };
        }

        return { stage->second->GetContents(), stage->second->GetContentsByteSize() };
    }

    GraphicsPipeline::GraphicsPipeline( const rhi::GraphicsPipelineDescription& info )
        : rhi::GraphicsPipeline{ info } {
        MKT_BEGIN_PROFILER();
        // Resources
        PipelineLayout* pipelineLayout{ core::checked_cast<PipelineLayout*>( mDesc.mPipelineLayout.GetPtr() ) };

        if ( pipelineLayout ) {
            ID3D12RootSignature* rootSignature{ *pipelineLayout };
            mD3D12PipelineDesc.pRootSignature = rootSignature;
        }

        // Input layout
        if ( !mDesc.mInputLayout.IsEmpty() ) {
            InputLayout* inputLayout{ core::checked_cast<InputLayout*>( mDesc.mInputLayout.GetPtr() ) };

            MKT_ASSERT( inputLayout->GetInputElementsCount() != 0, "Cannot pass an empty input layout." );

            mD3D12PipelineDesc.InputLayout.NumElements = inputLayout->GetInputElementsCount();
            mD3D12PipelineDesc.InputLayout.pInputElementDescs = inputLayout->GetInputElements();
        }

        MKT_ASSERT( mDesc.mShaders.contains( rhi::ShaderType::eMesh ) || mDesc.mShaders.contains( rhi::ShaderType::eVertex ),
            "A graphics pipeline requires a vertex or mesh shader." );
        mD3D12PipelineDesc.VS = GetBytecode( mDesc, rhi::ShaderType::eVertex );
        mD3D12PipelineDesc.PS = GetBytecode( mDesc, rhi::ShaderType::ePixel );
        mD3D12PipelineDesc.DS = GetBytecode( mDesc, rhi::ShaderType::eDomain );
        mD3D12PipelineDesc.HS = GetBytecode( mDesc, rhi::ShaderType::eHull );
        mD3D12PipelineDesc.GS = GetBytecode( mDesc, rhi::ShaderType::eGeometry );

        // The default culls back faces; what is culled always comes from the description.
        CD3DX12_RASTERIZER_DESC rasterDesc{ CD3DX12_DEFAULT{} };
        rasterDesc.FillMode = d3d12::GetFillMode( mDesc.mPolygonMode );
        rasterDesc.CullMode = d3d12::GetCullMode( mDesc.mCullMode );
        rasterDesc.FrontCounterClockwise = mDesc.mWindingOrder == rhi::WindingOrder::eCounterClockwise ? TRUE : FALSE;
        rasterDesc.DepthClipEnable = mDesc.mEnableDepthClamp ? FALSE : TRUE;
        rasterDesc.MultisampleEnable = mDesc.mMultisampling != rhi::Multisampling::eMsaaX1;
        mD3D12PipelineDesc.RasterizerState = rasterDesc;
        mD3D12PipelineDesc.PrimitiveTopologyType = d3d12::GetTopologyType( mDesc.mPrimitiveTopology );

        // Apply the shared blend contract to each enabled render target.
        CD3DX12_BLEND_DESC blendDesc{ CD3DX12_DEFAULT{} };
        blendDesc.AlphaToCoverageEnable = mDesc.mAlphaToCoverage;
        blendDesc.IndependentBlendEnable = TRUE;

        const auto& blend{ mDesc.mAlphaBlendState };
        MKT_ASSERT( mDesc.mColorFormats.size() <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT,
            "Number of color formats exceeds maximum concurrent RTV supported" );

        for ( UINT i{ 0 }; i < mDesc.mColorFormats.size(); ++i ) {
            // Integer targets ( IDs, packed data ) cannot blend, and D3D12 refuses a pipeline that asks for it.
            const bool canBlend{ rhi::GetFormatInfo( mDesc.mColorFormats[i] ).mKind != rhi::FormatKind::Integer };
            auto& target{ blendDesc.RenderTarget[i] };

            target.BlendEnable = blend.mEnabled && canBlend ? TRUE : FALSE;
            target.SrcBlend = d3d12::GetBlendFactor( blend.mSrcColorFactor );
            target.DestBlend = d3d12::GetBlendFactor( blend.mDstColorFactor );
            target.BlendOp = d3d12::GetBlendOp( blend.mColorOperation );
            target.SrcBlendAlpha = d3d12::GetBlendFactor( blend.mSrcAlphaFactor );
            target.DestBlendAlpha = d3d12::GetBlendFactor( blend.mDstAlphaFactor );
            target.BlendOpAlpha = d3d12::GetBlendOp( blend.mAlphaOperation );
            target.RenderTargetWriteMask = d3d12::GetColorWriteMask( blend.mWriteMask );
        }

        mD3D12PipelineDesc.BlendState = blendDesc;

        // Avoid enabling depth or stencil operations without a matching attachment.
        const bool hasDepth{ mDesc.mDepthFormat != rhi::Format::eUnknown };
        CD3DX12_DEPTH_STENCIL_DESC depthDesc{ CD3DX12_DEFAULT{} };
        depthDesc.DepthFunc = d3d12::GetCompareOp( mDesc.mDepthCompareOp );
        depthDesc.DepthEnable = hasDepth && mDesc.mEnableDepthTest ? TRUE : FALSE;
        depthDesc.DepthWriteMask = hasDepth && mDesc.mEnableDepthTest && mDesc.mEnableDepthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        depthDesc.StencilEnable = hasDepth && mDesc.mEnableStencilTest ? TRUE : FALSE;

        mD3D12PipelineDesc.DepthStencilState = depthDesc;
        mD3D12PipelineDesc.SampleMask = UINT_MAX;

        // Output
        mD3D12PipelineDesc.NumRenderTargets = mDesc.mColorFormats.size();

        for ( UINT i{ 0 }; i < mDesc.mColorFormats.size(); ++i ) {
            mD3D12PipelineDesc.RTVFormats[i] = d3d12::GetFormat( mDesc.mColorFormats[i] );
        }

        mD3D12PipelineDesc.DSVFormat = mDesc.mEnableDepthTest || mDesc.mEnableStencilTest ? d3d12::GetFormat( mDesc.mDepthFormat ) : DXGI_FORMAT_UNKNOWN;

        // MSAA
        mD3D12PipelineDesc.SampleDesc.Count = d3d12::GetSampleCount( mDesc.mMultisampling );
        mD3D12PipelineDesc.SampleDesc.Quality = 0;

        mRequiresEmptySignature = mDesc.mPipelineLayout.IsEmpty();
    }

    auto GraphicsPipeline::GetNativeHandle( rhi::ObjectType type ) -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return rhi::Object{ nullptr };
    }

    auto GraphicsPipeline::GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return rhi::Object{ nullptr };
    }

    auto GraphicsPipeline::SetDebugName( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();

        if ( name.empty() ) {
            return;
        }

        mDebugName = name;
        mPipelineState->SetName( string::ToWide( mDebugName ).c_str() );
    }

    auto GraphicsPipeline::HasEmptyRootSignature() const -> bool {
        MKT_BEGIN_PROFILER();
        return mRequiresEmptySignature;
    }

    GraphicsPipeline::~GraphicsPipeline() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    GraphicsPipeline::operator ID3D12PipelineState*() const {
        MKT_BEGIN_PROFILER();
        return mPipelineState.Get();
    }

    auto GraphicsPipeline::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        Device* device{ core::checked_cast<Device*>( mDevice ) };
        auto& library{ device->GetPipelineLibrary() };

        if ( HasEmptyRootSignature() ) {
            mD3D12PipelineDesc.pRootSignature = device->GetEmptyRootSignature();
        }

        const auto& inputs{ mD3D12PipelineDesc.InputLayout };
        const auto key{ GetPipelineKey( mDesc, { inputs.pInputElementDescs, inputs.NumElements } ) };
        HRESULT result{};

        if ( mDesc.mShaders.contains( rhi::ShaderType::eMesh ) ) {
            // MS/AS require a pipeline stream rather than the legacy VS descriptor.
            // The common root signature and translated raster/depth/blend state stay shared.
            // https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html#pipeline-state-objects
            D3DX12_MESH_SHADER_PIPELINE_STATE_DESC meshDescription{};
            meshDescription.pRootSignature = mD3D12PipelineDesc.pRootSignature;
            meshDescription.MS = GetBytecode( mDesc, rhi::ShaderType::eMesh );
            meshDescription.AS = GetBytecode( mDesc, rhi::ShaderType::eTask );
            meshDescription.PS = mD3D12PipelineDesc.PS;
            meshDescription.BlendState = mD3D12PipelineDesc.BlendState;
            meshDescription.SampleMask = mD3D12PipelineDesc.SampleMask;
            meshDescription.RasterizerState = mD3D12PipelineDesc.RasterizerState;
            meshDescription.DepthStencilState = mD3D12PipelineDesc.DepthStencilState;
            meshDescription.PrimitiveTopologyType = mD3D12PipelineDesc.PrimitiveTopologyType;
            meshDescription.NumRenderTargets = mD3D12PipelineDesc.NumRenderTargets;
            std::memcpy( meshDescription.RTVFormats, mD3D12PipelineDesc.RTVFormats, sizeof( meshDescription.RTVFormats ) );
            meshDescription.DSVFormat = mD3D12PipelineDesc.DSVFormat;
            meshDescription.SampleDesc = mD3D12PipelineDesc.SampleDesc;
            CD3DX12_PIPELINE_MESH_STATE_STREAM meshStream{ meshDescription };
            const D3D12_PIPELINE_STATE_STREAM_DESC streamDescription{
                .SizeInBytes = sizeof( meshStream ),
                .pPipelineStateSubobjectStream = &meshStream,
            };
            result = library.CreatePipeline( key, streamDescription, mPipelineState );
        }
        else {
            result = library.CreatePipeline( key, mD3D12PipelineDesc, mPipelineState );
        }

        if ( FAILED( result ) ) {
            for ( const auto& [stage, handle]: mDesc.mShaders ) {
                const auto* shader{ core::checked_cast<const Shader*>( handle.GetPtr() ) };
                MKT_CORE_LOGGER_ERROR( "D3D12 rejected pipeline shader: {}", shader->GetSourceName() );
            }

            // E_INVALIDARG alone hides stage-linkage and root-signature errors.
            // Preserve the backend's validation messages alongside shader names.
            ThrowIfFailed( result, device );
        }

        mIsAllocated = true;
    }

    auto GraphicsPipeline::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }

    ComputePipeline::ComputePipeline( const rhi::ComputePipelineDescription& info )
        : rhi::ComputePipeline{ info } {
        MKT_BEGIN_PROFILER();
        // Resources
        PipelineLayout* pipelineLayout{ core::checked_cast<PipelineLayout*>( mDesc.mPipelineLayout.GetPtr() ) };

        if ( pipelineLayout ) {
            ID3D12RootSignature* rootSignature{ *pipelineLayout };
            mD3D12PipelineDesc.pRootSignature = rootSignature;
        }

        // Compute shader
        mD3D12PipelineDesc.CS = CD3DX12_SHADER_BYTECODE{ mDesc.mStage->GetContents(), mDesc.mStage->GetContentsByteSize() };

        mD3D12PipelineDesc.NodeMask = 0;
        mD3D12PipelineDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

        mRequiresEmptySignature = mDesc.mPipelineLayout.IsEmpty();
    }

    auto ComputePipeline::GetNativeHandle( rhi::ObjectType type ) -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return rhi::Object{ nullptr };
    }

    auto ComputePipeline::GetNativeHandle( rhi::ObjectType type ) const -> rhi::Object {
        MKT_BEGIN_PROFILER();
        return rhi::Object{ nullptr };
    }

    auto ComputePipeline::SetDebugName( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();

        if ( name.empty() ) {
            return;
        }

        mDebugName = name;
        mPipelineState->SetName( string::ToWide( mDebugName ).c_str() );
    }

    auto ComputePipeline::HasEmptyRootSignature() const -> bool {
        MKT_BEGIN_PROFILER();
        return mRequiresEmptySignature;
    }

    ComputePipeline::operator ID3D12PipelineState*() const {
        MKT_BEGIN_PROFILER();
        return mPipelineState.Get();
    }

    ComputePipeline::~ComputePipeline() {
        MKT_BEGIN_PROFILER();

        if ( mIsAllocated ) {
            Destroy();
        }
    }

    auto ComputePipeline::Initialize() -> void {
        MKT_BEGIN_PROFILER();
        Device* device{ core::checked_cast<Device*>( mDevice ) };

        if ( HasEmptyRootSignature() ) {
            mD3D12PipelineDesc.pRootSignature = device->GetEmptyRootSignature();
        }

        ThrowIfFailed( device->GetPipelineLibrary().CreatePipeline( GetPipelineKey( mDesc ), mD3D12PipelineDesc, mPipelineState ) );

        mIsAllocated = true;
    }

    auto ComputePipeline::Destroy() -> void {
        MKT_BEGIN_PROFILER();
        mIsAllocated = false;
    }


    RayTracingPipeline::RayTracingPipeline( const rhi::RayTracingPipelineDescription& description )
        : rhi::RayTracingPipeline{ description } {
    }

    RayTracingPipeline::~RayTracingPipeline() {
        Destroy();
    }

    auto RayTracingPipeline::Initialize() -> void {
        auto device{ RayDevice( mDevice ) };

        // Separate libraries may all use main. Give each stage a unique state-object export.
        eastl::wstring names[]{ string::ToWide( mDescription.mRayGenerationEntry ), string::ToWide( mDescription.mMissEntry ),
            string::ToWide( mDescription.mClosestHitEntry ) };
        const auto hitGroupName{ string::ToWide( mDescription.mHitGroupName ) };
        mShaderExports = { hitGroupName + L"_RayGeneration", hitGroupName + L"_Miss", hitGroupName + L"_ClosestHit" };

        // Owns everything that it is made of until the pipeline exists.
        CD3DX12_STATE_OBJECT_DESC pipeline{ D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE };

        const rhi::ShaderModuleHandle shaders[]{ mDescription.mRayGeneration, mDescription.mMiss, mDescription.mClosestHit };

        for ( usize i{}; i < eastl::size( shaders ); ++i ) {
            const CD3DX12_SHADER_BYTECODE code{ shaders[i]->GetContents(), shaders[i]->GetContentsByteSize() };
            auto* library{ pipeline.CreateSubobject<CD3DX12_DXIL_LIBRARY_SUBOBJECT>() };
            library->SetDXILLibrary( &code );
            library->DefineExport( mShaderExports[i].c_str(), names[i].c_str() );
        }

        // Associate the triangle hit group with the caller's shared RHI layout.
        auto* hit{ pipeline.CreateSubobject<CD3DX12_HIT_GROUP_SUBOBJECT>() };
        hit->SetHitGroupExport( hitGroupName.c_str() );
        hit->SetHitGroupType( D3D12_HIT_GROUP_TYPE_TRIANGLES );
        hit->SetClosestHitShaderImport( mShaderExports[2].c_str() );

        pipeline.CreateSubobject<CD3DX12_RAYTRACING_SHADER_CONFIG_SUBOBJECT>()->Config( mDescription.mPayloadBytes, kAttributeBytes );
        pipeline.CreateSubobject<CD3DX12_GLOBAL_ROOT_SIGNATURE_SUBOBJECT>()->SetRootSignature( *core::checked_cast<PipelineLayout*>( mDescription.mPipelineLayout.GetPtr() ) );

        // Bottom levels may carry opacity micromaps ( RayTracingModule ): the pipeline must allow
        // them, or traversal ignores them.
        if ( static_cast<Device*>( mDevice )->AreOpacityMicromapsEnabled() ) {
            pipeline.CreateSubobject<CD3DX12_RAYTRACING_PIPELINE_CONFIG1_SUBOBJECT>()->Config( mDescription.mRecursionDepth, D3D12_RAYTRACING_PIPELINE_FLAG_ALLOW_OPACITY_MICROMAPS );
        }
        else {
            pipeline.CreateSubobject<CD3DX12_RAYTRACING_PIPELINE_CONFIG_SUBOBJECT>()->Config( mDescription.mRecursionDepth );
        }

        CheckRT( device->CreateStateObject( pipeline, IID_PPV_ARGS( &mPipeline ) ) );

        mIsAllocated = true;
    }

    auto RayTracingPipeline::Destroy() -> void {
        mPipeline.Reset();
        mIsAllocated = false;
    }

}// namespace mikoto::rhi::d3d12

#endif
