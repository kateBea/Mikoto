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


#include <cstddef>

#include <EASTL/algorithm.h>
#include <EASTL/hash_map.h>
#include <EASTL/hash_set.h>
#include <EASTL/variant.h>

#include <Assets/AssetModel.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/AssetTexture.hh>
#include <Assets/Importer.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Engine/RuntimeConsole.hh>

#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/Rhi/GpuDevice.hh>
#include <Renderer/UserShaders/UserShader.hh>
#include <Renderer/UserShaders/UserShaderResources.hh>
#include <Renderer/UserShaders/UserShaderWorld.hh>

#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Api/ScriptGraphics.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    using namespace mikoto::renderer;

    static constexpr eastl::string_view kConsoleCategory{ "Script" };
    static constexpr core::i32 kMaxTextureSize{ 16'384 };
    static constexpr core::u32 kWordBytes{ sizeof( core::u32 ) };

    // [Resources]

    // A buffer the script made. Without a GPU Device that runs shaders only its size is kept.
    struct BufferResource {
        core::i32 mCount{};
        core::i32 mStride{};
        eastl::shared_ptr<UserBuffer> mBuffer{};
    };

    struct TextureResource {
        core::i32 mWidth{};
        core::i32 mHeight{};
        eastl::shared_ptr<UserTexture> mTexture{};
    };

    // A shader file with a script's values for its parameters: a compute shader or a material.
    struct ShaderResource {
        eastl::string mPath{};
        UserShaderHandle mShader{};
        UserShaderParameters mParameters{};
        UserDrawState mState{};

        // Images of the project, looked at with every call until they are loaded.
        eastl::hash_map<eastl::string, asset::AssetHandle<asset::Texture>> mLoading{};
    };

    struct PassResource {
        eastl::shared_ptr<UserPass> mPass{};
    };

    using Resource = eastl::variant<eastl::monostate, BufferResource, TextureResource, eastl::shared_ptr<UserReadback>, ShaderResource, PassResource>;

    struct ResourceSlot {
        Resource mResource{};
        core::u32 mVersion{ 1 };
        const scene::World *mWorld{};
    };

    // Engine-thread state: scripts run there.
    static eastl::vector<ResourceSlot> sSlots{};
    static eastl::vector<core::u32> sFreeSlots{};
    static eastl::hash_map<eastl::string, eastl::shared_ptr<UserMesh>> sMeshes{};
    static eastl::hash_set<eastl::string> sReported{};

    // The version in the upper half, so that a number whose resource is gone names nothing.
    static constexpr core::u32 kVersionShift{ 32 };

    static auto AddResource( Resource resource ) -> core::u64 {
        if ( sFreeSlots.empty() ) {
            sFreeSlots.push_back( static_cast<core::u32>( sSlots.size() ) );
            sSlots.emplace_back();
        }

        const auto index{ sFreeSlots.back() };
        sFreeSlots.pop_back();

        auto &slot{ sSlots[index] };
        slot.mResource = eastl::move( resource );
        slot.mWorld = &ScriptContext::RequireCurrent();

        return ( core::u64{ slot.mVersion } << kVersionShift ) | ( index + 1 );
    }

    static auto FreeSlot( core::u32 index ) -> void {
        auto &slot{ sSlots[index] };
        slot.mResource = eastl::monostate{};
        slot.mWorld = nullptr;
        ++slot.mVersion;
        sFreeSlots.push_back( index );
    }

    static auto FindSlot( core::u64 handle ) -> ResourceSlot * {
        const auto index{ static_cast<core::u32>( handle ) };
        const auto version{ static_cast<core::u32>( handle >> kVersionShift ) };

        return index != 0 && index <= sSlots.size() && sSlots[index - 1].mVersion == version ? &sSlots[index - 1] : nullptr;
    }

    template<typename Kind>
    static auto Require( core::u64 handle, core::cstr name ) -> Kind & {
        auto *slot{ FindSlot( handle ) };
        auto *resource{ slot ? eastl::get_if<Kind>( &slot->mResource ) : nullptr };

        if ( !resource ) {
            const auto message{ handle == 0 ? string::Format( "a {} is missing", name ) : string::Format( "the {} was already let go of", name ) };
            ThrowScriptError( message.c_str() );
        }

        return *resource;
    }

    static auto RequireBuffer( core::u64 handle ) -> BufferResource & {
        return Require<BufferResource>( handle, "GraphicsBuffer" );
    }

    static auto RequireShader( core::u64 handle ) -> ShaderResource & {
        return Require<ShaderResource>( handle, "shader" );
    }

    static auto GetShaders() -> UserShaderLibrary * {
        auto *system{ RenderSystem::GetPtr() };
        return system ? system->GetUserShaders() : nullptr;
    }

    static auto GetWorldShaders() -> UserShaderWorld & {
        return ScriptContext::RequireCurrent().GetRenderState()->GetExtension<UserShaderWorld>();
    }

    // A mistake that would come back with every frame is said once.
    static auto Report( const eastl::string &message, engine::ConsoleLogLevel level = engine::ConsoleLogLevel::eError ) -> void {
        if ( !sReported.insert( message ).second ) {
            return;
        }

        if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
            console->AddLog( level, message, kConsoleCategory );
        }
    }

    static auto GetFormat( GraphicsFormat format ) -> rhi::Format {
        switch ( format ) {
            case GraphicsFormat::eRGBA8: return rhi::Format::eRGBA8_UNORM;
            case GraphicsFormat::eR8: return rhi::Format::eR8_UNORM;
            case GraphicsFormat::eR16Float: return rhi::Format::eR16_FLOAT;
            case GraphicsFormat::eRG16Float: return rhi::Format::eRG16_FLOAT;
            case GraphicsFormat::eR32Float: return rhi::Format::eR32_FLOAT;
            case GraphicsFormat::eRGBA32Float: return rhi::Format::eRGBA32_FLOAT;
            default: return rhi::Format::eRGBA16_FLOAT;
        }
    }

    // [Shaders]

    static auto LoadShader( eastl::string_view path ) -> core::u64 {
        const auto file{ ProjectScripts::Resolve( path ) };

        if ( !file.IsFile() ) {
            ThrowScriptError( string::Format( "there is no shader file '{}'", path ).c_str() );
        }

        auto *shaders{ GetShaders() };

        return AddResource( ShaderResource{
            .mPath = eastl::string{ path },
            .mShader = shaders ? shaders->Load( file ) : UserShaderHandle{},
        } );
    }

    // The version that runs, waiting for the first. False when there is none, which was reported with the shader's error.
    static auto IsRunnable( ShaderResource &shader ) -> bool {
        if ( !shader.mShader ) {
            return false;
        }

        shader.mShader->Wait();

        return shader.mShader->GetRevision() != 0;
    }

    static auto CheckName( const ShaderResource &shader, eastl::string_view name ) -> void {
        if ( !shader.mShader || shader.mShader->GetRevision() == 0 ) {
            return;
        }

        const auto &layout{ shader.mShader->GetReflection().mParameters };

        if ( !layout.Find( name ) ) {
            Report( string::Format( "'{}' has no parameter '{}'. {}", shader.mPath.c_str(), name, DescribeParameters( layout ).c_str() ) );
        }
    }

    static auto UpdateTextures( ShaderResource &shader ) -> void {
        eastl::erase_if( shader.mLoading, [&]( const auto &entry ) {
            const auto texture{ entry.second.GetIfReady() };

            if ( texture ) {
                shader.mParameters.SetTexture( entry.first, rhi::TextureHandle{ texture->GetResource() } );
            }

            return texture != nullptr;
        } );
    }

    // Packs the parameters for a call; false when something is wrong with them.
    static auto Pack( ShaderResource &shader, UserCallMemory &memory, UserCallParameters &parameters, eastl::string_view call ) -> bool {
        UpdateTextures( shader );
        const auto error{ memory.Pack( shader.mParameters, shader.mShader->GetReflection().mParameters, parameters ) };

        if ( !error.empty() ) {
            Report( string::Format( "'{}', {}: the parameter {}.", shader.mPath.c_str(), call, error.c_str() ) );
        }

        return error.empty();
    }

    static auto FindComputeEntry( const ShaderResource &shader, eastl::string_view entryPoint ) -> const shaders::ShaderEntryPoint * {
        const auto *entry{ shader.mShader->GetReflection().FindEntryPoint( entryPoint ) };

        if ( !entry || entry->mStage != shaders::ShaderEntryStage::eCompute ) {
            Report( string::Format( "'{}' has no compute entry point '{}'.", shader.mPath.c_str(), entryPoint ) );
            return nullptr;
        }

        return entry;
    }

    static auto GetGroups( const shaders::ShaderEntryPoint &entry, core::i32 x, core::i32 y, core::i32 z ) -> core::uint3 {
        const core::uint3 threads{ glm::max( glm::ivec3{ x, y, z }, glm::ivec3{ 0 } ) };
        return ( threads + entry.mGroupSize - 1u ) / entry.mGroupSize;
    }

    static auto SetNumbers( core::u64 self, eastl::string_view name, eastl::span<const core::f64> values ) -> void {
        auto &shader{ RequireShader( self ) };
        CheckName( shader, name );
        shader.mParameters.SetNumbers( name, values );
    }

    static auto SetVectorValue( core::u64 self, eastl::string_view name, const core::float4 &value ) -> void {
        const core::f64 values[]{ value.x, value.y, value.z, value.w };
        SetNumbers( self, name, values );
    }

    static auto SetMatrixValue( core::u64 self, eastl::string_view name, eastl::span<const core::ubyte> values ) -> void {
        core::float4x4 matrix{ 1.0f };

        if ( values.size() != sizeof( matrix ) ) {
            ThrowScriptError( "a matrix is 16 numbers" );
        }

        std::memcpy( &matrix, values.data(), sizeof( matrix ) );
        auto &shader{ RequireShader( self ) };
        CheckName( shader, name );
        shader.mParameters.SetMatrix( name, matrix );
    }

    static auto SetBufferValue( core::u64 self, eastl::string_view name, core::u64 value ) -> void {
        const auto &buffer{ RequireBuffer( value ) };
        auto &shader{ RequireShader( self ) };
        CheckName( shader, name );
        shader.mParameters.SetBuffer( name, buffer.mBuffer );
    }

    static auto SetRenderTextureValue( core::u64 self, eastl::string_view name, core::u64 value ) -> void {
        const auto &texture{ Require<TextureResource>( value, "RenderTexture" ) };
        auto &shader{ RequireShader( self ) };
        CheckName( shader, name );
        shader.mLoading.erase( eastl::string{ name } );
        shader.mParameters.SetTexture( name, texture.mTexture );
    }

    static auto SetTextureValue( core::u64 self, eastl::string_view name, eastl::string_view path ) -> void {
        auto &shader{ RequireShader( self ) };
        CheckName( shader, name );

        // None until it is loaded.
        shader.mParameters.SetTexture( name, rhi::TextureHandle{} );

        if ( shader.mShader && !path.empty() ) {
            shader.mLoading[eastl::string{ name }] = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                .mPath = ProjectScripts::Resolve( path ),
                .mKind = asset::TextureKind::eColor,
            } );
        }
    }

    // [Graphics]

    auto Graphics::GetIsSupported() -> bool {
        return GetShaders() != nullptr;
    }

    auto Graphics::GetSupportsCompute() -> bool {
        return GetIsSupported() && HasUserTables();
    }

    auto Graphics::GetSupportsRays() -> bool {
        return GetSupportsCompute() && RenderSystem::Get().GetShaderLibrary()->UsesInlineRayQueries();
    }

    auto Graphics::Release( core::u64 handle ) -> void {
        auto *slot{ FindSlot( handle ) };

        if ( !slot ) {
            return;
        }

        if ( const auto *pass{ eastl::get_if<PassResource>( &slot->mResource ) }; pass && slot->mWorld ) {
            if ( auto *world{ slot->mWorld->GetRenderState()->FindExtension<UserShaderWorld>() } ) {
                world->RemovePass( *pass->mPass );
            }
        }

        FreeSlot( static_cast<core::u32>( handle ) - 1 );
    }

    // What the three kinds of draws have in common; nothing when the material cannot draw.
    static auto MakeDraw( core::u64 material, const core::float3 &center, const core::float3 &size ) -> eastl::optional<UserDraw> {
        auto &shader{ RequireShader( material ) };

        if ( !IsRunnable( shader ) ) {
            return {};
        }

        const auto &reflection{ shader.mShader->GetReflection() };

        if ( !reflection.FindEntryPoint( shaders::ShaderEntryStage::eVertex ) || !reflection.FindEntryPoint( shaders::ShaderEntryStage::ePixel ) ) {
            Report( string::Format( "'{}' cannot draw: it needs a vertex and a pixel entry point.", shader.mPath.c_str() ) );
            return {};
        }

        UserDraw draw{
            .mShader = shader.mShader,
            .mShaderRevision = shader.mShader->GetRevision(),
            .mState = shader.mState,
            .mCenter = center,
            .mExtent = glm::max( size * 0.5f, core::float3{ 0.0f } ),
        };

        if ( !Pack( shader, GetWorldShaders().GetDrawMemory(), draw.mParameters, "drawing" ) ) {
            return {};
        }

        return draw;
    }

    auto Graphics::DrawProcedural( core::u64 material, core::i32 vertices, core::i32 instances, const core::float3 &center, const core::float3 &size ) -> void {
        if ( vertices <= 0 || instances <= 0 ) {
            return;
        }

        if ( auto draw{ MakeDraw( material, center, size ) } ) {
            draw->mVertexCount = static_cast<core::u32>( vertices );
            draw->mInstanceCount = static_cast<core::u32>( instances );
            GetWorldShaders().Draw( eastl::move( *draw ) );
        }
    }

    auto Graphics::DrawProceduralIndirect( core::u64 material, core::u64 arguments, core::i32 offset, const core::float3 &center, const core::float3 &size ) -> void {
        const auto &buffer{ RequireBuffer( arguments ) };

        if ( offset < 0 || offset % sizeof( DrawIndirectCommand ) != 0 || static_cast<core::i64>( offset ) + static_cast<core::i64>( sizeof( DrawIndirectCommand ) ) > core::i64{ buffer.mCount } * buffer.mStride ) {
            ThrowScriptError( "the offset has to be a multiple of 16 inside the buffer" );
        }

        if ( auto draw{ MakeDraw( material, center, size ) } ) {
            draw->mArguments = buffer.mBuffer;
            draw->mArgumentsOffset = static_cast<core::u32>( offset );
            GetWorldShaders().Draw( eastl::move( *draw ) );
        }
    }

    // Every mesh of a model in one list of corners, placed as the file places them.
    static auto LoadMesh( eastl::string_view path ) -> eastl::shared_ptr<UserMesh> {
        const eastl::string key{ path };

        if ( const auto known{ sMeshes.find( key ) }; known != sMeshes.end() ) {
            return known->second;
        }

        MKT_BEGIN_PROFILER_NAMED();

        const auto model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( ProjectScripts::Resolve( path ) ).Get() };

        if ( !model ) {
            ThrowScriptError( string::Format( "the model '{}' could not be loaded", path ).c_str() );
        }

        eastl::vector<UserMeshVertex> vertices{};
        eastl::vector<core::u32> indices{};
        core::float3 minimum{ std::numeric_limits<core::f32>::max() };
        core::float3 maximum{ std::numeric_limits<core::f32>::lowest() };

        for ( core::usize index{}; index < model->GetMeshNodeCount(); ++index ) {
            const auto &node{ eastl::as_const( *model ).GetMeshNode( index ) };

            if ( !node.HasGeometry() || node.IsLevel() || !node.GetRenderData() ) {
                continue;
            }

            const auto &transform{ node.GetTransform() };
            const auto turn{ glm::transpose( glm::inverse( core::float3x3{ transform } ) ) };
            const auto first{ static_cast<core::u32>( vertices.size() ) };

            for ( const auto &vertex: node.GetRenderData()->GetVertices() ) {
                const core::float3 position{ transform * core::float4{ vertex.mPosition, 1.0f } };
                vertices.push_back( UserMeshVertex{
                    .mPosition = position,
                    .mNormal = glm::normalize( turn * vertex.mNormals ),
                    .mUv = vertex.mUv0,
                } );
                minimum = glm::min( minimum, position );
                maximum = glm::max( maximum, position );
            }

            for ( const auto corner: node.GetRenderData()->GetIndices() ) {
                indices.push_back( first + corner );
            }
        }

        if ( indices.empty() ) {
            ThrowScriptError( string::Format( "the model '{}' has no triangles", path ).c_str() );
        }

        const auto bytes{ []( const auto &values ) {
            return eastl::span<const core::ubyte>{ reinterpret_cast<const core::ubyte *>( values.data() ), values.size() * sizeof( values[0] ) };
        } };

        auto mesh{ eastl::make_shared<UserMesh>( UserMesh{
            .mIndexCount = static_cast<core::u32>( indices.size() ),
            .mCenter = ( minimum + maximum ) * 0.5f,
            .mRadius = glm::length( maximum - minimum ) * 0.5f,
            .mVertices = CreateUserBuffer( static_cast<core::u32>( vertices.size() ), sizeof( UserMeshVertex ), "ScriptMesh_Vertices", bytes( vertices ) ),
            .mIndices = CreateUserBuffer( static_cast<core::u32>( indices.size() ), sizeof( core::u32 ), "ScriptMesh_Indices", bytes( indices ) ),
        } ) };
        sMeshes[key] = mesh;

        return mesh;
    }

    auto Graphics::DrawMesh( core::u64 material, eastl::string_view model, const core::float3 &position, const core::quat &rotation, const core::float3 &scale, core::i32 instances ) -> void {
        if ( instances <= 0 || !GetShaders() ) {
            return;
        }

        auto mesh{ LoadMesh( model ) };
        const auto transform{ glm::translate( core::float4x4{ 1.0f }, position ) * glm::mat4_cast( rotation ) * glm::scale( core::float4x4{ 1.0f }, scale ) };
        const auto radius{ mesh->mRadius * glm::max( glm::abs( scale.x ), glm::max( glm::abs( scale.y ), glm::abs( scale.z ) ) ) };

        // Several copies are where the shader puts them.
        const auto size{ instances == 1 ? core::float3{ radius * 2.0f } : core::float3{ 0.0f } };

        if ( auto draw{ MakeDraw( material, core::float3{ transform * core::float4{ mesh->mCenter, 1.0f } }, size ) } ) {
            draw->mVertexCount = mesh->mIndexCount;
            draw->mInstanceCount = static_cast<core::u32>( instances );
            draw->mTransform = transform;
            draw->mMesh = eastl::move( mesh );
            GetWorldShaders().Draw( eastl::move( *draw ) );
        }
    }

    // [GraphicsBuffer]

    static auto CheckElements( core::i32 count, core::i32 stride ) -> void {
        if ( count <= 0 || stride <= 0 || stride % static_cast<core::i32>( kWordBytes ) != 0 ) {
            ThrowScriptError( "a buffer needs at least one element, and elements of a multiple of 4 bytes" );
        }
    }

    auto GraphicsBuffer::Create( core::i32 count, core::i32 stride ) -> core::u64 {
        CheckElements( count, stride );

        return AddResource( BufferResource{
            .mCount = count,
            .mStride = stride,
            .mBuffer = GetShaders() ? CreateUserBuffer( static_cast<core::u32>( count ), static_cast<core::u32>( stride ), "GraphicsBuffer" ) : nullptr,
        } );
    }

    auto GraphicsBuffer::GetCount( core::u64 self ) -> core::i32 {
        return RequireBuffer( self ).mCount;
    }

    auto GraphicsBuffer::GetStride( core::u64 self ) -> core::i32 {
        return RequireBuffer( self ).mStride;
    }

    auto GraphicsBuffer::SetData( core::u64 self, eastl::span<const core::ubyte> data, core::i32 first ) -> void {
        const auto &buffer{ RequireBuffer( self ) };
        const auto offset{ core::i64{ first } * buffer.mStride };

        if ( first < 0 || offset + static_cast<core::i64>( data.size() ) > core::i64{ buffer.mCount } * buffer.mStride ) {
            ThrowScriptError( string::Format( "{} bytes from element {} on don't fit a buffer of {} elements of {} bytes", data.size(), first, buffer.mCount, buffer.mStride ).c_str() );
        }

        if ( data.size() % kWordBytes != 0 ) {
            ThrowScriptError( "the data is not a multiple of 4 bytes" );
        }

        if ( !buffer.mBuffer || data.empty() ) {
            return;
        }

        if ( !HasUserTables() ) {
            eastl::copy( data.begin(), data.end(), buffer.mBuffer->mBytes.begin() + offset );
            return;
        }

        auto &world{ GetWorldShaders() };
        world.Call( UserCall{
            .mKind = UserCall::Kind::eWrite,
            .mBuffer = buffer.mBuffer,
            .mOffset = static_cast<core::u32>( offset ),
            .mFirstByte = world.GetCallMemory().TakeBytes( data ),
            .mByteCount = data.size(),
        } );
    }

    auto GraphicsBuffer::RequestRead( core::u64 self ) -> core::u64 {
        const auto &buffer{ RequireBuffer( self ) };
        auto readback{ eastl::make_shared<UserReadback>( UserReadback{ .mSize = static_cast<core::usize>( buffer.mCount ) * static_cast<core::usize>( buffer.mStride ) } ) };

        if ( buffer.mBuffer && !HasUserTables() ) {
            readback->mBytes = buffer.mBuffer->mBytes;
        }
        else if ( buffer.mBuffer ) {
            readback->mBuffer = RenderSystem::Get().GetGpuDevice()->CreateBuffer( rhi::BufferCreateDescription{}
                .SetName( "GraphicsReadback" )
                .SetByteSize( readback->mSize )
                .SetBufferUsage( rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eReadback ) );

            if ( !readback->mBuffer ) {
                ThrowScriptError( "there is no memory to read the buffer back into" );
            }

            GetWorldShaders().Call( UserCall{
                .mKind = UserCall::Kind::eReadBack,
                .mBuffer = buffer.mBuffer,
                .mReadback = readback,
            } );
        }

        return AddResource( readback );
    }

    // [GraphicsReadback]

    auto GraphicsReadback::GetIsDone( core::u64 self ) -> bool {
        const auto &readback{ Require<eastl::shared_ptr<UserReadback>>( self, "GraphicsReadback" ) };

        // Without a GPU Device there is nothing to wait for: zeros.
        return !readback->mBuffer || readback->IsReady();
    }

    auto GraphicsReadback::GetData( core::u64 self ) -> eastl::vector<core::ubyte> {
        const auto &readback{ Require<eastl::shared_ptr<UserReadback>>( self, "GraphicsReadback" ) };

        if ( !readback->mBytes.empty() ) {
            return readback->mBytes;
        }

        if ( !readback->mBuffer ) {
            return eastl::vector<core::ubyte>( readback->mSize );
        }

        if ( !readback->IsReady() ) {
            ThrowScriptError( "the data is not there yet; ask IsDone first" );
        }

        return readback->Read();
    }

    // [RenderTexture]

    auto RenderTexture::Create( core::i32 width, core::i32 height, GraphicsFormat format ) -> core::u64 {
        if ( width <= 0 || height <= 0 || width > kMaxTextureSize || height > kMaxTextureSize ) {
            ThrowScriptError( string::Format( "a texture has between 1 and {} pixels on a side", kMaxTextureSize ).c_str() );
        }

        return AddResource( TextureResource{
            .mWidth = width,
            .mHeight = height,
            .mTexture = Graphics::GetSupportsCompute() ? CreateUserTexture( core::uint2{ static_cast<core::u32>( width ), static_cast<core::u32>( height ) }, GetFormat( format ), "RenderTexture" ) : nullptr,
        } );
    }

    auto RenderTexture::GetWidth( core::u64 self ) -> core::i32 {
        return Require<TextureResource>( self, "RenderTexture" ).mWidth;
    }

    auto RenderTexture::GetHeight( core::u64 self ) -> core::i32 {
        return Require<TextureResource>( self, "RenderTexture" ).mHeight;
    }

    // [ComputeShader]

    auto ComputeShader::Load( eastl::string_view path ) -> core::u64 {
        return LoadShader( path );
    }

    auto ComputeShader::GetPath( core::u64 self ) -> eastl::string {
        return RequireShader( self ).mPath;
    }

    auto ComputeShader::SetNumber( core::u64 self, eastl::string_view name, core::f64 value ) -> void {
        SetNumbers( self, name, { &value, 1 } );
    }

    auto ComputeShader::SetVector( core::u64 self, eastl::string_view name, const core::float4 &value ) -> void {
        SetVectorValue( self, name, value );
    }

    auto ComputeShader::SetMatrix( core::u64 self, eastl::string_view name, eastl::span<const core::ubyte> values ) -> void {
        SetMatrixValue( self, name, values );
    }

    auto ComputeShader::SetBuffer( core::u64 self, eastl::string_view name, core::u64 value ) -> void {
        SetBufferValue( self, name, value );
    }

    auto ComputeShader::SetRenderTexture( core::u64 self, eastl::string_view name, core::u64 value ) -> void {
        SetRenderTextureValue( self, name, value );
    }

    auto ComputeShader::SetTexture( core::u64 self, eastl::string_view name, eastl::string_view path ) -> void {
        SetTextureValue( self, name, path );
    }

    // A dispatch of a world's list; nothing when the shader cannot run.
    static auto MakeCall( core::u64 self, eastl::string_view entryPoint ) -> eastl::optional<eastl::pair<UserCall, const shaders::ShaderEntryPoint *>> {
        auto &shader{ RequireShader( self ) };

        if ( !IsRunnable( shader ) ) {
            return {};
        }

        if ( !HasUserTables() ) {
            Report( string::Format( "'{}' computes, which needs Vulkan or Direct3D 12 ( Graphics.SupportsCompute ).", shader.mPath.c_str() ), engine::ConsoleLogLevel::eWarning );
            return {};
        }

        const auto *entry{ FindComputeEntry( shader, entryPoint ) };

        if ( !entry ) {
            return {};
        }

        UserCall call{ .mPipeline = shader.mShader->GetComputePipeline( entryPoint ) };

        if ( !Pack( shader, GetWorldShaders().GetCallMemory(), call.mParameters, entryPoint ) ) {
            return {};
        }

        return eastl::make_pair( eastl::move( call ), entry );
    }

    auto ComputeShader::Dispatch( core::u64 self, eastl::string_view entryPoint, core::i32 threadsX, core::i32 threadsY, core::i32 threadsZ ) -> void {
        auto made{ MakeCall( self, entryPoint ) };

        if ( !made ) {
            return;
        }

        made->first.mGroups = GetGroups( *made->second, threadsX, threadsY, threadsZ );

        if ( made->first.mGroups.x * made->first.mGroups.y * made->first.mGroups.z != 0 ) {
            GetWorldShaders().Call( eastl::move( made->first ) );
        }
    }

    auto ComputeShader::DispatchIndirect( core::u64 self, eastl::string_view entryPoint, core::u64 arguments, core::i32 offset ) -> void {
        constexpr core::i64 kArgumentBytes{ 3 * sizeof( core::u32 ) };
        const auto &buffer{ RequireBuffer( arguments ) };

        if ( offset < 0 || offset % static_cast<core::i32>( kWordBytes ) != 0 || offset + kArgumentBytes > core::i64{ buffer.mCount } * buffer.mStride ) {
            ThrowScriptError( "the offset has to be a multiple of 4 inside the buffer" );
        }

        if ( auto made{ MakeCall( self, entryPoint ) } ) {
            made->first.mKind = UserCall::Kind::eDispatchIndirect;
            made->first.mBuffer = buffer.mBuffer;
            made->first.mOffset = static_cast<core::u32>( offset );
            GetWorldShaders().Call( eastl::move( made->first ) );
        }
    }

    // [ShaderMaterial]

    auto ShaderMaterial::Load( eastl::string_view path ) -> core::u64 {
        return LoadShader( path );
    }

    auto ShaderMaterial::GetPath( core::u64 self ) -> eastl::string {
        return RequireShader( self ).mPath;
    }

    static_assert( static_cast<core::u32>( UserBlend::eAdditive ) == static_cast<core::u32>( DrawBlend::eAdditive ), "DrawBlend in ScriptApi.yaml follows UserBlend" );

    auto ShaderMaterial::GetBlend( core::u64 self ) -> DrawBlend {
        return static_cast<DrawBlend>( RequireShader( self ).mState.mBlend );
    }

    auto ShaderMaterial::SetBlend( core::u64 self, DrawBlend value ) -> void {
        RequireShader( self ).mState.mBlend = static_cast<UserBlend>( value );
    }

    auto ShaderMaterial::GetTopology( core::u64 self ) -> DrawTopology {
        switch ( RequireShader( self ).mState.mTopology ) {
            case rhi::PrimitiveTopology::eLineList: return DrawTopology::eLines;
            case rhi::PrimitiveTopology::ePointList: return DrawTopology::ePoints;
            default: return DrawTopology::eTriangles;
        }
    }

    auto ShaderMaterial::SetTopology( core::u64 self, DrawTopology value ) -> void {
        RequireShader( self ).mState.mTopology = value == DrawTopology::eLines ? rhi::PrimitiveTopology::eLineList
            : value == DrawTopology::ePoints ? rhi::PrimitiveTopology::ePointList : rhi::PrimitiveTopology::eTriangleList;
    }

    auto ShaderMaterial::GetDepthTest( core::u64 self ) -> bool {
        return RequireShader( self ).mState.mDepthTest;
    }

    auto ShaderMaterial::SetDepthTest( core::u64 self, bool value ) -> void {
        RequireShader( self ).mState.mDepthTest = value;
    }

    auto ShaderMaterial::GetDepthWrite( core::u64 self ) -> bool {
        return RequireShader( self ).mState.mDepthWrite;
    }

    auto ShaderMaterial::SetDepthWrite( core::u64 self, bool value ) -> void {
        RequireShader( self ).mState.mDepthWrite = value;
    }

    auto ShaderMaterial::GetTwoSided( core::u64 self ) -> bool {
        return RequireShader( self ).mState.mTwoSided;
    }

    auto ShaderMaterial::SetTwoSided( core::u64 self, bool value ) -> void {
        RequireShader( self ).mState.mTwoSided = value;
    }

    auto ShaderMaterial::SetNumber( core::u64 self, eastl::string_view name, core::f64 value ) -> void {
        SetNumbers( self, name, { &value, 1 } );
    }

    auto ShaderMaterial::SetVector( core::u64 self, eastl::string_view name, const core::float4 &value ) -> void {
        SetVectorValue( self, name, value );
    }

    auto ShaderMaterial::SetMatrix( core::u64 self, eastl::string_view name, eastl::span<const core::ubyte> values ) -> void {
        SetMatrixValue( self, name, values );
    }

    auto ShaderMaterial::SetBuffer( core::u64 self, eastl::string_view name, core::u64 value ) -> void {
        SetBufferValue( self, name, value );
    }

    auto ShaderMaterial::SetRenderTexture( core::u64 self, eastl::string_view name, core::u64 value ) -> void {
        SetRenderTextureValue( self, name, value );
    }

    auto ShaderMaterial::SetTexture( core::u64 self, eastl::string_view name, eastl::string_view path ) -> void {
        SetTextureValue( self, name, path );
    }

    // [PassRecord]

    static auto RequirePass( core::u64 handle ) -> UserPass & {
        return *Require<PassResource>( handle, "RenderPass" ).mPass;
    }

    static auto RequireTask( UserPass &pass, core::i32 task ) -> UserPassTask & {
        if ( task < 0 || static_cast<core::usize>( task ) >= pass.mTasks.size() ) {
            ThrowScriptError( "the pass has no such task" );
        }

        return pass.mTasks[static_cast<core::usize>( task )];
    }

    static auto MakePassResource( core::i32 kind, core::i32 index ) -> UserPassResource {
        if ( kind < 0 || kind > static_cast<core::i32>( UserPassResource::Kind::eBuffer ) || index < 0 ) {
            ThrowScriptError( "the pass has no such resource" );
        }

        return UserPassResource{
            .mKind = static_cast<UserPassResource::Kind>( kind ),
            .mIndex = static_cast<core::u32>( index ),
        };
    }

    static auto MakeAccess( core::i32 access ) -> UserPassAccess {
        if ( access < 0 || access > static_cast<core::i32>( UserPassAccess::eDepth ) ) {
            ThrowScriptError( "a task cannot use a resource that way" );
        }

        return static_cast<UserPassAccess>( access );
    }

    auto PassRecord::Create( eastl::string_view name ) -> core::u64 {
        return AddResource( PassResource{ .mPass = eastl::make_shared<UserPass>( UserPass{ .mName = eastl::string{ name } } ) } );
    }

    auto PassRecord::AddTexture( core::u64 self, eastl::string_view name, core::i32 width, core::i32 height, core::f32 scale, GraphicsFormat format ) -> core::i32 {
        auto &textures{ RequirePass( self ).mTextures };
        textures.push_back( UserPassTexture{
            .mName = eastl::string{ name },
            .mSize = core::uint2{ glm::clamp( glm::ivec2{ width, height }, glm::ivec2{ 0 }, glm::ivec2{ kMaxTextureSize } ) },
            .mViewScale = core::float2{ glm::clamp( scale, 0.0f, 4.0f ) },
            .mFormat = GetFormat( format ),
        } );

        return static_cast<core::i32>( textures.size() ) - 1;
    }

    auto PassRecord::AddBuffer( core::u64 self, eastl::string_view name, core::i32 count, core::i32 stride ) -> core::i32 {
        CheckElements( count, stride );
        auto &buffers{ RequirePass( self ).mBuffers };
        buffers.push_back( UserPassBuffer{
            .mName = eastl::string{ name },
            .mCount = static_cast<core::u32>( count ),
            .mStride = static_cast<core::u32>( stride ),
        } );

        return static_cast<core::i32>( buffers.size() ) - 1;
    }

    auto PassRecord::AddTask( core::u64 self, eastl::string_view name, bool draws ) -> core::i32 {
        auto &tasks{ RequirePass( self ).mTasks };
        tasks.push_back( UserPassTask{
            .mName = eastl::string{ name },
            .mDraws = draws,
        } );

        return static_cast<core::i32>( tasks.size() ) - 1;
    }

    auto PassRecord::AddUse( core::u64 self, core::i32 task, core::i32 access, core::i32 kind, core::i32 index ) -> void {
        RequireTask( RequirePass( self ), task ).mUses.push_back( UserPassUse{
            .mAccess = MakeAccess( access ),
            .mResource = MakePassResource( kind, index ),
        } );
    }

    auto PassRecord::AddBufferUse( core::u64 self, core::i32 task, core::i32 access, core::u64 buffer ) -> void {
        if ( const auto &held{ RequireBuffer( buffer ) }; held.mBuffer ) {
            RequireTask( RequirePass( self ), task ).mUses.push_back( UserPassUse{
                .mAccess = MakeAccess( access ),
                .mBuffer = held.mBuffer,
            } );
        }
    }

    auto PassRecord::AddTextureUse( core::u64 self, core::i32 task, core::i32 access, core::u64 texture ) -> void {
        if ( const auto &held{ Require<TextureResource>( texture, "RenderTexture" ) }; held.mTexture ) {
            RequireTask( RequirePass( self ), task ).mUses.push_back( UserPassUse{
                .mAccess = MakeAccess( access ),
                .mTexture = held.mTexture,
            } );
        }
    }

    auto PassRecord::Start( core::u64 self, core::i32 stage ) -> void {
        auto &resource{ Require<PassResource>( self, "RenderPass" ) };

        if ( stage < 0 || stage >= static_cast<core::i32>( UserPassStage::eCount ) ) {
            ThrowScriptError( "there is no such stage" );
        }

        if ( !Graphics::GetSupportsCompute() ) {
            return;
        }

        resource.mPass->mStage = static_cast<UserPassStage>( stage );

        if ( const auto error{ CheckPass( *resource.mPass ) }; !error.empty() ) {
            ThrowScriptError( string::Format( "the pass '{}' cannot run. {}", resource.mPass->mName.c_str(), error.c_str() ).c_str() );
        }

        auto &world{ GetWorldShaders() };
        world.RemovePass( *resource.mPass );
        world.AddPass( resource.mPass );
    }

    auto PassRecord::Stop( core::u64 self ) -> void {
        if ( GetShaders() ) {
            GetWorldShaders().RemovePass( RequirePass( self ) );
        }
    }

    auto PassRecord::Clear( core::u64 self, core::i32 task ) -> void {
        auto &declared{ RequireTask( RequirePass( self ), task ) };
        declared.mCommands.clear();
        declared.mMemory.Clear();
    }

    static auto SetPassResource( core::u64 handle, eastl::string_view name, core::i32 kind, core::i32 index ) -> void {
        auto &shader{ RequireShader( handle ) };
        CheckName( shader, name );
        shader.mParameters.SetPassResource( name, MakePassResource( kind, index ) );
    }

    auto PassRecord::SetComputeResource( core::u64 shader, eastl::string_view name, core::i32 kind, core::i32 index ) -> void {
        SetPassResource( shader, name, kind, index );
    }

    auto PassRecord::SetMaterialResource( core::u64 material, eastl::string_view name, core::i32 kind, core::i32 index ) -> void {
        SetPassResource( material, name, kind, index );
    }

    // A resource that the task didn't declare: the graph would neither wait for it nor bring it into the right state.
    static auto CheckDeclared( const ShaderResource &shader, const UserPass &pass, const UserPassTask &task, const UserCallParameters &parameters ) -> bool {
        for ( const auto &use: task.mMemory.GetUses( parameters ) ) {
            const bool declared{ eastl::any_of( task.mUses.begin(), task.mUses.end(), [&]( const UserPassUse &known ) {
                const bool isSame{ use.mPassResource ? !known.mBuffer && !known.mTexture && known.mResource == *use.mPassResource : known.mBuffer == use.mBuffer && known.mTexture == use.mTexture };
                return isSame && ( known.mAccess == UserPassAccess::eWrite ) == use.mWrites && known.mAccess != UserPassAccess::eTarget && known.mAccess != UserPassAccess::eDepth;
            } ) };

            if ( !declared ) {
                Report( string::Format( "The task '{}' of the pass '{}' runs '{}', which {} a resource that the task doesn't declare ( Reads, Writes ).",
                    task.mName.c_str(), pass.mName.c_str(), shader.mPath.c_str(), use.mWrites ? "writes" : "reads" ) );
                return false;
            }
        }

        return true;
    }

    static auto AddCommand( core::u64 self, core::i32 task, ShaderResource &shader, UserPassCommand command, eastl::string_view call ) -> void {
        auto &pass{ RequirePass( self ) };
        auto &declared{ RequireTask( pass, task ) };

        if ( Pack( shader, declared.mMemory, command.mParameters, call ) && CheckDeclared( shader, pass, declared, command.mParameters ) ) {
            declared.mCommands.push_back( eastl::move( command ) );
        }
    }

    auto PassRecord::Dispatch( core::u64 self, core::i32 task, core::u64 shader, eastl::string_view entryPoint, core::i32 threadsX, core::i32 threadsY, core::i32 threadsZ ) -> void {
        auto &resource{ RequireShader( shader ) };
        const auto *entry{ IsRunnable( resource ) ? FindComputeEntry( resource, entryPoint ) : nullptr };

        if ( !entry ) {
            return;
        }

        AddCommand( self, task, resource, UserPassCommand{
            .mKind = UserPassCommand::Kind::eDispatch,
            .mPipeline = resource.mShader->GetComputePipeline( entryPoint ),
            .mGroups = GetGroups( *entry, threadsX, threadsY, threadsZ ),
        }, entryPoint );
    }

    auto PassRecord::DispatchPixels( core::u64 self, core::i32 task, core::u64 shader, eastl::string_view entryPoint, core::i32 kind, core::i32 index ) -> void {
        auto &resource{ RequireShader( shader ) };
        const auto *entry{ IsRunnable( resource ) ? FindComputeEntry( resource, entryPoint ) : nullptr };

        if ( !entry ) {
            return;
        }

        AddCommand( self, task, resource, UserPassCommand{
            .mKind = UserPassCommand::Kind::eDispatchPixels,
            .mPipeline = resource.mShader->GetComputePipeline( entryPoint ),
            .mGroupSize = entry->mGroupSize,
            .mPixels = MakePassResource( kind, index ),
        }, entryPoint );
    }

    auto PassRecord::Draw( core::u64 self, core::i32 task, core::u64 material, core::i32 vertices, core::i32 instances ) -> void {
        auto &resource{ RequireShader( material ) };

        if ( vertices <= 0 || instances <= 0 || !IsRunnable( resource ) ) {
            return;
        }

        AddCommand( self, task, resource, UserPassCommand{
            .mKind = UserPassCommand::Kind::eDraw,
            .mShader = resource.mShader,
            .mShaderRevision = resource.mShader->GetRevision(),
            .mState = resource.mState,
            .mVertexCount = static_cast<core::u32>( vertices ),
            .mInstanceCount = static_cast<core::u32>( instances ),
        }, "drawing" );
    }
}// namespace mikoto::scripting::api

namespace mikoto::scripting {

    auto ScriptGraphics::BeginUpdate( scene::World &world ) -> void {
        if ( auto *shaders{ world.GetRenderState()->FindExtension<renderer::UserShaderWorld>() } ) {
            shaders->BeginUpdate( ScriptContext::GetClock().mElapsed, world.GetTime().mDelta );
        }
    }

    auto ScriptGraphics::EndSession( scene::World &world ) -> void {
        core::u32 buffers{};
        core::u32 textures{};

        for ( core::u32 index{}; index < api::sSlots.size(); ++index ) {
            const auto &slot{ api::sSlots[index] };

            if ( slot.mWorld == &world ) {
                buffers += eastl::holds_alternative<api::BufferResource>( slot.mResource ) ? 1 : 0;
                textures += eastl::holds_alternative<api::TextureResource>( slot.mResource ) ? 1 : 0;
                api::FreeSlot( index );
            }
        }

        if ( auto *shaders{ world.GetRenderState()->FindExtension<renderer::UserShaderWorld>() } ) {
            shaders->Clear();
        }

        // Mistakes are said again in the next Play.
        api::sReported.clear();
        api::sMeshes.clear();

        if ( buffers + textures != 0 ) {
            api::Report( string::Format( "Scripts ended without disposing of {} graphics buffers and {} render textures. They are gone now; call Dispose in OnDestroy so that they don't pile up while the game runs.", buffers, textures ),
                engine::ConsoleLogLevel::eWarning );
        }
    }
}// namespace mikoto::scripting
