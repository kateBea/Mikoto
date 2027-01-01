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

#include <Core/Platform.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/FGDescriptions.hh>

#include <Logging/Logger.hh>

namespace mikoto::graphics {

    auto FGPipelineDescription::SetCullMode( rhi::CullMode mode ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mCullMode = mode;
        return *this;
    }

    auto FGPipelineDescription::SetPolygonMode( rhi::PolygonMode mode ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mPolygonMode = mode;
        return *this;
    }

    auto FGPipelineDescription::SetAlphaToCoverage( bool enabled ) -> FGPipelineDescription & {
        mAlphaToCoverage = enabled;
        return *this;
    }

    auto FGPipelineDescription::SetMultisampling( rhi::Multisampling msaa ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mMultisampling = msaa;
        return *this;
    }

    auto FGPipelineDescription::SetDepthTest( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mEnableDepthTest = value;
        return *this;
    }

    auto FGPipelineDescription::SetDepthWrite( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mEnableDepthWrite = value;
        return *this;
    }

    auto FGPipelineDescription::SetDepthClamp( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mEnableDepthClamp = value;
        return *this;
    }

    auto FGPipelineDescription::SetDepthFormat( rhi::Format format ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mDepthFormat = format;
        return *this;
    }

    auto FGPipelineDescription::SetAlphaBlendState( const rhi::BlendState &state ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mAlphaBlendState = state;
        return *this;
    }

    auto FGPipelineDescription::SetBlendEnable( bool value ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mAlphaBlendState.SetEnabled( value );
        return *this;
    }

    auto FGPipelineDescription::AddColorFormat( rhi::Format format ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mColorFormats.push_back( format );
        return *this;
    }

    auto FGPipelineDescription::AddBinding( const rhi::BindingLayoutItem &item ) -> FGPipelineDescription & {
        mBindings.push_back( item );
        return *this;
    }

    auto FGPipelineDescription::SetBindingVisibility( rhi::ShaderFlags visibility ) -> FGPipelineDescription & {
        mBindingVisibility = visibility;
        return *this;
    }

    auto FGPipelineDescription::AddVertexStream( const rhi::VertexBindingDescription &stream ) -> FGPipelineDescription & {
        mVertexStreams.push_back( stream );
        return *this;
    }

    auto FGPipelineDescription::AddVertexAttribute( const rhi::VertexAttributeDescription &attribute ) -> FGPipelineDescription & {
        mVertexAttributes.push_back( attribute );
        return *this;
    }

    auto FGPipelineDescription::SetName( eastl::string_view name ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto FGPipelineDescription::SetPipelineType( rhi::PipelineType type ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mPipelineType = type;
        return *this;
    }

    auto FGPipelineDescription::PushShader( const filesystem::Path &path, FGStageType stage, eastl::string_view entryPoint ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mShaders[stage] = path;
        mEntryPoints[stage] = entryPoint;
        return *this;
    }

    auto FGPipelineDescription::AddMacro( eastl::string_view name, eastl::string_view value ) -> FGPipelineDescription & {
        mMacros.push_back( shaders::ShaderMacro{ .mName = eastl::string{ name }, .mValue = eastl::string{ value } } );
        return *this;
    }

    auto FGPipelineDescription::SetTopology( rhi::PrimitiveTopology topology ) -> FGPipelineDescription & {
        MKT_BEGIN_PROFILER();
        mTopology = topology;
        return *this;
    }

    auto FGBufferDescription::SetName( eastl::string_view name ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mName = name;
        return *this;
    }

    auto FGBufferDescription::SetInitialData( memory::BufferSpanHandle data ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mInitialContents = data;
        mElementSizeBytes = data->GetSize();

        // If you specify initial data it means you to copy it to this
        // resource which means it must support being a copy Dest resource
        mBufferUsageFlags |= rhi::BufferUsageFlagsBits::CopyDest;

        return *this;
    }

    auto FGBufferDescription::SetUsage( rhi::BufferUsageFlags flags ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mBufferUsageFlags = flags;
        return *this;
    }

    auto FGBufferDescription::SetFormat( rhi::Format format ) -> FGBufferDescription & {
        mFormat = format;
        return *this;
    }

    auto FGBufferDescription::SetSizeBytes( core::usize byteSize ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mElementSizeBytes = byteSize;
        return *this;
    }

    auto FGBufferDescription::SetElementsSize( core::u32 elementCount, core::usize elementSizeBytes ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mElementCount = elementCount;
        mElementSizeBytes = elementSizeBytes;
        return *this;
    }

    auto FGBufferDescription::SetHeapType( rhi::HeapType heap ) -> FGBufferDescription & {
        MKT_BEGIN_PROFILER();
        mHeapType = heap;
        return *this;
    }

    auto FGDenoiserDescription::SetName( eastl::string_view value ) -> FGDenoiserDescription & {
        mName = value;
        return *this;
    }

    auto FGDenoiserDescription::SetType( rhi::ImageDenoiserType value ) -> FGDenoiserDescription & {
        mType = value;
        return *this;
    }

    auto FGDenoiserDescription::SetQuality( rhi::ImageDenoiserQuality value ) -> FGDenoiserDescription & {
        mQuality = value;
        return *this;
    }

    auto FGDenoiserDescription::SetPreset( rhi::RayReconstructionPreset preset ) -> FGDenoiserDescription & {
        mPreset = preset;
        return *this;
    }

    auto FGDenoiserDescription::SetInputSize( core::uint2 value ) -> FGDenoiserDescription & {
        mInputSize = value;
        return *this;
    }

    auto FGDenoiserDescription::SetOutputSize( core::uint2 value ) -> FGDenoiserDescription & {
        mOutputSize = value;
        return *this;
    }

    auto FGDenoiserDescription::SetGuides( bool provided ) -> FGDenoiserDescription & {
        mHasGuides = provided;
        return *this;
    }

}// namespace mikoto::graphics
