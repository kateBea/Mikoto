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


#include <chrono>
#include <filesystem>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/hash_map.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/ShaderLibrary.hh>
#include <Renderer/Rhi/DescriptorHeap.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/UserShaders/UserShader.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>
#include <Renderer/UserShaders/UserSlots.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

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
}// namespace mikoto::renderer
