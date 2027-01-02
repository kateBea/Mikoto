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

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/hash_map.h>

#include <Assets/TextureUploader.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <FrameGraph/FGResources.hh>
#include <FrameGraph/ShaderLibrary.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Surfaces/UserShaderWorld.hh>

#include <Logging/Logger.hh>

#include <Rhi/CommandList.hh>
#include <Rhi/CommandQueue.hh>
#include <Rhi/DescriptorHeap.hh>
#include <Rhi/GpuDevice.hh>
#include <Rhi/Utility.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // A shader
    // =================================================

    static constexpr cstr kEffectVertexShader{ "UserScreenEffect_Vert.slang" };
    static constexpr cstr kEffectPixelShader{ "UserScreenEffect_Frag.slang" };

    // How often the files are looked at, in seconds.
    static constexpr f64 kCheckInterval{ 0.5 };

    static auto GetSeconds() -> f64 {
        return std::chrono::duration<f64>( std::chrono::steady_clock::now().time_since_epoch() ).count();
    }

    // The newest save among the files. A file that is gone counts as unchanged.
    static auto GetLastSave( const eastl::vector<eastl::string> &files ) -> i64 {
        i64 newest{};

        for ( const auto &file: files ) {
            std::error_code error{};
            const auto time{ std::filesystem::last_write_time( file.c_str(), error ) };

            if ( !error ) {
                newest = eastl::max( newest, static_cast<i64>( time.time_since_epoch().count() ) );
            }
        }

        return newest;
    }

    // Slang repeats warnings about the engine's own files with every error. Only errors, and what belongs to them, are
    // for the person who wrote the shader.
    static auto KeepErrors( eastl::string_view text ) -> eastl::string {
        eastl::string errors{};
        bool keeps{ true };

        while ( !text.empty() ) {
            const auto end{ text.find( '\n' ) };
            const auto line{ text.substr( 0, end ) };
            text = end == eastl::string_view::npos ? eastl::string_view{} : text.substr( end + 1 );

            // "Shader '...': warning[E39001]: ..." opens the first block.
            const auto warning{ line.find( "warning[" ) };
            const auto error{ eastl::min( line.find( "error[" ), line.find( "error:" ) ) };

            if ( error != eastl::string_view::npos ) {
                keeps = true;
            }
            else if ( warning != eastl::string_view::npos ) {
                keeps = false;
            }

            if ( keeps && !line.empty() ) {
                errors.append( line.data(), line.size() );
                errors += '\n';
            }
        }

        return errors;
    }

    static auto GetBlendState( UserBlend blend ) -> rhi::BlendState {
        // The compatibility renderer's picture counts in its alpha what covers the background.
        const bool covers{ blend == UserBlend::eAlpha && !HasUserTables() };

        return rhi::BlendState{
            .mSrcColorFactor = rhi::BlendFactor::eSrcAlpha,
            .mDstColorFactor = blend == UserBlend::eAdditive ? rhi::BlendFactor::eOne : rhi::BlendFactor::eOneMinusSrcAlpha,
            .mColorOperation = rhi::BlendOperation::eAdd,
            .mSrcAlphaFactor = covers ? rhi::BlendFactor::eOne : rhi::BlendFactor::eZero,
            .mDstAlphaFactor = covers ? rhi::BlendFactor::eOneMinusSrcAlpha : rhi::BlendFactor::eOne,
            .mAlphaOperation = rhi::BlendOperation::eAdd,
        };
    }

    static auto GetEffectStage( const eastl::string &file, const eastl::string &effect ) -> ShaderStageRequest {
        return {
            .mUri = kEffectPixelShader,
            .mStage = rhi::ShaderType::ePixel,
            .mMacros = {
                { .mName = eastl::string{ kUserFileMacro }, .mValue = string::Format( "\"{}\"", file.c_str() ) },
                { .mName = "MKT_USER_EFFECT", .mValue = effect },
            },
        };
    }

    auto GetUserDrawStages( const filesystem::Path &path, const shaders::ShaderReflection &reflection ) -> eastl::vector<ShaderStageRequest> {
        eastl::vector<ShaderStageRequest> stages{};
        const eastl::string file{ path.GetAbsolute() };

        for ( const auto &entry: reflection.mEntryPoints ) {
            if ( entry.mStage == shaders::ShaderEntryStage::eVertex || entry.mStage == shaders::ShaderEntryStage::ePixel ) {
                stages.push_back( {
                    .mUri = file,
                    .mStage = entry.mStage == shaders::ShaderEntryStage::eVertex ? rhi::ShaderType::eVertex : rhi::ShaderType::ePixel,
                    .mEntryPoint = entry.mName,
                } );
            }
        }

        for ( const auto &effect: reflection.mEffects ) {
            stages.push_back( GetEffectStage( file, effect.mStruct ) );
        }

        return stages;
    }

    auto GetUserSlotBindings() -> eastl::span<const rhi::BindingLayoutItem> {
        static const auto bindings{ [] {
            eastl::vector<rhi::BindingLayoutItem> items{
                rhi::BindingLayoutItem::ConstantBuffer( kUserCallSlot ),
                rhi::BindingLayoutItem::Sampler( kUserSamplerSlot ),
                rhi::BindingLayoutItem::TextureSRV( kUserWordSlot ),
            };

            for ( u32 texture{}; texture < kUserTextureSlots; ++texture ) {
                items.push_back( rhi::BindingLayoutItem::TextureSRV( kUserFirstTextureSlot + texture ) );
            }

            return items;
        }() };

        return bindings;
    }

    static auto GetPipelineLayout( rhi::IGpuDevice &device ) -> rhi::PipelineLayoutHandle {
        if ( HasUserTables() ) {
            return device.GetDescriptorHeap()->GetPipelineLayout();
        }

        auto bindings{ rhi::BindingLayoutDescription{}
            .SetRegisterSpace( 0 )
            .SetShaderVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel ) };

        for ( const auto &item: GetUserSlotBindings() ) {
            bindings.AddItem( item );
        }

        return device.CreatePipelineLayout( rhi::PipelineLayoutCreateDescription{}
            .SetPushConstantSize( 0 )
            .AddBindingLayout( device.CreateBindingLayout( bindings ) ) );
    }

    static auto CreateDrawPipeline( const rhi::ShaderModuleHandle &vertex, const rhi::ShaderModuleHandle &pixel, const UserDrawState &state ) -> rhi::PipelineHandle {
        auto &device{ *RenderSystem::Get().GetGpuDevice() };
        auto description{ rhi::GraphicsPipelineDescription{}
            .SetPipelineLayout( GetPipelineLayout( device ) )
            .SetTopology( state.mTopology )
            .SetCullMode( state.mTwoSided ? rhi::CullMode::eNone : rhi::CullMode::eCullBack )
            .SetDepthTest( state.mHasDepth && state.mDepthTest )
            .SetDepthWrite( state.mHasDepth && state.mDepthWrite )
            .SetDepthFormat( state.mHasDepth ? rhi::Format::eD32 : rhi::Format::eUnknown )
            .AddColorFormat( state.mColorFormat )
            .AddShader( vertex )
            .AddShader( pixel ) };

        if ( state.mBlend == UserBlend::eOpaque ) {
            description.SetBlendEnable( false );
        }
        else {
            description.SetAlphaBlendState( GetBlendState( state.mBlend ) );
        }

        return device.CreatePipeline( description );
    }

    static constexpr auto GetFullScreenState( rhi::Format format ) -> UserDrawState {
        return UserDrawState{
            .mHasDepth = false,
            .mDepthTest = false,
            .mDepthWrite = false,
            .mColorFormat = format,
        };
    }

    // One text of the file, compiled.
    struct UserShader::Version {
        struct Draw {
            UserDrawState mState{};
            eastl::string mEffect{};// of an effect's pipeline
            std::shared_future<rhi::PipelineHandle> mPipeline{};
            bool mReported{};
        };

        shaders::ShaderReflection mReflection{};
        eastl::string mError{};

        eastl::hash_map<eastl::string, rhi::PipelineHandle> mCompute{};
        eastl::hash_map<eastl::string, rhi::ShaderModuleHandle> mEffects{};
        rhi::ShaderModuleHandle mVertex{};
        rhi::ShaderModuleHandle mPixel{};
        rhi::ShaderModuleHandle mEffectVertex{};

        eastl::vector<Draw> mDraws{};

        // Starts the driver's work on the first request.
        auto GetPipeline( const rhi::ShaderModuleHandle &vertex, const rhi::ShaderModuleHandle &pixel, const UserDrawState &state, eastl::string_view effect ) -> rhi::PipelineHandle {
            if ( !vertex || !pixel ) {
                return {};
            }

            auto found{ eastl::find_if( mDraws.begin(), mDraws.end(), [&]( const Draw &draw ) {
                return draw.mState == state && draw.mEffect == effect;
            } ) };

            if ( found == mDraws.end() ) {
                mDraws.push_back( Draw{
                    .mState = state,
                    .mEffect = eastl::string{ effect },
                    .mPipeline = std::async( std::launch::async, [vertex, pixel, state] {
                        return CreateDrawPipeline( vertex, pixel, state );
                    } ).share(),
                } );

                return {};
            }

            if ( found->mPipeline.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
                return {};
            }

            try {
                return found->mPipeline.get();
            } catch ( const std::exception &error ) {
                if ( !found->mReported ) {
                    found->mReported = true;
                    MKT_CORE_LOGGER_ERROR( "The driver refused a shader of the project: {}", error.what() );
                }

                return {};
            }
        }
    };

    UserShader::UserShader( const filesystem::Path &path )
        : mPath{ path },
          mFiles{ eastl::string{ path.GetAbsolute() } } {
        Rebuild();
    }

    UserShader::~UserShader() = default;

    // On a worker: reads the declarations, then compiles every entry point, so that a mistake shows when the file is saved
    // and not when something first uses it.
    auto UserShader::Build( const filesystem::Path &path ) -> eastl::shared_ptr<Version> {
        MKT_BEGIN_PROFILER_NAMED();

        auto version{ eastl::make_shared<Version>() };
        auto &library{ *RenderSystem::Get().GetShaderLibrary() };
        auto &device{ *RenderSystem::Get().GetGpuDevice() };
        const eastl::string file{ path.GetAbsolute() };

        try {
            version->mReflection = library.Reflect( path );

            for ( const auto &entry: version->mReflection.mEntryPoints ) {
                switch ( entry.mStage ) {
                    case shaders::ShaderEntryStage::eCompute: {
                        if ( !HasUserTables() ) {
                            break;
                        }

                        version->mCompute[entry.mName] = device.CreatePipeline( rhi::ComputePipelineDescription{}
                            .SetPipelineLayout( device.GetDescriptorHeap()->GetPipelineLayout() )
                            .SetComputeStage( library.LoadShader( file, rhi::ShaderType::eCompute, entry.mName ) ) );
                        break;
                    }
                    case shaders::ShaderEntryStage::eVertex: {
                        version->mVertex = library.LoadShader( file, rhi::ShaderType::eVertex, entry.mName );
                        break;
                    }
                    case shaders::ShaderEntryStage::ePixel: {
                        version->mPixel = library.LoadShader( file, rhi::ShaderType::ePixel, entry.mName );
                        break;
                    }
                    case shaders::ShaderEntryStage::eOther: {
                        break;
                    }
                }
            }

            for ( const auto &effect: version->mReflection.mEffects ) {
                const auto stage{ GetEffectStage( file, effect.mStruct ) };
                version->mEffects[effect.mStruct] = library.LoadShader( stage.mUri, stage.mStage, stage.mEntryPoint, stage.mMacros );
            }

            if ( !version->mEffects.empty() ) {
                version->mEffectVertex = library.LoadShader( kEffectVertexShader, rhi::ShaderType::eVertex );
            }
        } catch ( const std::exception &error ) {
            version->mError = KeepErrors( error.what() );
        }

        return version;
    }

    auto UserShader::Rebuild() -> void {
        if ( mBuild.valid() ) {
            mChangedWhileBuilding = true;
            return;
        }

        mSaved = GetLastSave( mFiles );
        RenderSystem::Get().GetShaderLibrary()->Forget( mPath );
        mBuild = std::async( std::launch::async, &UserShader::Build, mPath );
    }

    auto UserShader::Update() -> void {
        if ( !mBuild.valid() || mBuild.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready ) {
            return;
        }

        auto version{ mBuild.get() };
        mError = version->mError;

        // With an error in it the text names no files: those of the last good one are still the ones to watch.
        if ( !version->mReflection.mDependencies.empty() ) {
            mFiles = version->mReflection.mDependencies;
            mSaved = eastl::max( mSaved, GetLastSave( mFiles ) );
        }

        if ( mError.empty() ) {
            mVersion = eastl::move( version );
            ++mRevision;
        }
        else {
            MKT_CORE_LOGGER_ERROR( "{}", mError.c_str() );
        }

        if ( mChangedWhileBuilding ) {
            mChangedWhileBuilding = false;
            Rebuild();
        }
    }

    auto UserShader::Wait() -> void {
        if ( !mVersion && mBuild.valid() ) {
            MKT_BEGIN_PROFILER_NAMED();
            mBuild.wait();
            Update();
        }
    }

    auto UserShader::RebuildWhenChanged() -> void {
        if ( GetLastSave( mFiles ) > mSaved ) {
            Rebuild();
        }
    }

    auto UserShader::GetState() const -> UserShaderState {
        if ( !mError.empty() ) {
            return UserShaderState::eFailed;
        }

        return mVersion ? UserShaderState::eReady : UserShaderState::eCompiling;
    }

    auto UserShader::IsPreparing() const -> bool {
        return mVersion && eastl::any_of( mVersion->mDraws.begin(), mVersion->mDraws.end(), []( const Version::Draw &draw ) {
            return draw.mPipeline.wait_for( std::chrono::seconds{ 0 } ) != std::future_status::ready;
        } );
    }

    auto UserShader::GetReflection() const -> const shaders::ShaderReflection & {
        static const shaders::ShaderReflection kEmpty{};
        return mVersion ? mVersion->mReflection : kEmpty;
    }

    auto UserShader::GetComputePipeline( eastl::string_view entryPoint ) -> rhi::PipelineHandle {
        if ( !mVersion ) {
            return {};
        }

        const auto found{ mVersion->mCompute.find( eastl::string{ entryPoint } ) };
        return found != mVersion->mCompute.end() ? found->second : rhi::PipelineHandle{};
    }

    auto UserShader::GetDrawPipeline( const UserDrawState &state ) -> rhi::PipelineHandle {
        return mVersion ? mVersion->GetPipeline( mVersion->mVertex, mVersion->mPixel, state, {} ) : rhi::PipelineHandle{};
    }

    auto UserShader::GetEffectPipeline( eastl::string_view effect, rhi::Format format ) -> rhi::PipelineHandle {
        if ( !mVersion ) {
            return {};
        }

        const auto found{ mVersion->mEffects.find( eastl::string{ effect } ) };

        return found != mVersion->mEffects.end() ? mVersion->GetPipeline( mVersion->mEffectVertex, found->second, GetFullScreenState( format ), effect ) : rhi::PipelineHandle{};
    }

    // [Library]

    auto UserShaderLibrary::Load( const filesystem::Path &path ) -> UserShaderHandle {
        const auto found{ eastl::find_if( mShaders.begin(), mShaders.end(), [&]( const UserShaderHandle &shader ) {
            return shader->GetPath() == path;
        } ) };

        if ( found != mShaders.end() ) {
            return *found;
        }

        return mShaders.emplace_back( eastl::make_shared<UserShader>( path ) );
    }

    auto UserShaderLibrary::Update() -> void {
        MKT_BEGIN_PROFILER();

        const auto now{ GetSeconds() };
        const bool checksFiles{ now - mLastCheck >= kCheckInterval };

        if ( checksFiles ) {
            mLastCheck = now;
        }

        for ( const auto &shader: mShaders ) {
            shader->Update();

            // Nobody but this list holds an unused one.
            if ( checksFiles && shader.use_count() > 1 ) {
                shader->RebuildWhenChanged();
            }
        }
    }

    auto UserShaderLibrary::Clear() -> void {
        mShaders.clear();
    }

    // =================================================
    // Its resources
    // =================================================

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
            .mUsage = {
                .mStages = rhi::PipelineStageFlagsBits::Copy,
                .mAccess = rhi::BarrierAccessFlagsBits::TransferWrite,
            },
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
            .mUsage = asset::kUploadedUsage,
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

    // =================================================
    // The shaders of a project
    // =================================================

    static constexpr cstr kWorldWork{ "Project shaders" };
    static constexpr cstr kUploadTask{ "ProjectShaders_Upload" };
    static constexpr cstr kCallTask{ "ProjectShaders_Calls" };

    // Updates that the GPU Device catches up with in one frame.
    static constexpr usize kMaxWaitingUpdates{ 8 };

    // Frames until a copy is surely finished: the processor is at most two ahead of the GPU Device.
    static constexpr u64 kReadbackFrames{ 3 };

    // The frame record goes first, then the parameters of the calls.
    static constexpr usize kFrameBytes{ ( sizeof( UserShaderFrame ) + UserShaderParameters::kAlignment - 1 ) / UserShaderParameters::kAlignment * UserShaderParameters::kAlignment };

    static auto AlignParameters( usize bytes ) -> usize {
        return ( bytes + UserShaderParameters::kAlignment - 1 ) / UserShaderParameters::kAlignment * UserShaderParameters::kAlignment;
    }

    // [Samplers]

    auto UserSamplers::Create( FrameGraph &graph ) -> UserSamplers {
        const auto create{ [&]( cstr name, rhi::SamplerFilter filter, rhi::SamplerWrapMode wrap ) {
            return graph.Create( FGSamplerDescription{}
                .SetName( name )
                .SetFilter( filter )
                .SetWrap( wrap ) );
        } };

        return UserSamplers{
            .mLinearWrap = create( "ProjectShaders_LinearWrap", rhi::SamplerFilter::eLinear, rhi::SamplerWrapMode::eRepeat ),
            .mLinearClamp = create( "ProjectShaders_LinearClamp", rhi::SamplerFilter::eLinear, rhi::SamplerWrapMode::eClampToEdge ),
            .mPointWrap = create( "ProjectShaders_PointWrap", rhi::SamplerFilter::eNearest, rhi::SamplerWrapMode::eRepeat ),
            .mPointClamp = create( "ProjectShaders_PointClamp", rhi::SamplerFilter::eNearest, rhi::SamplerWrapMode::eClampToEdge ),
        };
    }

    auto UserSamplers::Fill( PassContext &context, UserShaderFrame &frame ) const -> void {
        frame.mLinearWrap = context.GetSampler( mLinearWrap );
        frame.mLinearClamp = context.GetSampler( mLinearClamp );
        frame.mPointWrap = context.GetSampler( mPointWrap );
        frame.mPointClamp = context.GetSampler( mPointClamp );
    }

    // [Memory]

    auto UserCallMemory::Clear() -> void {
        mBytes.clear();
        mUses.clear();
    }

    auto UserCallMemory::Pack( const UserShaderParameters &values, const shaders::ShaderParameterLayout &layout, UserCallParameters &parameters ) -> eastl::string {
        const auto firstByte{ AlignParameters( mBytes.size() ) };
        const auto firstUse{ mUses.size() };
        auto error{ values.Pack( layout, mBytes, mUses ) };

        if ( error.empty() ) {
            parameters = {
                .mFirstByte = firstByte,
                .mByteCount = mBytes.size() - firstByte,
                .mFirstUse = as<u32>( firstUse ),
                .mUseCount = as<u32>( mUses.size() - firstUse ),
            };
        }

        return error;
    }

    auto UserCallMemory::TakeBytes( eastl::span<const ubyte> bytes ) -> usize {
        const auto first{ AlignParameters( mBytes.size() ) };
        mBytes.resize( first );
        mBytes.insert( mBytes.end(), bytes.begin(), bytes.end() );

        return first;
    }

    auto UserCallMemory::Take( const UserCallMemory &other, const UserCallParameters &parameters ) -> UserCallParameters {
        const auto uses{ other.GetUses( parameters ) };
        const auto firstUse{ as<u32>( mUses.size() ) };
        mUses.insert( mUses.end(), uses.begin(), uses.end() );

        return UserCallParameters{
            .mFirstByte = TakeBytes( { other.mBytes.data() + parameters.mFirstByte, parameters.mByteCount } ),
            .mByteCount = parameters.mByteCount,
            .mFirstUse = firstUse,
            .mUseCount = parameters.mUseCount,
        };
    }

    auto UserCallMemory::GetUses( const UserCallParameters &parameters ) const -> eastl::span<const UserResourceUse> {
        return { mUses.data() + parameters.mFirstUse, parameters.mUseCount };
    }

    // [Readback]

    auto UserReadback::IsReady() const -> bool {
        return mRecordedFrame != 0 && RenderSystem::Get().GetFrameIndex() >= mRecordedFrame + kReadbackFrames;
    }

    auto UserReadback::Read() const -> eastl::vector<ubyte> {
        auto &device{ *RenderSystem::Get().GetGpuDevice() };
        auto buffer{ mBuffer };
        eastl::vector<ubyte> bytes( mSize );

        if ( const auto *data{ device.Map( buffer.GetPtr() ) } ) {
            std::memcpy( bytes.data(), data, bytes.size() );
            device.UnMap( buffer.GetPtr() );
        }

        return bytes;
    }

    // [Draws]

    // Whether a camera sees a box. Boxes beyond an edge of the picture don't count; those behind the far plane do.
    static auto IsVisible( const float4x4 &viewProjection, const float3 &center, const float3 &extent ) -> bool {
        constexpr u32 kCorners{ 8 };
        u32 left{};
        u32 right{};
        u32 below{};
        u32 above{};
        u32 behind{};

        for ( u32 corner{}; corner < kCorners; ++corner ) {
            const float3 side{ ( corner & 1u ) != 0 ? 1.0f : -1.0f, ( corner & 2u ) != 0 ? 1.0f : -1.0f, ( corner & 4u ) != 0 ? 1.0f : -1.0f };
            const auto clip{ viewProjection * float4{ center + extent * side, 1.0f } };
            left += clip.x < -clip.w ? 1 : 0;
            right += clip.x > clip.w ? 1 : 0;
            below += clip.y < -clip.w ? 1 : 0;
            above += clip.y > clip.w ? 1 : 0;
            behind += clip.w <= 0.0f ? 1 : 0;
        }

        return left < kCorners && right < kCorners && below < kCorners && above < kCorners && behind < kCorners;
    }

    // Parameters made for another version of the shader mean something else to this one; the next update draws again.
    auto UserDraw::IsShown( const float4x4 &viewProjection ) const -> bool {
        return mShader->GetRevision() == mShaderRevision && ( mExtent == float3{ 0.0f } || IsVisible( viewProjection, mCenter, mExtent ) );
    }

    // [Passes]

    auto UserPassTexture::GetSize( uint2 view ) const -> uint2 {
        return mSize.x != 0 && mSize.y != 0 ? mSize : glm::max( uint2{ float2{ view } * mViewScale }, uint2{ 1 } );
    }

    auto UserPass::UsesScene() const -> bool {
        return eastl::any_of( mTasks.begin(), mTasks.end(), []( const UserPassTask &task ) {
            return eastl::any_of( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) {
                return !use.mBuffer && !use.mTexture && use.mResource.mKind == UserPassResource::Kind::eScene;
            } );
        } );
    }

    auto CheckPass( const UserPass &pass ) -> eastl::string {
        const auto isSame{ []( const UserPassUse &left, const UserPassUse &right ) {
            return left.mBuffer == right.mBuffer && left.mTexture == right.mTexture && ( left.mBuffer || left.mTexture || left.mResource == right.mResource );
        } };

        if ( pass.mTasks.empty() ) {
            return "The pass has no tasks.";
        }

        for ( const auto &task: pass.mTasks ) {
            const auto targets{ eastl::count_if( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) { return use.mAccess == UserPassAccess::eTarget; } ) };

            if ( task.mDraws && targets != 1 ) {
                return string::Format( "The task '{}' needs one target to draw into.", task.mName.c_str() );
            }

            if ( !task.mDraws && targets != 0 ) {
                return string::Format( "The task '{}' computes and cannot have a target to draw into.", task.mName.c_str() );
            }

            const bool hasDepth{ eastl::any_of( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) { return use.mAccess == UserPassAccess::eDepth; } ) };
            const bool drawsIntoView{ eastl::any_of( task.mUses.begin(), task.mUses.end(), []( const UserPassUse &use ) {
                return use.mAccess == UserPassAccess::eTarget && !use.mTexture && use.mResource.mKind == UserPassResource::Kind::eColor;
            } ) };

            if ( hasDepth && !drawsIntoView ) {
                return string::Format( "The task '{}' draws against the view's depth, so its target has to be the view's color.", task.mName.c_str() );
            }

            for ( usize index{}; index < task.mUses.size(); ++index ) {
                const auto &use{ task.mUses[index] };
                const bool isImage{ !use.mBuffer && !use.mTexture };

                if ( isImage && use.mAccess == UserPassAccess::eWrite && use.mResource.mKind != UserPassResource::Kind::eTexture && use.mResource.mKind != UserPassResource::Kind::eBuffer ) {
                    return string::Format( "The task '{}' writes one of the view's own images. Draw into its color instead.", task.mName.c_str() );
                }

                if ( isImage && use.mResource.mKind == UserPassResource::Kind::eColor && pass.mStage == UserPassStage::eBeforeLighting ) {
                    return string::Format( "The task '{}' uses the view's color, which doesn't exist before lighting.", task.mName.c_str() );
                }

                for ( usize other{ index + 1 }; other < task.mUses.size(); ++other ) {
                    if ( isSame( use, task.mUses[other] ) && use.mAccess != task.mUses[other].mAccess ) {
                        return string::Format( "The task '{}' both reads and writes one resource. Split it into two tasks.", task.mName.c_str() );
                    }
                }
            }
        }

        return {};
    }

    static auto GetNextPassRevision() -> u64 {
        static std::atomic<u64> next{};
        return ++next;
    }

    // [World]

    UserShaderWorld::UserShaderWorld( WorldRenderState &state )
        : mState{ state } {
    }

    auto UserShaderWorld::BeginUpdate( f64 time, f32 delta ) -> void {
        mTime = time;
        mDeltaTime = delta;

        mDraws.clear();
        mDrawMemory.Clear();

        if ( mCalls.empty() ) {
            mUpdates.clear();
        }

        mUpdates.push_back( mCalls.size() );

        if ( mUpdates.size() > kMaxWaitingUpdates ) {
            DropOldUpdates();
        }
    }

    auto UserShaderWorld::Clear() -> void {
        mCalls.clear();
        mMemory.Clear();
        mUpdates.clear();
        mKnownPipelines.clear();

        mRecordedCalls.clear();
        mRecordedMemory.Clear();
        mImports.clear();
        mWasReplayed = true;

        mDraws.clear();
        mDrawMemory.Clear();

        if ( !mPasses.empty() ) {
            mPasses.clear();
            mPassRevision = 0;
        }
    }

    auto UserShaderWorld::Call( UserCall call ) -> void {
        if ( call.mPipeline ) {
            call.mIsFirst = mKnownPipelines.insert( call.mPipeline.GetPtr() ).second;
        }

        mCalls.push_back( eastl::move( call ) );
    }

    auto UserShaderWorld::Draw( UserDraw draw ) -> void {
        mHasDrawn = true;
        mDraws.push_back( eastl::move( draw ) );
    }

    auto UserShaderWorld::DropOldUpdates() -> void {
        MKT_BEGIN_PROFILER();

        const auto firstKept{ mUpdates[mUpdates.size() - kMaxWaitingUpdates] };
        eastl::vector<UserCall> calls{};
        UserCallMemory memory{};

        // A write that a later one covers entirely.
        const auto isCovered{ [&]( usize index ) {
            const auto &write{ mCalls[index] };

            return eastl::any_of( mCalls.begin() + index + 1, mCalls.end(), [&]( const UserCall &later ) {
                return later.mKind == UserCall::Kind::eWrite && later.mBuffer == write.mBuffer && later.mOffset <= write.mOffset &&
                       later.mOffset + later.mByteCount >= write.mOffset + write.mByteCount;
            } );
        } };

        usize dropped{};

        for ( usize index{}; index < mCalls.size(); ++index ) {
            auto &call{ mCalls[index] };
            const bool isDispatch{ call.mKind == UserCall::Kind::eDispatch || call.mKind == UserCall::Kind::eDispatchIndirect };
            const bool isWrite{ call.mKind == UserCall::Kind::eWrite };

            if ( index < firstKept && ( ( isDispatch && !call.mIsFirst ) || ( isWrite && isCovered( index ) ) ) ) {
                ++dropped;
                continue;
            }

            if ( isDispatch ) {
                call.mParameters = memory.Take( mMemory, call.mParameters );
            }
            else if ( isWrite ) {
                call.mFirstByte = memory.TakeBytes( { mMemory.mBytes.data() + call.mFirstByte, call.mByteCount } );
            }

            calls.push_back( eastl::move( call ) );
        }

        mCalls = eastl::move( calls );
        mMemory = eastl::move( memory );
        mUpdates.erase( mUpdates.begin(), mUpdates.end() - kMaxWaitingUpdates );

        for ( auto &first: mUpdates ) {
            first -= dropped;
        }
    }

    auto UserShaderWorld::AddPass( eastl::shared_ptr<UserPass> pass ) -> void {
        mPasses.push_back( eastl::move( pass ) );
        mPassRevision = GetNextPassRevision();
    }

    auto UserShaderWorld::RemovePass( const UserPass &pass ) -> void {
        const auto removed{ eastl::erase_if( mPasses, [&]( const eastl::shared_ptr<UserPass> &held ) {
            return held.get() == &pass;
        } ) };

        if ( removed != 0 ) {
            mPassRevision = mPasses.empty() ? 0 : GetNextPassRevision();
        }
    }

    auto UserShaderWorld::PrepareWorldGraph() -> void {
        if ( mCalls.empty() ) {
            return;
        }

        mState.GetRenderGraph().AddWork( kWorldWork,
            [this]( FrameGraph &graph ) {
                RegisterWorldGraph( graph );
            },
            [this]( FGResourcePreparationContext &context, Blackboard & ) {
                Prepare( context );
            } );
    }

    auto UserShaderWorld::RegisterWorldGraph( FrameGraph &graph ) -> void {
        mInfo.mSamplers = UserSamplers::Create( graph );
        mInfo.mParameters = graph.Create( FGBufferDescription{}
            .SetName( "ProjectShaders_CallParameters" )
            .SetSizeBytes( kFrameBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );

        const auto hasCalls{ [this] {
            return !mWasReplayed;
        } };

        graph.AddTask( FGTask::Transfer( kUploadTask, kPassGroup )
            .CopyDestination( mInfo.mParameters )
            .RunsWhen( hasCalls )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
            } ) );

        // One task for every call, in the order the scripts made them: a sort between two dispatches of one shader stays
        // between them. So each resource has one declaration for all calls: written when any of them writes.
        auto calls{ FGTask::Compute( kCallTask, kPassGroup ) };
        calls.Reads( mInfo.mParameters );

        for ( const bool areWritten: { false, true } ) {
            const auto access{ areWritten ? FGResourceAccess::eWrite : FGResourceAccess::eRead };
            const auto buffers{ graph.ImportBuffers( "ProjectShaders_Buffers", [this, areWritten] { return GetBuffers( areWritten ); } ) };
            const auto textures{ graph.ImportTextures( "ProjectShaders_Textures", [this, areWritten] { return GetTextures( areWritten ); } ) };

            calls.Uses( FGPipelineStage::eComputeShader, buffers, access )
                .Uses( FGPipelineStage::eComputeShader, textures, access );
        }

        graph.AddTask( calls.KeepAlive()
            .RunsWhen( hasCalls )
            .Executes( [this]( ComputeContext &context ) {
                Replay( context );
            } ) );

    }

    auto UserShaderWorld::Prepare( FGResourcePreparationContext &context ) -> void {
        // What was prepared but never recorded ( a view that gave up ) goes along with the new calls.
        if ( mWasReplayed ) {
            mRecordedCalls.clear();
            mRecordedMemory.Clear();
        }

        for ( auto &call: mCalls ) {
            if ( call.mPipeline ) {
                call.mParameters = mRecordedMemory.Take( mMemory, call.mParameters );
            }
            else if ( call.mKind == UserCall::Kind::eWrite ) {
                call.mFirstByte = mRecordedMemory.TakeBytes( { mMemory.mBytes.data() + call.mFirstByte, call.mByteCount } );
            }

            mRecordedCalls.push_back( eastl::move( call ) );
        }

        mCalls.clear();
        mMemory.Clear();
        mUpdates.clear();
        mWasReplayed = mRecordedCalls.empty();
        CollectImports();

        if ( !mWasReplayed ) {
            ( void )context.EnsureBufferCapacity( mInfo.mParameters, kFrameBytes + mRecordedMemory.mBytes.size() );
        }
    }

    auto UserShaderWorld::FindImport( const void *resource ) -> Import * {
        const auto found{ eastl::find_if( mImports.begin(), mImports.end(), [resource]( const Import &import ) {
            return import.mUserBuffer.get() == resource || import.mUserTexture.get() == resource;
        } ) };

        return found != mImports.end() ? found : nullptr;
    }

    auto UserShaderWorld::AddImport( const eastl::shared_ptr<UserBuffer> &buffer, const eastl::shared_ptr<UserTexture> &texture, bool writes ) -> void {
        const void *resource{ buffer ? static_cast<const void *>( buffer.get() ) : texture.get() };

        if ( auto *known{ FindImport( resource ) } ) {
            known->mIsWritten |= writes;
            return;
        }

        mImports.push_back( Import{
            .mUserBuffer = buffer,
            .mUserTexture = texture,
            .mIsWritten = writes,
        } );
    }

    auto UserShaderWorld::CollectImports() -> void {
        mImports.clear();

        if ( mWasReplayed ) {
            return;
        }

        for ( const auto &call: mRecordedCalls ) {
            for ( const auto &use: mRecordedMemory.GetUses( call.mParameters ) ) {
                AddImport( use.mBuffer, use.mTexture, use.mWrites );
            }

            // Copies and group counts have barriers of their own around them, which start from a written buffer.
            if ( call.mBuffer ) {
                AddImport( call.mBuffer, nullptr, true );
            }
        }

        for ( auto &import: mImports ) {
            import.mIsSampled = import.mUserTexture && !import.mIsWritten;
        }
    }

    auto UserShaderWorld::GetBuffers( const bool areWritten ) const -> eastl::vector<FGFrameBuffer> {
        eastl::vector<FGFrameBuffer> buffers{};

        for ( const auto &import: mImports ) {
            if ( import.mUserBuffer && import.mIsWritten == areWritten ) {
                buffers.push_back( { .mShared = import.mUserBuffer->mStorage } );
            }
        }

        return buffers;
    }

    auto UserShaderWorld::GetTextures( const bool areWritten ) const -> eastl::vector<FGFrameTexture> {
        eastl::vector<FGFrameTexture> textures{};

        for ( const auto &import: mImports ) {
            if ( import.mUserTexture && import.mIsWritten == areWritten ) {
                textures.push_back( { .mShared = import.mUserTexture->mStorage } );
            }
        }

        return textures;
    }

    auto UserShaderWorld::Upload( TransferContext &context ) -> void {
        UserShaderFrame frame{
            .mTime = static_cast<f32>( mTime ),
            .mDeltaTime = mDeltaTime,
            .mFrameIndex = static_cast<u32>( RenderSystem::Get().GetFrameIndex() ),
        };
        mInfo.mSamplers.Fill( context, frame );

        context.UploadValue( mInfo.mParameters, 0, frame );
        context.Upload( mInfo.mParameters, kFrameBytes, mRecordedMemory.mBytes.data(), mRecordedMemory.mBytes.size() );
    }

    auto UserShaderWorld::PrepareUses( ComputeContext &context, eastl::span<const UserResourceUse> uses ) -> void {
        bool waitsForBuffers{};

        const auto isInTheWay{ []( const Import &import, bool writes ) {
            return import.mWasWritten || ( writes && import.mWasRead );
        } };

        for ( const auto &use: uses ) {
            auto *import{ FindImport( use.mBuffer ? static_cast<const void *>( use.mBuffer.get() ) : use.mTexture.get() ) };

            if ( !import ) {
                continue;
            }

            if ( use.mBuffer ) {
                waitsForBuffers |= isInTheWay( *import, use.mWrites );
                continue;
            }

            const bool changes{ import->mIsWritten && import->mIsSampled == use.mWrites };

            if ( changes ) {
                context.SetTextureSampled( import->mTexture, !use.mWrites );
                import->mIsSampled = !use.mWrites;
            }
            else if ( isInTheWay( *import, use.mWrites ) && !import->mIsSampled ) {
                context.WaitForWrites( import->mTexture );
            }

            import->mWasRead = !use.mWrites;
            import->mWasWritten = use.mWrites;
        }

        if ( waitsForBuffers ) {
            context.WaitForBufferWrites();

            for ( auto &import: mImports ) {
                if ( import.mBuffer.mHandle != 0 ) {
                    import.mWasRead = false;
                    import.mWasWritten = false;
                }
            }
        }

        for ( const auto &use: uses ) {
            if ( auto *import{ use.mBuffer ? FindImport( use.mBuffer.get() ) : nullptr } ) {
                import->mWasRead = true;
                import->mWasWritten |= use.mWrites;
            }
        }
    }

    auto UserShaderWorld::Replay( ComputeContext &context ) -> void {
        const auto parameters{ context.GetAddress( mInfo.mParameters ) };
        const rhi::IPipeline *bound{};

        for ( auto &import: mImports ) {
            import.mBuffer = import.mUserBuffer ? context.Find( import.mUserBuffer->mStorage->mBuffer ) : FGBufferHandle{};
            import.mTexture = import.mUserTexture ? context.Find( import.mUserTexture->mStorage->mTexture ) : FGTextureHandle{};
        }

        const auto forgetBufferUses{ [this] {
            for ( auto &import: mImports ) {
                import.mWasRead &= import.mBuffer.mHandle == 0;
                import.mWasWritten &= import.mBuffer.mHandle == 0;
            }
        } };

        for ( const auto &call: mRecordedCalls ) {
            auto *import{ call.mBuffer ? FindImport( call.mBuffer.get() ) : nullptr };

            switch ( call.mKind ) {
                case UserCall::Kind::eWrite: {
                    context.WriteBuffer( import->mBuffer, call.mOffset, mRecordedMemory.mBytes.data() + call.mFirstByte, call.mByteCount );
                    forgetBufferUses();
                    break;
                }
                case UserCall::Kind::eReadBack: {
                    context.ReadBuffer( import->mBuffer, call.mReadback->mBuffer );
                    call.mReadback->mRecordedFrame = RenderSystem::Get().GetFrameIndex();
                    forgetBufferUses();
                    break;
                }
                case UserCall::Kind::eDispatch:
                case UserCall::Kind::eDispatchIndirect: {
                    PrepareUses( context, mRecordedMemory.GetUses( call.mParameters ) );

                    if ( bound != call.mPipeline.GetPtr() ) {
                        bound = call.mPipeline.GetPtr();
                        context.Bind( call.mPipeline );
                    }

                    context.SetParameters( UserShaderCall{
                        .mParameters = parameters + kFrameBytes + call.mParameters.mFirstByte,
                        .mFrame = parameters,
                    } );

                    if ( call.mKind == UserCall::Kind::eDispatchIndirect ) {
                        context.WaitForArguments();
                        context.DispatchIndirect( import->mBuffer, call.mOffset );
                    }
                    else {
                        context.Dispatch( call.mGroups.x, call.mGroups.y, call.mGroups.z );
                    }

                    break;
                }
            }
        }

        // As the task declared them.
        for ( auto &import: mImports ) {
            if ( import.mTexture.mHandle != 0 && import.mIsWritten && import.mIsSampled ) {
                context.SetTextureSampled( import.mTexture, false );
                import.mIsSampled = false;
            }
        }

        mWasReplayed = true;
    }

}// namespace mikoto::graphics
