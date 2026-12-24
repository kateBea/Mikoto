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
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Rhi/Buffer.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/Rhi/Reflection.hh>
#include <Renderer/Rhi/Texture.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer::rhi {

    using namespace mikoto::core;

    // By shader type.
    static constexpr eastl::array<ShaderFlags, static_cast<usize>( ShaderType::eCount )> kStageFlags{
        ShaderFlagsBits::Vertex, ShaderFlagsBits::Pixel, ShaderFlagsBits::Compute, ShaderFlagsBits::Geometry, ShaderFlagsBits::Hull,
        ShaderFlagsBits::Domain, ShaderFlagsBits::RayGeneration, ShaderFlagsBits::Intersection, ShaderFlagsBits::AnyHit,
        ShaderFlagsBits::ClosestHit, ShaderFlagsBits::Miss, ShaderFlagsBits::Task, ShaderFlagsBits::Mesh
    };

    // HLSL numbers each of these by itself: t0, u0, b0 and s0 are four resources.
    enum class RegisterClass : u8 {
        eShaderResource,
        eUnorderedAccess,
        eConstantBuffer,
        eSampler
    };

    static auto GetRegisterClass( const ResourceType type ) -> RegisterClass {
        switch ( type ) {
            case ResourceType::eTexture_UAV:
            case ResourceType::eTypedBuffer_UAV:
            case ResourceType::eStructuredBuffer_UAV:
            case ResourceType::eRawBuffer_UAV:
                return RegisterClass::eUnorderedAccess;
            case ResourceType::eConstantBuffer:
                return RegisterClass::eConstantBuffer;
            case ResourceType::eSampler:
                return RegisterClass::eSampler;
            default:
                return RegisterClass::eShaderResource;
        }
    }

    static auto IsStorageBuffer( const ResourceType type ) -> bool {
        return type == ResourceType::eStructuredBuffer_SRV || type == ResourceType::eStructuredBuffer_UAV ||
               type == ResourceType::eRawBuffer_SRV || type == ResourceType::eRawBuffer_UAV;
    }

    // A semantic with its number, as HLSL writes it; the first may go without.
    static auto IsNamed( const ShaderVertexInput &input, const eastl::string_view name ) -> bool {
        const auto numbered{ string::Format( "{}{}", input.mName, input.mSemanticIndex ) };
        const eastl::string wanted{ name };
        return wanted.comparei( numbered.c_str() ) == 0 || ( input.mSemanticIndex == 0 && wanted.comparei( input.mName.c_str() ) == 0 );
    }

    auto ShaderInterface::FindBinding( const eastl::string_view name ) const -> const ShaderBinding * {
        const auto found{ eastl::find_if( mBindings.begin(), mBindings.end(), [name]( const ShaderBinding &binding ) {
            return name == eastl::string_view{ binding.mName };
        } ) };

        return found == mBindings.end() ? nullptr : found;
    }

    // ---------------------------------------------------------------- Several shaders together

    /** Builds the layouts step by step from the shaders' interfaces. */
    class LayoutReflector final {
    public:
        explicit LayoutReflector( IGpuDevice &device, const ReflectionOptions &options );

        auto Add( const ShaderModuleHandle &shader ) -> void;
        MKT_NODISCARD auto Finish() -> ReflectedLayouts;

    private:
        // [Internal usage]
        auto AddBinding( const ShaderBinding &binding, ShaderFlags stage ) -> void;
        auto AddPushConstants( eastl::span<const ShaderField> fields, u32 size ) -> void;

        auto MakeBindingLayouts() -> void;
        auto MakePipelineLayout() -> void;
        auto MakeInputLayout() -> void;

        auto CheckPushConstantsRegister() const -> void;

        MKT_NODISCARD auto MakeBindingLayout( u32 set ) const -> BindingLayoutHandle;
        MKT_NODISCARD auto GetVertexStreams() const -> eastl::vector<VertexStream>;

    private:
        const ReflectionOptions &mOptions;
        bool mUsesRegisters{};
        ShaderFlags mStages{};
        ShaderModuleHandle mVertexShader{};
        // On D3D12, where they are a constant buffer; it lives in the shader's interface.
        const ShaderBinding *mPushConstantsBinding{};
        ReflectedLayouts mResult{};
    };

    LayoutReflector::LayoutReflector( IGpuDevice &device, const ReflectionOptions &options )
        : mOptions{ options },
          mUsesRegisters{ device.IsGraphicsApi( GraphicsAPI::eD3D12 ) } {
        mResult.mDevice = &device;
    }

    auto LayoutReflector::Add( const ShaderModuleHandle &shader ) -> void {
        const auto &shaderInterface{ shader->GetInterface() };
        const auto stage{ kStageFlags[static_cast<usize>( shader->GetType() )] };
        mStages |= stage;

        for ( const auto &binding: shaderInterface.mBindings ) {
            if ( mUsesRegisters && binding.mType == ResourceType::eConstantBuffer && mOptions.mPushConstants == eastl::string_view{ binding.mName } ) {
                AddPushConstants( binding.mFields, binding.mSize );
                mPushConstantsBinding = &binding;
            }
            else {
                AddBinding( binding, stage );
            }
        }

        AddPushConstants( shaderInterface.mPushConstants, shaderInterface.mPushConstantsSize );

        if ( shader->GetType() == ShaderType::eVertex ) {
            mVertexShader = shader;
            mResult.mInterface.mVertexInputs = shaderInterface.mVertexInputs;
        }

        if ( shaderInterface.mThreadGroupSize != uint3{} ) {
            mResult.mInterface.mThreadGroupSize = shaderInterface.mThreadGroupSize;
        }
    }

    auto LayoutReflector::AddBinding( const ShaderBinding &binding, const ShaderFlags stage ) -> void {
        auto &bindings{ mResult.mInterface.mBindings };
        const auto same{ eastl::find_if( bindings.begin(), bindings.end(), [&]( const ShaderBinding &known ) {
            return known.mSet == binding.mSet && known.mBinding == binding.mBinding &&
                   ( !mUsesRegisters || GetRegisterClass( known.mType ) == GetRegisterClass( binding.mType ) );
        } ) };

        if ( same == bindings.end() ) {
            bindings.push_back( binding );
            bindings.back().mStages = stage;
            return;
        }

        // One stage may only read a buffer that another writes.
        const auto matches{ same->mType == binding.mType || ( IsStorageBuffer( same->mType ) && IsStorageBuffer( binding.mType ) ) };

        if ( !matches || same->mCount != binding.mCount ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The shaders use set {}, binding {} for two things: '{}' and '{}'.", binding.mSet, binding.mBinding, same->mName, binding.mName ) );
        }

        if ( GetRegisterClass( binding.mType ) == RegisterClass::eUnorderedAccess ) {
            same->mType = binding.mType;
        }

        same->mStages |= stage;
    }

    auto LayoutReflector::AddPushConstants( const eastl::span<const ShaderField> fields, const u32 size ) -> void {
        auto &shaderInterface{ mResult.mInterface };

        // The stages may each name a part of them.
        if ( size > shaderInterface.mPushConstantsSize ) {
            shaderInterface.mPushConstantsSize = size;
            shaderInterface.mPushConstants.assign( fields.begin(), fields.end() );
        }
    }

    auto LayoutReflector::Finish() -> ReflectedLayouts {
        auto &bindings{ mResult.mInterface.mBindings };
        eastl::sort( bindings.begin(), bindings.end(), []( const ShaderBinding &left, const ShaderBinding &right ) {
            const auto order{ []( const ShaderBinding &binding ) {
                return eastl::array{ binding.mSet, binding.mBinding, static_cast<u32>( GetRegisterClass( binding.mType ) ) };
            } };
            return order( left ) < order( right );
        } );

        MakeBindingLayouts();
        MakePipelineLayout();
        MakeInputLayout();
        return eastl::move( mResult );
    }

    // ---------------------------------------------------------------- The layouts

    auto LayoutReflector::MakeBindingLayouts() -> void {
        eastl::vector<u32> sets{};

        for ( const auto &binding: mResult.mInterface.mBindings ) {
            if ( sets.empty() || sets.back() != binding.mSet ) {
                sets.push_back( binding.mSet );
            }
        }

        for ( const auto set: sets ) {
            mResult.mBindingLayouts.push_back( MakeBindingLayout( set ) );
        }
    }

    auto LayoutReflector::MakeBindingLayout( const u32 set ) const -> BindingLayoutHandle {
        BindingLayoutDescription plain{ .mRegisterSpace = set, .mStageVisibility = mStages };
        DescriptorTableLayoutDescription table{ .mRegisterSpace = set, .mStageVisibility = mStages };
        auto needsTable{ false };

        for ( const auto &binding: mResult.mInterface.mBindings ) {
            if ( binding.mSet != set ) {
                continue;
            }

            // Registers of different kinds share numbers, so there a slot is only the place in the list.
            const auto slot{ mUsesRegisters ? static_cast<u32>( plain.mBindings.size() ) : binding.mBinding };
            plain.mBindings.push_back( {
                .mSlot = slot,
                .mRegister = mUsesRegisters ? binding.mBinding : BindingLayoutItem::kNextRegister,
                .mType = binding.mType,
            } );
            table.mSlots.push_back( {
                .mSlot = slot,
                .mMaxCapacity = binding.mCount == 0 ? mOptions.mUnsizedArrayCapacity : binding.mCount,
                .mResourceType = binding.mType,
            } );

            if ( binding.mCount != 1 || binding.mType == ResourceType::eRayTracingAccelStruct ) {
                needsTable = true;

                if ( mUsesRegisters ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' is an array or a ray-tracing scene. On D3D12, take it from ResourceDescriptorHeap instead.", binding.mName ) );
                }
            }
        }

        // One of these makes the whole set a descriptor table, which is filled index by index.
        return needsTable ? mResult.mDevice->CreateDescriptorTableLayout( table ) : mResult.mDevice->CreateBindingLayout( plain );
    }

    auto LayoutReflector::CheckPushConstantsRegister() const -> void {
        if ( !mPushConstantsBinding ) {
            return;
        }

        // The pipeline layout puts them there.
        u32 expected{};

        for ( const auto &binding: mResult.mInterface.mBindings ) {
            if ( binding.mSet == 0 && binding.mType == ResourceType::eConstantBuffer ) {
                expected = eastl::max( expected, binding.mBinding + 1 );
            }
        }

        if ( mPushConstantsBinding->mSet != 0 || mPushConstantsBinding->mBinding != expected ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The push constants '{}' have to be in register( b{}, space0 ).", mPushConstantsBinding->mName, expected ) );
        }
    }

    auto LayoutReflector::MakePipelineLayout() -> void {
        const auto &shaderInterface{ mResult.mInterface };

        if ( shaderInterface.mPushConstantsSize > kMaxPushConstantSize ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The push constants take {} bytes; {} is the most.", shaderInterface.mPushConstantsSize, kMaxPushConstantSize ) );
        }

        CheckPushConstantsRegister();

        PipelineLayoutCreateDescription description{};
        description.SetPushConstantSize( shaderInterface.mPushConstantsSize );

        for ( const auto &layout: mResult.mBindingLayouts ) {
            description.AddBindingLayout( layout );
        }

        mResult.mPipelineLayout = mResult.mDevice->CreatePipelineLayout( description );
    }

    auto LayoutReflector::GetVertexStreams() const -> eastl::vector<VertexStream> {
        if ( !mOptions.mVertexStreams.empty() ) {
            return mOptions.mVertexStreams;
        }

        return { VertexStream{} };
    }

    auto LayoutReflector::MakeInputLayout() -> void {
        const auto &inputs{ mResult.mInterface.mVertexInputs };

        if ( inputs.empty() ) {
            return;
        }

        const auto streams{ GetVertexStreams() };
        const auto single{ mOptions.mVertexStreams.empty() };
        InputLayoutCreateDescription description{};
        description.SetShader( mVertexShader );
        eastl::vector<u32> strides( streams.size() );

        for ( const auto &input: inputs ) {
            const auto stream{ single ? streams.begin() : eastl::find_if( streams.begin(), streams.end(), [&input]( const VertexStream &candidate ) {
                return eastl::any_of( candidate.mInputs.begin(), candidate.mInputs.end(), [&input]( const eastl::string_view name ) {
                    return IsNamed( input, name );
                } );
            } ) };

            if ( stream == streams.end() ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "No vertex stream holds the shader's input '{}'.", input.mName ) );
            }

            if ( input.mFormat == Format::eUnknown ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "The vertex input '{}' has a type no vertex format matches.", input.mName ) );
            }

            description.PushAttribute( {
                .mName = input.mName,
                .mSemanticIndex = input.mSemanticIndex,
                .mLocation = input.mLocation,
                .mBinding = static_cast<u32>( stream - streams.begin() ),
                .mFormat = input.mFormat,
            } );
        }

        // Within a stream the inputs lie in the order the stream names them.
        for ( usize index{}; index < streams.size(); ++index ) {
            const auto place{ [&]( VertexAttributeDescription &attribute ) {
                attribute.mOffset = strides[index];
                strides[index] += GetFormatInfo( attribute.mFormat ).mBytesPerBlock;
            } };

            if ( single ) {
                eastl::for_each( description.mVertexAttributeDescriptions.begin(), description.mVertexAttributeDescriptions.end(), place );
            }

            for ( const auto name: streams[index].mInputs ) {
                const auto input{ eastl::find_if( inputs.begin(), inputs.end(), [name]( const ShaderVertexInput &candidate ) {
                    return IsNamed( candidate, name );
                } ) };

                if ( input == inputs.end() ) {
                    MKT_THROW_RUNTIME_ERROR( string::Format( "The vertex shader has no input '{}'.", eastl::string{ name } ) );
                }

                place( description.mVertexAttributeDescriptions[static_cast<usize>( input - inputs.begin() )] );
            }

            description.PushBinding( { .mBinding = static_cast<u32>( index ), .mStride = strides[index], .mRate = streams[index].mRate } );
        }

        mResult.mInputLayout = mResult.mDevice->CreateInputLayout( description );
    }

    // ---------------------------------------------------------------- Tables

    template<typename Object>
    static auto CastResource( const ShaderBinding &binding, const NamedResource &named, const cstr expected ) -> Object * {
        auto *object{ dynamic_cast<Object *>( named.mResource ) };

        if ( !object ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' is a {} in the shader.", binding.mName, expected ) );
        }

        return object;
    }

    static auto MakeTableItem( const ShaderBinding &binding, const u32 slot, const NamedResource &named ) -> BindingTableItem {
        const auto buffer{ [&] {
            return CastResource<IBuffer>( binding, named, "buffer" );
        } };

        switch ( binding.mType ) {
            case ResourceType::eTexture_SRV:
                return BindingTableItem::TextureSRV( slot, CastResource<ITexture>( binding, named, "texture" ) );
            case ResourceType::eTexture_UAV:
                return BindingTableItem::TextureUAV( slot, CastResource<ITexture>( binding, named, "storage texture" ) );
            case ResourceType::eSampler:
                return BindingTableItem::Sampler( slot, CastResource<ISampler>( binding, named, "sampler" ) );
            case ResourceType::eTypedBuffer_SRV:
                return BindingTableItem::TypedBufferSRV( slot, buffer() );
            case ResourceType::eTypedBuffer_UAV:
                return BindingTableItem::TypedBufferUAV( slot, buffer() );
            case ResourceType::eConstantBuffer:
                return BindingTableItem::ConstantBuffer( slot, buffer() );
            case ResourceType::eStructuredBuffer_SRV:
                return BindingTableItem::StructuredSRV( slot, buffer() );
            case ResourceType::eStructuredBuffer_UAV:
                return BindingTableItem::StructuredUAV( slot, buffer() );
            case ResourceType::eRawBuffer_SRV:
                return BindingTableItem::RawBufferSRV( slot, buffer() );
            case ResourceType::eRawBuffer_UAV:
                return BindingTableItem::RawBufferUAV( slot, buffer() );
            default:
                MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' is a kind of resource a table can't hold.", binding.mName ) );
        }
    }

    auto ReflectedLayouts::FindBindingLayout( const u32 set ) const -> BindingLayoutHandle {
        const auto found{ eastl::find_if( mBindingLayouts.begin(), mBindingLayouts.end(), [set]( const BindingLayoutHandle &layout ) {
            return layout->GetRegisterSpace() == set;
        } ) };

        return found == mBindingLayouts.end() ? BindingLayoutHandle::CreateEmpty() : *found;
    }

    auto ReflectedLayouts::CreateTable( const u32 set, const std::initializer_list<NamedResource> resources ) const -> BindingTableHandle {
        const auto layout{ FindBindingLayout( set ) };

        if ( layout.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The shaders use nothing in set {}.", set ) );
        }

        if ( layout->IsBindless() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Set {} holds an array or a ray-tracing scene: make a descriptor table for it and write its indices.", set ) );
        }

        for ( const auto &named: resources ) {
            if ( const auto *binding{ mInterface.FindBinding( named.mName ) }; !binding || binding->mSet != set ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "The shaders have no '{}' in set {}.", eastl::string{ named.mName }, set ) );
            }
        }

        const auto usesRegisters{ mDevice->IsGraphicsApi( GraphicsAPI::eD3D12 ) };
        BindingTableDescription description{};

        for ( const auto &binding: mInterface.mBindings ) {
            if ( binding.mSet != set ) {
                continue;
            }

            const auto *named{ eastl::find_if( resources.begin(), resources.end(), [&binding]( const NamedResource &candidate ) {
                return candidate.mName == eastl::string_view{ binding.mName };
            } ) };

            if ( named == resources.end() ) {
                MKT_THROW_RUNTIME_ERROR( string::Format( "'{}' of set {} got no resource.", binding.mName, set ) );
            }

            const auto slot{ usesRegisters ? static_cast<u32>( description.mBindings.size() ) : binding.mBinding };
            description.AddItem( MakeTableItem( binding, slot, *named ) );
        }

        return mDevice->CreateBindingTable( description, layout );
    }

    auto ReflectLayouts( IGpuDevice &device, const eastl::span<const ShaderModuleHandle> shaders, const ReflectionOptions &options ) -> ReflectedLayouts {
        LayoutReflector reflector{ device, options };

        for ( const auto &shader: shaders ) {
            reflector.Add( shader );
        }

        return reflector.Finish();
    }

    auto ReflectLayouts( IGpuDevice &device, const std::initializer_list<ShaderModuleHandle> shaders, const ReflectionOptions &options ) -> ReflectedLayouts {
        return ReflectLayouts( device, eastl::span<const ShaderModuleHandle>{ shaders.begin(), shaders.size() }, options );
    }
}// namespace mikoto::renderer::rhi
