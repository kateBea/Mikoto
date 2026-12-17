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
#include <EASTL/numeric_limits.h>

#include <glm/gtc/type_ptr.hpp>

#include <RmlUi/Core/DecorationTypes.h>
#include <RmlUi/Core/Dictionary.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Math.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Memory/BufferSpan.hh>

#include <Assets/AssetRegistryService.hh>

#include <Renderer/Rhi/Utility.hh>

#include <Ui/RmlInterfaces.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    // Released textures wait this many frames: frames in flight may still sample them.
    static constexpr u64 kTextureReleaseDelay{ 4 };

    // RmlUi colours are bytes; gradient stops are floats in 0..1.
    static constexpr f32 kColorByteScale{ 1.0f / 255.0f };

    // RGBA bytes into one word, red lowest, as the shader unpacks it ( unpackUnorm4x8 ).
    static auto PackColor( const Rml::ColourbPremultiplied color ) -> u32 {
        return u32{ color.red } | ( u32{ color.green } << 8 ) | ( u32{ color.blue } << 16 ) | ( u32{ color.alpha } << 24 );
    }

    static auto Intersect( const glm::ivec4 &a, const glm::ivec4 &b ) -> glm::ivec4 {
        return { eastl::max( a.x, b.x ), eastl::max( a.y, b.y ), eastl::min( a.z, b.z ), eastl::min( a.w, b.w ) };
    }

    static auto ToHandle( const u32 slot ) -> uintptr_t {
        return static_cast<uintptr_t>( slot ) + 1;
    }

    static auto ToSlot( const uintptr_t handle ) -> u32 {
        return static_cast<u32>( handle - 1 );
    }

    RmlRenderInterface::RmlRenderInterface( renderer::rhi::IGpuDevice *device )
        : mDevice{ device } {
    }

    RmlRenderInterface::~RmlRenderInterface() {
        Clear();
    }

    template<typename T>
    auto RmlRenderInterface::Allocate( eastl::vector<T> &slots, eastl::vector<u32> &free ) -> u32 {
        if ( !free.empty() ) {
            const auto slot{ free.back() };
            free.pop_back();
            slots[slot] = T{};
            return slot;
        }

        slots.emplace_back();
        return as<u32>( slots.size() - 1 );
    }

    auto RmlRenderInterface::BeginTarget( UiDrawList &list, const uint2 size ) -> void {
        list.Clear();
        list.mSize = size;

        mList = &list;
        mSize = size;
        ++mPass;

        mTransform = float4x4{ 1.0f };
        mScissorEnabled = false;
        mClipEnabled = false;
    }

    auto RmlRenderInterface::EndTarget() -> void {
        mList = nullptr;
    }

    auto RmlRenderInterface::CollectReleased( const u64 frameIndex ) -> void {
        mFrame = frameIndex;

        eastl::erase_if( mReleased, [frameIndex]( const ReleasedTexture &released ) {
            return released.mFrame + kTextureReleaseDelay <= frameIndex;
        } );
    }

    auto RmlRenderInterface::Clear() -> void {
        mGeometries.clear();
        mFreeGeometries.clear();
        mTextures.clear();
        mFreeTextures.clear();
        mGradients.clear();
        mFreeGradients.clear();
        mReleased.clear();
    }

    auto RmlRenderInterface::CompileGeometry( const Rml::Span<const Rml::Vertex> vertices, const Rml::Span<const int> indices ) -> Rml::CompiledGeometryHandle {
        const auto slot{ Allocate( mGeometries, mFreeGeometries ) };
        auto &geometry{ mGeometries[slot] };

        geometry.mVertices.reserve( vertices.size() );

        for ( const auto &vertex: vertices ) {
            geometry.mVertices.push_back( UiVertex{
                .mPositionUv = { vertex.position.x, vertex.position.y, vertex.tex_coord.x, vertex.tex_coord.y },
                .mColor = PackColor( vertex.colour ),
            } );
        }

        geometry.mIndices.assign( indices.begin(), indices.end() );
        return ToHandle( slot );
    }

    auto RmlRenderInterface::ReleaseGeometry( const Rml::CompiledGeometryHandle handle ) -> void {
        const auto slot{ ToSlot( handle ) };
        mGeometries[slot] = {};
        mFreeGeometries.push_back( slot );
    }

    // Copies a geometry into the list once per pass; later draws of it reuse the copy.
    auto RmlRenderInterface::RecordGeometry( const Rml::CompiledGeometryHandle handle ) -> Geometry * {
        if ( !mList || handle == 0 ) {
            return nullptr;
        }

        auto &geometry{ mGeometries[ToSlot( handle )] };

        if ( geometry.mRecordedPass != mPass ) {
            geometry.mRecordedPass = mPass;
            geometry.mFirstVertex = as<u32>( mList->mVertices.size() );
            geometry.mFirstIndex = as<u32>( mList->mIndices.size() );

            mList->mVertices.insert( mList->mVertices.end(), geometry.mVertices.begin(), geometry.mVertices.end() );
            mList->mIndices.insert( mList->mIndices.end(), geometry.mIndices.begin(), geometry.mIndices.end() );
        }

        return &geometry;
    }

    auto RmlRenderInterface::RecordTexture( const Rml::TextureHandle handle ) -> u32 {
        if ( !mList || handle == 0 ) {
            return kUiInvalidIndex;
        }

        auto &texture{ mTextures[ToSlot( handle )] };

        if ( !texture.mTexture ) {
            return kUiInvalidIndex;
        }

        if ( texture.mRecordedPass != mPass ) {
            texture.mRecordedPass = mPass;
            texture.mListIndex = as<u32>( mList->mTextures.size() );
            mList->mTextures.push_back( UiTextureRef{ .mTexture = texture.mTexture, .mFlags = texture.mFlags } );
        }

        return texture.mListIndex;
    }

    // The scissor a draw uses: RmlUi's scissor, narrowed by the clip mask's bounds, kept on the target.
    auto RmlRenderInterface::CurrentScissor() const -> UiDrawCommand {
        glm::ivec4 rect{ 0, 0, static_cast<i32>( mSize.x ), static_cast<i32>( mSize.y ) };

        if ( mScissorEnabled ) {
            rect = Intersect( rect, mScissor );
        }

        if ( mClipEnabled ) {
            rect = Intersect( rect, mClip );
        }

        rect.z = eastl::max( rect.z, rect.x );
        rect.w = eastl::max( rect.w, rect.y );

        return UiDrawCommand{
            .mScissor = uint4{ rect },
            .mScissorEnabled = mScissorEnabled || mClipEnabled,
        };
    }

    auto RmlRenderInterface::PushCommand( Geometry &geometry, const Rml::Vector2f translation, const u32 texture, const u32 gradient ) -> void {
        if ( geometry.mIndices.empty() ) {
            return;
        }

        auto command{ CurrentScissor() };

        // Nothing of it can show.
        if ( command.mScissor.z == command.mScissor.x || command.mScissor.w == command.mScissor.y ) {
            return;
        }

        command.mTransform = mTransform;
        command.mTranslation = { translation.x, translation.y };
        command.mFirstIndex = geometry.mFirstIndex;
        command.mIndexCount = as<u32>( geometry.mIndices.size() );
        command.mFirstVertex = geometry.mFirstVertex;
        command.mTexture = texture;
        command.mGradient = gradient;

        mList->mCommands.push_back( command );
    }

    auto RmlRenderInterface::RenderGeometry( const Rml::CompiledGeometryHandle handle, const Rml::Vector2f translation, const Rml::TextureHandle texture ) -> void {
        if ( auto *geometry{ RecordGeometry( handle ) } ) {
            PushCommand( *geometry, translation, RecordTexture( texture ), kUiInvalidIndex );
        }
    }

    auto RmlRenderInterface::LoadTexture( Rml::Vector2i &dimensions, const Rml::String &source ) -> Rml::TextureHandle {
        MKT_BEGIN_PROFILER();

        const auto path{ RmlFileInterface::Resolve( source ) };
        auto handle{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( filesystem::Path{ path.c_str() }, renderer::rhi::TextureDimension::eTexture2D ) };
        const auto texture{ handle ? handle.Get() : Ref<asset::Texture>{} };

        if ( !texture || !texture->GetResource() ) {
            MKT_CORE_LOGGER_WARN( "UI: could not load the image '{}'.", source.c_str() );
            return {};
        }

        dimensions = Rml::Vector2i{ static_cast<int>( texture->GetWidth() ), static_cast<int>( texture->GetHeight() ) };

        // Images are straight alpha; sRGB ones sample as linear and are encoded back to display values.
        const auto srgb{ renderer::rhi::GetFormatInfo( texture->GetFormat() ).mIsSRGB };

        const auto slot{ Allocate( mTextures, mFreeTextures ) };
        mTextures[slot] = Texture{
            .mTexture = texture->GetResource(),
            .mAsset = eastl::move( handle ),
            .mFlags = kUiTexturePremultiply | ( srgb ? kUiTextureSrgb : 0u ),
        };

        return ToHandle( slot );
    }

    auto RmlRenderInterface::GenerateTexture( const Rml::Span<const Rml::byte> source, const Rml::Vector2i dimensions ) -> Rml::TextureHandle {
        MKT_BEGIN_PROFILER();

        if ( !mDevice || source.empty() || dimensions.x <= 0 || dimensions.y <= 0 ) {
            return {};
        }

        // Font glyphs and baked decorators: RGBA8, already premultiplied, in display values.
        auto texture{ mDevice->CreateTexture( renderer::rhi::TextureCreateDescription{}
                .SetWidth( static_cast<u32>( dimensions.x ) )
                .SetHeight( static_cast<u32>( dimensions.y ) )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::CopyDest | renderer::rhi::TextureUsageFlagsBits::ShaderResource )
                .SetBufferData( memory::BufferSpanHandle::New( source.data(), source.size() ) )
                .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) ) };

        if ( !texture ) {
            return {};
        }

        const auto slot{ Allocate( mTextures, mFreeTextures ) };
        mTextures[slot] = Texture{ .mTexture = eastl::move( texture ) };
        return ToHandle( slot );
    }

    auto RmlRenderInterface::ReleaseTexture( const Rml::TextureHandle handle ) -> void {
        const auto slot{ ToSlot( handle ) };
        auto &texture{ mTextures[slot] };

        mReleased.push_back( ReleasedTexture{
            .mTexture = eastl::move( texture.mTexture ),
            .mAsset = eastl::move( texture.mAsset ),
            .mFrame = mFrame,
        } );

        texture = {};
        mFreeTextures.push_back( slot );
    }

    auto RmlRenderInterface::EnableScissorRegion( const bool enable ) -> void {
        mScissorEnabled = enable;
    }

    auto RmlRenderInterface::SetScissorRegion( const Rml::Rectanglei region ) -> void {
        mScissor = { region.Left(), region.Top(), region.Right(), region.Bottom() };
    }

    auto RmlRenderInterface::EnableClipMask( const bool enable ) -> void {
        mClipEnabled = enable;

        if ( enable ) {
            mClip = { 0, 0, static_cast<i32>( mSize.x ), static_cast<i32>( mSize.y ) };
        }
    }

    // The mask's pixels, under the current transform, bound a rectangle draws are clipped to:
    // exact for the usual rectangles, the bounding box for rounded or transformed masks.
    auto RmlRenderInterface::RenderToClipMask( const Rml::ClipMaskOperation operation, const Rml::CompiledGeometryHandle handle, const Rml::Vector2f translation ) -> void {
        if ( handle == 0 ) {
            return;
        }

        const auto &geometry{ mGeometries[ToSlot( handle )] };

        float2 minimum{ eastl::numeric_limits<f32>::max() };
        float2 maximum{ eastl::numeric_limits<f32>::lowest() };

        for ( const auto &vertex: geometry.mVertices ) {
            const auto point{ mTransform * float4{ float2{ vertex.mPositionUv } + float2{ translation.x, translation.y }, 0.0f, 1.0f } };
            const auto pixel{ float2{ point } / eastl::max( point.w, eastl::numeric_limits<f32>::epsilon() ) };

            minimum = glm::min( minimum, pixel );
            maximum = glm::max( maximum, pixel );
        }

        const glm::ivec4 bounds{ glm::floor( minimum ), glm::ceil( maximum ) };

        switch ( operation ) {
            case Rml::ClipMaskOperation::Set:
                mClip = bounds;
                break;

            case Rml::ClipMaskOperation::Intersect:
                mClip = Intersect( mClip, bounds );
                break;

            // Drawing outside a shape needs a stencil: the whole target stays drawable.
            case Rml::ClipMaskOperation::SetInverse:
                mClip = { 0, 0, static_cast<i32>( mSize.x ), static_cast<i32>( mSize.y ) };
                break;
        }
    }

    auto RmlRenderInterface::SetTransform( const Rml::Matrix4f *transform ) -> void {
        // Both store columns: the floats copy across as they are.
        mTransform = transform ? glm::make_mat4( transform->data() ) : float4x4{ 1.0f };
    }

    auto RmlRenderInterface::CompileShader( const Rml::String &name, const Rml::Dictionary &parameters ) -> Rml::CompiledShaderHandle {
        UiGradient gradient{};
        const auto repeating{ Rml::Get( parameters, "repeating", false ) };

        // Parameters as RmlUi's decorators give them, the same as its GL3 backend reads them.
        if ( name == "linear-gradient" ) {
            const auto start{ Rml::Get( parameters, "p0", Rml::Vector2f{ 0.0f } ) };
            const auto end{ Rml::Get( parameters, "p1", Rml::Vector2f{ 0.0f } ) };

            gradient.mFunction = static_cast<u32>( repeating ? UiGradientFunction::eRepeatingLinear : UiGradientFunction::eLinear );
            gradient.mPoints = { start.x, start.y, end.x - start.x, end.y - start.y };
        }
        else if ( name == "radial-gradient" ) {
            const auto center{ Rml::Get( parameters, "center", Rml::Vector2f{ 0.0f } ) };
            const auto radius{ Rml::Get( parameters, "radius", Rml::Vector2f{ 1.0f } ) };

            gradient.mFunction = static_cast<u32>( repeating ? UiGradientFunction::eRepeatingRadial : UiGradientFunction::eRadial );
            gradient.mPoints = { center.x, center.y, 1.0f / radius.x, 1.0f / radius.y };
        }
        else if ( name == "conic-gradient" ) {
            const auto center{ Rml::Get( parameters, "center", Rml::Vector2f{ 0.0f } ) };
            const auto angle{ Rml::Get( parameters, "angle", 0.0f ) };

            gradient.mFunction = static_cast<u32>( repeating ? UiGradientFunction::eRepeatingConic : UiGradientFunction::eConic );
            gradient.mPoints = { center.x, center.y, Rml::Math::Cos( angle ), Rml::Math::Sin( angle ) };
        }
        else {
            Rml::Log::Message( Rml::Log::LT_WARNING, "UI: the shader '%s' is not supported.", name.c_str() );
            return {};
        }

        if ( const auto found{ parameters.find( "color_stop_list" ) }; found != parameters.end() && found->second.GetType() == Rml::Variant::COLORSTOPLIST ) {
            const auto &stops{ found->second.GetReference<Rml::ColorStopList>() };
            gradient.mStopCount = eastl::min( as<u32>( stops.size() ), kUiMaxGradientStops );

            for ( u32 index{}; index < gradient.mStopCount; ++index ) {
                const auto &stop{ stops[index] };
                gradient.mStopColors[index] = float4{ stop.color.red, stop.color.green, stop.color.blue, stop.color.alpha } * kColorByteScale;
                gradient.mStopPositions[index / 4][index % 4] = stop.position.number;
            }
        }

        if ( gradient.mStopCount == 0 ) {
            return {};
        }

        const auto slot{ Allocate( mGradients, mFreeGradients ) };
        mGradients[slot] = gradient;
        return ToHandle( slot );
    }

    auto RmlRenderInterface::RenderShader( const Rml::CompiledShaderHandle shader, const Rml::CompiledGeometryHandle handle, const Rml::Vector2f translation, const Rml::TextureHandle ) -> void {
        if ( shader == 0 ) {
            return;
        }

        auto *geometry{ RecordGeometry( handle ) };

        if ( !geometry ) {
            return;
        }

        const auto gradient{ as<u32>( mList->mGradients.size() ) };
        mList->mGradients.push_back( mGradients[ToSlot( shader )] );

        PushCommand( *geometry, translation, kUiInvalidIndex, gradient );
    }

    auto RmlRenderInterface::ReleaseShader( const Rml::CompiledShaderHandle shader ) -> void {
        const auto slot{ ToSlot( shader ) };
        mFreeGradients.push_back( slot );
    }

}// namespace mikoto::ui
