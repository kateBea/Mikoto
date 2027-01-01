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


#include <cmath>
#include <cstring>

#include <EASTL/algorithm.h>

#include <Assets/TextureUploader.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/CommandList.hh>
#include <Renderer/Rhi/CommandQueue.hh>
#include <Renderer/Rhi/DescriptorHeap.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    static auto GetDevice() -> rhi::IGpuDevice & {
        return *RenderSystem::Get().GetGpuDevice();
    }

    auto HasUserTables() -> bool {
        return GetDevice().GetDescriptorHeap() != nullptr;
    }

    auto CreateUserBuffer( u32 count, u32 stride, eastl::string_view name, eastl::span<const ubyte> contents ) -> eastl::shared_ptr<UserBuffer> {
        MKT_BEGIN_PROFILER_NAMED();

        const auto bytes{ usize{ count } * stride };

        // Never whatever the memory held before.
        eastl::vector<ubyte> data( bytes );
        eastl::copy_n( contents.begin(), eastl::min( contents.size(), bytes ), data.begin() );

        if ( !HasUserTables() ) {
            return eastl::make_shared<UserBuffer>( UserBuffer{
                .mName = eastl::string{ name },
                .mCount = count,
                .mStride = stride,
                .mBytes = eastl::move( data ),
            } );
        }

        auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
        storage->mDescription = rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( bytes )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::IndirectDraw | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
        storage->mBuffer = GetDevice().CreateBuffer( storage->mDescription );

        if ( !storage->mBuffer ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The graphics card has no {} bytes for a buffer.", bytes ) );
        }

        // Nobody waits here: the graphs that use it order themselves after the copy.
        auto commands{ GetDevice().CreateCommandList( rhi::QueueType::eGraphics ) };
        commands->Open( { .mScopeName = "Script buffer" } );
        commands->Write( storage->mBuffer.GetPtr(), data.data(), data.size() );
        commands->Close();
        GetDevice().GetQueue( rhi::QueueType::eGraphics )->ExecuteCommandLists( rhi::SubmitInfo{}
            .AddCommandList( commands ) );

        storage->mBarrierHistory = {
            .mStages = rhi::PipelineStageFlagsBits::Copy,
            .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
            .mIsValid = true,
        };

        return eastl::make_shared<UserBuffer>( UserBuffer{
            .mName = eastl::string{ name },
            .mCount = count,
            .mStride = stride,
            .mStorage = eastl::move( storage ),
        } );
    }

    auto CreateUserTexture( uint2 size, rhi::Format format, eastl::string_view name ) -> eastl::shared_ptr<UserTexture> {
        MKT_BEGIN_PROFILER_NAMED();

        const eastl::vector<ubyte> data( usize{ size.x } * size.y * rhi::GetFormatInfo( format ).mBytesPerBlock );

        auto storage{ eastl::make_shared<FGSharedTextureStorage>() };
        storage->mTexture = GetDevice().CreateTexture( rhi::TextureCreateDescription{}
            .SetName( name )
            .SetWidth( size.x )
            .SetHeight( size.y )
            .SetFormat( format )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess | rhi::TextureUsageFlagsBits::RenderTarget |
                rhi::TextureUsageFlagsBits::CopyDest ) );

        if ( !storage->mTexture ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The graphics card has no room for a texture of {} x {}.", size.x, size.y ) );
        }

        asset::TextureUploader uploads{ GetDevice() };
        uploads.Write( storage->mTexture, data.data(), data.size() );
        uploads.Submit();

        storage->mBarrierHistory = {
            .mStages = asset::kUploadedUsage.mStages,
            .mAccess = asset::kUploadedUsage.mAccess,
            .mLayout = asset::kUploadedUsage.mLayout,
            .mIsValid = true,
        };

        return eastl::make_shared<UserTexture>( UserTexture{
            .mName = eastl::string{ name },
            .mSize = size,
            .mFormat = format,
            .mStorage = eastl::move( storage ),
        } );
    }

    // [Parameters]

    auto UserShaderParameters::Clear() -> void {
        mValues.clear();
    }

    auto UserShaderParameters::Set( eastl::string_view name, Value value ) -> void {
        mValues.insert_or_assign( eastl::string{ name }, eastl::move( value ) );
    }

    auto UserShaderParameters::SetNumbers( eastl::string_view name, eastl::span<const f64> values ) -> void {
        Numbers numbers{};
        numbers.mCount = as<u32>( eastl::min<usize>( values.size(), numbers.mValues.size() ) );
        eastl::copy_n( values.begin(), numbers.mCount, numbers.mValues.begin() );
        Set( name, numbers );
    }

    auto UserShaderParameters::SetMatrix( eastl::string_view name, const float4x4 &value ) -> void {
        Set( name, value );
    }

    auto UserShaderParameters::SetBuffer( eastl::string_view name, eastl::shared_ptr<UserBuffer> value ) -> void {
        Set( name, eastl::move( value ) );
    }

    auto UserShaderParameters::SetTexture( eastl::string_view name, eastl::shared_ptr<UserTexture> value ) -> void {
        Set( name, eastl::move( value ) );
    }

    auto UserShaderParameters::SetTexture( eastl::string_view name, rhi::TextureHandle value ) -> void {
        Set( name, eastl::move( value ) );
    }

    auto UserShaderParameters::SetPassResource( eastl::string_view name, UserPassResource value ) -> void {
        Set( name, value );
    }

    static auto WriteNumber( const shaders::ShaderParameter &parameter, u32 component, f64 value, ubyte *target ) -> void {
        const auto write{ [&]( const auto number ) {
            std::memcpy( target + parameter.mOffset + component * sizeof( number ), &number, sizeof( number ) );
        } };

        switch ( parameter.mType ) {
            case shaders::ShaderValueType::eInt: write( static_cast<i32>( std::llround( value ) ) ); break;
            case shaders::ShaderValueType::eUint: write( static_cast<u32>( std::llround( eastl::max( value, 0.0 ) ) ) ); break;
            default: write( static_cast<f32>( value ) ); break;
        }
    }

    auto UserShaderParameters::Pack( const shaders::ShaderParameterLayout &layout, eastl::vector<ubyte> &bytes, eastl::vector<UserResourceUse> &uses ) const -> eastl::string {
        const auto first{ ( bytes.size() + kAlignment - 1 ) / kAlignment * kAlignment };
        const auto oldBytes{ bytes.size() };
        const auto oldUses{ uses.size() };
        auto *heap{ GetDevice().GetDescriptorHeap() };
        const bool usesSlots{ !heap };

        // At least something: an empty struct still has an address.
        bytes.resize( first + eastl::max<usize>( layout.mSize, kAlignment ) );
        auto *target{ bytes.data() + first };

        const auto fail{ [&]( const shaders::ShaderParameter &parameter, eastl::string_view reason ) {
            bytes.resize( oldBytes );
            uses.resize( oldUses );
            return string::Format( "'{}' ( {} ) {}", parameter.mName.c_str(), GetTypeName( parameter ).c_str(), reason );
        } };

        const auto writeIndex{ [&]( const shaders::ShaderParameter &parameter, u32 index ) {
            std::memcpy( target + parameter.mOffset, &index, sizeof( index ) );
        } };

        // Its slot is chosen when the view draws.
        const auto addSlotUse{ [&]( const shaders::ShaderParameter &parameter, UserResourceUse use ) {
            use.mOffset = parameter.mOffset;
            writeIndex( parameter, kNoUserResource );
            uses.push_back( eastl::move( use ) );
        } };

        for ( const auto &parameter: layout.mParameters ) {
            const auto found{ mValues.find( parameter.mName ) };
            const auto *value{ found != mValues.end() ? &found->second : nullptr };

            if ( !parameter.IsResource() ) {
                if ( parameter.mType == shaders::ShaderValueType::eMatrix ) {
                    const auto *matrix{ value ? eastl::get_if<float4x4>( value ) : nullptr };

                    if ( value && !matrix ) {
                        return fail( parameter, "was set to something else" );
                    }

                    const auto contents{ matrix ? *matrix : float4x4{ 1.0f } };
                    std::memcpy( target + parameter.mOffset, &contents, sizeof( contents ) );
                    continue;
                }

                const auto *numbers{ value ? eastl::get_if<Numbers>( value ) : nullptr };

                if ( value && !numbers ) {
                    return fail( parameter, "was set to something else" );
                }

                // A color for a float3 loses its alpha; fewer numbers than the shader wants are a mistake.
                if ( numbers && numbers->mCount < parameter.mComponents ) {
                    return fail( parameter, string::Format( "was set with only {} numbers", numbers->mCount ) );
                }

                for ( u32 component{}; component < parameter.mComponents; ++component ) {
                    WriteNumber( parameter, component, numbers ? numbers->mValues[component] : parameter.mDefault[as<glm::length_t>( component )], target );
                }

                continue;
            }

            if ( usesSlots && ( parameter.IsWritten() || parameter.mType == shaders::ShaderValueType::eScene ) ) {
                return fail( parameter, "needs Vulkan or Direct3D 12" );
            }

            if ( const auto *resource{ value ? eastl::get_if<UserPassResource>( value ) : nullptr } ) {
                writeIndex( parameter, kNoUserResource );
                uses.push_back( UserResourceUse{
                    .mPassResource = *resource,
                    .mOffset = parameter.mOffset,
                    .mWrites = parameter.IsWritten(),
                } );
                continue;
            }

            if ( parameter.IsBuffer() ) {
                const auto *held{ value ? eastl::get_if<eastl::shared_ptr<UserBuffer>>( value ) : nullptr };

                if ( !held || !*held ) {
                    return fail( parameter, value ? "was set to something else" : "was never set" );
                }

                const auto &buffer{ *held };

                if ( buffer->mStride != parameter.mStride ) {
                    return fail( parameter, string::Format( "has elements of {} bytes, but the buffer '{}' has {}", parameter.mStride, buffer->mName.c_str(), buffer->mStride ) );
                }

                if ( usesSlots ) {
                    addSlotUse( parameter, { .mBuffer = buffer } );
                    continue;
                }

                auto native{ buffer->mStorage->mBuffer };
                writeIndex( parameter, parameter.IsWritten() ? heap->GetStorageIndex( *native ) : heap->GetIndex( *native ) );
                uses.push_back( UserResourceUse{
                    .mBuffer = buffer,
                    .mWrites = parameter.IsWritten(),
                } );
                continue;
            }

            // A texture nobody set is one the shader can ask about ( IsSet ); one it writes has to exist.
            const auto *own{ value ? eastl::get_if<eastl::shared_ptr<UserTexture>>( value ) : nullptr };
            const auto *image{ value ? eastl::get_if<rhi::TextureHandle>( value ) : nullptr };

            if ( value && ( !parameter.IsTexture() || ( !own && !image ) ) ) {
                return fail( parameter, "was set to something else" );
            }

            if ( own && *own ) {
                auto native{ ( *own )->mStorage->mTexture };
                writeIndex( parameter, parameter.IsWritten() ? heap->GetStorageIndex( *native ) : heap->GetIndex( *native ) );
                uses.push_back( UserResourceUse{
                    .mTexture = *own,
                    .mWrites = parameter.IsWritten(),
                } );
                continue;
            }

            if ( parameter.IsWritten() ) {
                return fail( parameter, image ? "is written, and an image of the project can only be read" : "was never set" );
            }

            auto native{ image ? *image : rhi::TextureHandle{} };

            if ( usesSlots && native ) {
                addSlotUse( parameter, { .mImage = eastl::move( native ) } );
                continue;
            }

            writeIndex( parameter, native ? heap->GetIndex( *native ) : kNoUserResource );
        }

        return {};
    }

    auto DescribeParameters( const shaders::ShaderParameterLayout &layout ) -> eastl::string {
        if ( layout.mParameters.empty() ) {
            return "It has no parameters.";
        }

        eastl::string names{ "Its parameters are " };

        for ( usize index{}; index < layout.mParameters.size(); ++index ) {
            names += index == 0 ? "" : ", ";
            names += layout.mParameters[index].mName;
        }

        return names + ".";
    }
}// namespace mikoto::renderer
