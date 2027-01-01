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

#include <bit>

#include <EASTL/unique_ptr.h>

#include <Core/Exception.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>

#include <Rhi/CommandQueue.hh>
#include <Rhi/Denoiser.hh>
#include <Rhi/DeviceObject.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Null/NullDevice.hh>
#include <Rhi/OpenGL/OpenGLDevice.hh>
#include <Rhi/QueryPool.hh>
#include <Rhi/Shader.hh>
#include <Rhi/Vulkan/VulkanDevice.hh>

#if defined( MIKOTO_PLATFORM_WINDOWS )
#include <Rhi/D3D11/D3D11Device.hh>
#include <Rhi/D3D12/D3D12Device.hh>

#endif

namespace mikoto::rhi {

    // =================================================
    // Objects of a device
    // =================================================

    Object::Object( void* pointer )
        : mType{ Type::Pointer }, mPointer{ pointer } {
    }

    Object::Object( core::u64 integer )
        : mType{ Type::Integer }, mInteger{ integer } {
    }

    DeviceObject::DeviceObject( HeapType heapType, ResourceType resourceType )
        : mResourceType{ resourceType }, mHeapType{ heapType } {
    }

    auto DeviceObject::Initialize( IGpuDevice* device ) -> void {
        MKT_BEGIN_PROFILER();
        mDevice = device;
        Initialize();
    }

    auto DeviceObject::OnUnreferenced() const noexcept -> void {
        auto *lifetimes{ mDevice && !mIsDestroyedAtOnce ? mDevice->GetLifetimes() : nullptr };

        if ( !lifetimes ) {
            delete this;
            return;
        }

        lifetimes->Retire( this );
    }

    auto DeviceObject::SetDebugName( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();
        mDebugName = name;
    }

    auto DeviceObject::GetDebugName() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return mDebugName;
    }

    auto DeviceObject::GetDefaultDebugName() -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return "DeviceObject";
    }

    auto DeviceObject::GetNativeHandle( ObjectType ) -> Object {
        MKT_BEGIN_PROFILER();
        return Object( nullptr );
    }

    auto DeviceObject::GetNativeHandle( ObjectType type ) const -> Object {
        MKT_BEGIN_PROFILER();
        return const_cast<DeviceObject*>( this )->GetNativeHandle( type );
    }

    auto DeviceObject::GetHeapType() const -> HeapType {
        MKT_BEGIN_PROFILER();
        return mHeapType;
    }

    auto DeviceObject::GetOwningDevice() const -> IGpuDevice* {
        return mDevice;
    }

    // =================================================
    // Shaders
    // =================================================

    auto ShaderModuleCreateDescription::SetSourceName( eastl::string_view name ) -> ShaderModuleCreateDescription & {
        mSourceName = name;
        return *this;
    }

    auto ShaderModuleCreateDescription::SetLanguage( ShaderLanguage language ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mLanguage = language;
        return *this;
    }

    auto ShaderModuleCreateDescription::SetContents( filesystem::FileHandle file ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        return SetContents( file->GetContentsBytes(), file->GetSize() );
    }

    auto ShaderModuleCreateDescription::SetContents( const void *contents, core::usize contentsByteSize ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mShaderContents = contents;
        mShaderContentsSize = contentsByteSize;

        return *this;
    }

    auto ShaderModuleCreateDescription::SetStage( ShaderType stage ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mType = stage;
        return *this;
    }

    auto ShaderModuleCreateDescription::SetEntryPoint( eastl::string_view name ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mEntryPoint = name;
        return *this;
    }

    // =================================================
    // Denoisers
    // =================================================

    DenoiserBase::DenoiserBase( const DenoiserDescription &description )
        : mDescription{ description } {
    }

    auto DenoiserBase::GetDescription() const -> const DenoiserDescription & {
        return mDescription;
    }

    auto DenoiserBase::GetError() const -> const eastl::string & {
        return mError;
    }

    auto DenoiserBase::IsReady() const -> bool {
        return mReady;
    }

    auto DenoiserBase::Initialize() -> void {
        mError = "The selected denoiser is not implemented by this graphics backend.";
    }

    auto DenoiserBase::Destroy() -> void {
        mReady = false;
    }

    // =================================================
    // Queries
    // =================================================

    static constexpr core::u32 kMaximumQueries{ 65536 };

    auto TimestampCalibration::IsValid() const -> bool {
        return mTickNanoseconds > 0.0;
    }

    auto TimestampCalibration::GetNanoseconds( const core::u64 ticks ) const -> core::f64 {
        // Whole ticks first: as floating point the counters would lose their last digits. Masked, a
        // counter that wrapped around still gives a small difference.
        const auto after{ ( ticks - mGpuTicks ) & mValidMask };
        const auto before{ ( mGpuTicks - ticks ) & mValidMask };
        const auto elapsed{ after <= before ? static_cast<core::f64>( after ) : -static_cast<core::f64>( before ) };

        return mCpuNanoseconds + elapsed * mTickNanoseconds;
    }

    auto GetValueCount( const QueryPoolDescription& description ) -> core::u32 {
        switch ( description.mType ) {
            case QueryType::eMeshShader:
            case QueryType::ePipelineStatistics:
                return static_cast<core::u32>( std::popcount( description.mStatisticsMask ) );
            case QueryType::eTransformFeedback:
                return 2;
            default:
                return 1;
        }
    }

    auto ResolveQueryPool( QueryPoolDescription description, const QueryCapabilities& capabilities ) -> QueryPoolDescription {
        if ( !capabilities.mSupported || !description.mCount || description.mCount > kMaximumQueries ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported query pool type or invalid query count." );
        }

        if ( description.mStatisticsMask & ~capabilities.mStatisticsMask ) {
            MKT_THROW_RUNTIME_ERROR( "Query pool requests unavailable pipeline statistics." );
        }

        if ( description.mPreciseOcclusion && !capabilities.mPreciseOcclusion ) {
            MKT_THROW_RUNTIME_ERROR( "Precise occlusion queries are unavailable." );
        }

        if ( !description.mStatisticsMask ) {
            description.mStatisticsMask = capabilities.mStatisticsMask;
        }

        return description;
    }

    auto ValidateQueries( const QueryPoolDescription& description, const core::u32 first, const core::u32 count ) -> void {
        if ( !count || first >= description.mCount || count > description.mCount - first ) {
            MKT_THROW_RUNTIME_ERROR( "GPU query range exceeds its pool." );
        }
    }

    // =================================================
    // Queues
    // =================================================

    auto SubmitInfo::AddCommandList( CommandListHandle cmd ) -> SubmitInfo & {
        mCommands.emplace_back( cmd );
        return *this;
    }

    auto SubmitInfo::AddWait( FenceHandle fence, core::u64 value ) -> SubmitInfo & {
        mWaits.emplace_back( SignalInfo{
            .mSignalValue = value,
            .mSignalFence = eastl::move( fence ) } );

        return *this;
    }

    auto SubmitInfo::AddSignal( FenceHandle fence, core::u64 value ) -> SubmitInfo & {
        mSignals.emplace_back( SignalInfo{
            .mSignalValue = value,
            .mSignalFence = eastl::move( fence ) } );

        return *this;
    }

    auto SubmitInfo::AddAcquireWait( SwapChainHandle swapChain ) -> SubmitInfo & {
        mAcquireWaits.emplace_back( eastl::move( swapChain ) );
        return *this;
    }

    auto SubmitInfo::AddPresentSignal( SwapChainHandle swapChain ) -> SubmitInfo & {
        mPresentSignals.emplace_back( eastl::move( swapChain ) );
        return *this;
    }

    auto SubmitInfo::AddCommandLists( eastl::span<CommandListHandle> commands ) -> SubmitInfo & {
        mCommands.insert( mCommands.end(), commands.begin(), commands.end() );
        return *this;
    }

    auto SubmitInfo::AddWaits( eastl::span<SignalInfo> signals ) -> SubmitInfo & {
        mWaits.insert( mWaits.end(), signals.begin(), signals.end() );
        return *this;
    }

    auto SubmitInfo::AddSignals( eastl::span<SignalInfo> signals ) -> SubmitInfo & {
        mSignals.insert( mSignals.end(), signals.begin(), signals.end() );
        return *this;
    }

    // =================================================
    // The device
    // =================================================

    auto rhi::IGpuDevice::Create( const rhi::GpuDeviceCreateInfo &createInfo ) -> eastl::unique_ptr<rhi::IGpuDevice> {
        MKT_BEGIN_PROFILER();

        switch ( createInfo.mApi ) {
            case rhi::GraphicsAPI::eOpenGL:
            case rhi::GraphicsAPI::eOpenGLES:
                return eastl::make_unique<opengl::Device>( createInfo );
            case rhi::GraphicsAPI::eVulkan:
                return eastl::make_unique<vulkan::Device>( createInfo );
#if defined( MIKOTO_PLATFORM_WINDOWS )
            case rhi::GraphicsAPI::eD3D11:
                return eastl::make_unique<d3d11::Device>( createInfo );
            case rhi::GraphicsAPI::eD3D12:
                return eastl::make_unique<d3d12::Device>( createInfo );
#endif
            case rhi::GraphicsAPI::eNull:
                return eastl::make_unique<null::Device>( createInfo );
            default:;
        }

        return nullptr;
    }

}// namespace mikoto::rhi
