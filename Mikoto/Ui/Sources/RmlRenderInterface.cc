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
#include <EASTL/optional.h>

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

    // Layers are BGRA8, as the image they are composited on.
    static constexpr usize kLayerTexelBytes{ 4 };

    static auto ToHandle( const u32 slot ) -> uintptr_t {
        return static_cast<uintptr_t>( slot ) + 1;
    }

    static auto ToSlot( const uintptr_t handle ) -> u32 {
        return static_cast<u32>( handle - 1 );
    }

    RmlRenderInterface::RmlRenderInterface( renderer::rhi::IGpuDevice *device )
        : mDevice{ device } {
        if ( mDevice ) {
            mUploads = eastl::make_unique<asset::TextureUploader>( *mDevice );
        }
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
        mClipLevel = 0;
        mLayers.clear();
    }

    auto RmlRenderInterface::EndTarget() -> void {
        mList = nullptr;
        SubmitUploads();
    }

    auto RmlRenderInterface::SubmitUploads() -> void {
        if ( mUploads ) {
            mUploads->Submit();
        }
    }

    auto RmlRenderInterface::CollectReleased( const u64 frameIndex ) -> void {
        mFrame = frameIndex;

        // Of documents that were updated but not drawn.
        SubmitUploads();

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
        mFilters.clear();
        mFreeFilters.clear();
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
            mList->mTextures.push_back( UiTextureRef{
                .mTexture = texture.mTexture,
                .mFlags = texture.mFlags,
                .mSavedLayer = texture.mSavedLayer,
            } );
        }

        return texture.mListIndex;
    }

    // The scissor a draw uses: RmlUi's, narrowed by the clip mask's bounds, kept on the target.
    auto RmlRenderInterface::CurrentState() const -> UiDrawCommand {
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
            .mClipLevel = mClipEnabled ? mClipLevel : 0,
        };
    }

    static auto IsClippedAway( const UiDrawCommand &command ) -> bool {
        return command.mScissor.z == command.mScissor.x || command.mScissor.w == command.mScissor.y;
    }

    auto RmlRenderInterface::PushCommand( const UiCommandKind kind ) -> UiDrawCommand & {
        auto &command{ mList->mCommands.emplace_back( CurrentState() ) };
        command.mKind = kind;

        return command;
    }

    // The triangles a command draws, under the current transform.
    auto RmlRenderInterface::SetGeometry( UiDrawCommand &command, const Geometry &geometry, const Rml::Vector2f translation ) const -> void {
        command.mTransform = mTransform;
        command.mTranslation = { translation.x, translation.y };
        command.mFirstIndex = geometry.mFirstIndex;
        command.mIndexCount = as<u32>( geometry.mIndices.size() );
        command.mFirstVertex = geometry.mFirstVertex;
    }

    auto RmlRenderInterface::PushDraw( const Geometry &geometry, const Rml::Vector2f translation, const u32 texture, const u32 gradient ) -> void {
        // Nothing of it can show.
        if ( geometry.mIndices.empty() || IsClippedAway( CurrentState() ) ) {
            return;
        }

        auto &command{ PushCommand( UiCommandKind::eDraw ) };
        SetGeometry( command, geometry, translation );
        command.mTexture = texture;
        command.mGradient = gradient;
    }

    auto RmlRenderInterface::RenderGeometry( const Rml::CompiledGeometryHandle handle, const Rml::Vector2f translation, const Rml::TextureHandle texture ) -> void {
        if ( auto *geometry{ RecordGeometry( handle ) } ) {
            PushDraw( *geometry, translation, RecordTexture( texture ), kUiInvalidIndex );
        }
    }

    auto RmlRenderInterface::LoadTexture( Rml::Vector2i &dimensions, const Rml::String &source ) -> Rml::TextureHandle {
        MKT_BEGIN_PROFILER();

        const auto path{ RmlFileInterface::Resolve( source ) };
        auto handle{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( filesystem::Path{ path.c_str() }, renderer::rhi::TextureDimension::eTexture2D ) };
        const auto texture{ handle ? handle.Get() : Ref<asset::Texture>{} };

        if ( !texture || !texture->GetResource() ) {
            MKT_CORE_LOGGER_ERROR( "UI: could not load the image '{}'.", source.c_str() );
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
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest )
                .SetFormat( renderer::rhi::Format::eRGBA8_UNORM ) ) };

        if ( !texture ) {
            return {};
        }

        mUploads->Write( texture, source.data(), source.size() );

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
        mClipLevel = 0;

        if ( enable ) {
            mClip = { 0, 0, static_cast<i32>( mSize.x ), static_cast<i32>( mSize.y ) };
        }
    }

    // The shape is drawn into the clip mask. Its bounds also narrow the rectangle draws are clipped
    // to: exact for upright rectangles, and it saves pixels for any other shape.
    auto RmlRenderInterface::RenderToClipMask( const Rml::ClipMaskOperation operation, const Rml::CompiledGeometryHandle handle, const Rml::Vector2f translation ) -> void {
        const auto *geometry{ RecordGeometry( handle ) };

        if ( !geometry ) {
            return;
        }

        float2 minimum{ eastl::numeric_limits<f32>::max() };
        float2 maximum{ eastl::numeric_limits<f32>::lowest() };

        for ( const auto &vertex: geometry->mVertices ) {
            const auto point{ mTransform * float4{ float2{ vertex.mPositionUv } + float2{ translation.x, translation.y }, 0.0f, 1.0f } };
            const auto pixel{ float2{ point } / eastl::max( point.w, eastl::numeric_limits<f32>::epsilon() ) };

            minimum = glm::min( minimum, pixel );
            maximum = glm::max( maximum, pixel );
        }

        const glm::ivec4 bounds{ glm::floor( minimum ), glm::ceil( maximum ) };
        UiClipOperation clip{};

        switch ( operation ) {
            case Rml::ClipMaskOperation::Set:
                clip = UiClipOperation::eSet;
                mClip = bounds;
                mClipLevel = 1;
                break;

            case Rml::ClipMaskOperation::SetInverse:
                clip = UiClipOperation::eSetInverse;
                mClip = { 0, 0, static_cast<i32>( mSize.x ), static_cast<i32>( mSize.y ) };
                mClipLevel = 1;
                break;

            // Every shape adds one where it covers: a pixel all of them cover reaches the level.
            case Rml::ClipMaskOperation::Intersect:
                clip = UiClipOperation::eIntersect;
                mClip = Intersect( mClip, bounds );
                ++mClipLevel;
                break;
        }

        // The mask outlives the scissor it is drawn under, so it is drawn whole.
        auto &command{ PushCommand( UiCommandKind::eClipMask ) };
        SetGeometry( command, *geometry, translation );
        command.mScissor = { 0, 0, mSize.x, mSize.y };
        command.mClipOperation = clip;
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

        PushDraw( *geometry, translation, kUiInvalidIndex, gradient );
    }

    auto RmlRenderInterface::ReleaseShader( const Rml::CompiledShaderHandle shader ) -> void {
        const auto slot{ ToSlot( shader ) };
        mFreeGradients.push_back( slot );
    }

    // ---------------------------------------------------------------------------------------------
    // Layers
    // ---------------------------------------------------------------------------------------------

    auto RmlRenderInterface::PushLayer() -> Rml::LayerHandle {
        if ( !mList ) {
            return {};
        }

        mLayers.push_back( Layer{ .mFirstCommand = mList->mCommands.size() } );
        PushCommand( UiCommandKind::ePushLayer );

        // The image is layer 0.
        return mLayers.size();
    }

    auto RmlRenderInterface::PopLayer() -> void {
        if ( !mList || mLayers.empty() ) {
            return;
        }

        if ( !mLayers.back().mSaved ) {
            PushCommand( UiCommandKind::ePopLayer );
        }

        mLayers.pop_back();
    }

    auto RmlRenderInterface::CompositeLayers( const Rml::LayerHandle source, const Rml::LayerHandle destination, const Rml::BlendMode blend,
        const Rml::Span<const Rml::CompiledFilterHandle> filters ) -> void {
        if ( !mList || IsClippedAway( CurrentState() ) ) {
            return;
        }

        UiComposite composite{
            .mSource = as<u32>( source ),
            .mDestination = as<u32>( destination ),
            .mFirstFilter = as<u32>( mList->mFilters.size() ),
            .mReplace = blend == Rml::BlendMode::Replace,
        };

        for ( const auto handle: filters ) {
            const auto &filter{ mFilters[ToSlot( handle )] };

            // Colour filters in a row are one matrix: the later one applies to the earlier's result.
            if ( filter.mKind == UiFilterKind::eColor && composite.mFilterCount > 0 && mList->mFilters.back().mKind == UiFilterKind::eColor ) {
                mList->mFilters.back().mMatrix = filter.mMatrix * mList->mFilters.back().mMatrix;
                continue;
            }

            mList->mFilters.push_back( filter );
            ++composite.mFilterCount;
        }

        PushCommand( UiCommandKind::eComposite ).mComposite = as<u32>( mList->mComposites.size() );
        mList->mComposites.push_back( composite );
    }

    auto RmlRenderInterface::SaveLayerAsMaskImage() -> Rml::CompiledFilterHandle {
        if ( !mList || mLayers.empty() ) {
            return {};
        }

        mList->mCommands[mLayers.back().mFirstCommand].mMaskLayer = true;
        PushCommand( UiCommandKind::eSaveMask );

        const auto slot{ Allocate( mFilters, mFreeFilters ) };
        mFilters[slot] = UiFilter{ .mKind = UiFilterKind::eMaskImage };
        return ToHandle( slot );
    }

    // RmlUi keeps the texture for as long as the element looks the same, so its draws can't be part
    // of this frame's list: that one may never be shown. They become a list of their own, which the
    // first view to show the texture runs.
    auto RmlRenderInterface::SaveLayerAsTexture() -> Rml::TextureHandle {
        MKT_BEGIN_PROFILER();

        if ( !mDevice || !mList || mLayers.empty() ) {
            return {};
        }

        const auto region{ CurrentState().mScissor };
        const uint2 size{ region.z - region.x, region.w - region.y };

        if ( size.x == 0 || size.y == 0 ) {
            return {};
        }

        // Transparent until it is drawn. The format is the layers', so they can be copied to it.
        const eastl::vector<ubyte> transparent( usize{ size.x } * size.y * kLayerTexelBytes, ubyte{} );
        auto texture{ mDevice->CreateTexture( renderer::rhi::TextureCreateDescription{}
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest )
                .SetFormat( renderer::rhi::Format::eBGRA8_UNORM ) ) };

        if ( !texture ) {
            return {};
        }

        mUploads->Write( texture, transparent.data(), transparent.size() );

        PushCommand( UiCommandKind::eSaveTexture );

        auto saved{ eastl::make_shared<UiSavedLayer>() };
        saved->mTexture = texture;
        ExtractLayer( saved->mList );
        mLayers.back().mSaved = true;

        const auto slot{ Allocate( mTextures, mFreeTextures ) };
        mTextures[slot] = Texture{ .mTexture = eastl::move( texture ), .mSavedLayer = eastl::move( saved ) };
        return ToHandle( slot );
    }

    auto RmlRenderInterface::ExtractLayer( UiDrawList &list ) -> void {
        const auto first{ mLayers.back().mFirstCommand };
        const auto layersBelow{ as<u32>( mLayers.size() - 1 ) };
        list.mSize = mSize;

        for ( auto index{ first }; index < mList->mCommands.size(); ++index ) {
            auto command{ mList->mCommands[index] };

            if ( command.mKind == UiCommandKind::eDraw || command.mKind == UiCommandKind::eClipMask ) {
                // Indices count from the geometry's first vertex, so the vertices up to the largest are its own.
                const auto *indices{ mList->mIndices.data() + command.mFirstIndex };
                const auto vertexCount{ *eastl::max_element( indices, indices + command.mIndexCount ) + 1 };
                const auto *vertices{ mList->mVertices.data() + command.mFirstVertex };

                command.mFirstIndex = as<u32>( list.mIndices.size() );
                command.mFirstVertex = as<u32>( list.mVertices.size() );
                list.mIndices.insert( list.mIndices.end(), indices, indices + command.mIndexCount );
                list.mVertices.insert( list.mVertices.end(), vertices, vertices + vertexCount );
            }

            if ( command.mTexture != kUiInvalidIndex ) {
                list.mTextures.push_back( mList->mTextures[command.mTexture] );
                command.mTexture = as<u32>( list.mTextures.size() - 1 );
            }

            if ( command.mGradient != kUiInvalidIndex ) {
                list.mGradients.push_back( mList->mGradients[command.mGradient] );
                command.mGradient = as<u32>( list.mGradients.size() - 1 );
            }

            if ( command.mComposite != kUiInvalidIndex ) {
                auto composite{ mList->mComposites[command.mComposite] };
                const auto filters{ mList->mFilters.begin() + composite.mFirstFilter };

                composite.mSource -= layersBelow;
                composite.mDestination -= layersBelow;
                composite.mFirstFilter = as<u32>( list.mFilters.size() );
                list.mFilters.insert( list.mFilters.end(), filters, filters + composite.mFilterCount );
                list.mComposites.push_back( composite );
                command.mComposite = as<u32>( list.mComposites.size() - 1 );
            }

            list.mCommands.push_back( command );
        }

        mList->mCommands.resize( first );
    }

    // ---------------------------------------------------------------------------------------------
    // Filters
    // ---------------------------------------------------------------------------------------------

    // A colour matrix from its rows, acting on red, green, blue and alpha.
    static auto FromRows( const float4 &red, const float4 &green, const float4 &blue ) -> float4x4 {
        return glm::transpose( float4x4{ red, green, blue, float4{ 0.0f, 0.0f, 0.0f, 1.0f } } );
    }

    // CSS colour filters as matrices ( Filter Effects Module Level 1,
    // https://www.w3.org/TR/filter-effects-1/#ShorthandEquivalents ). The fourth column is a
    // constant, which a premultiplied colour takes times its alpha.
    static auto MakeColorMatrix( const eastl::string_view name, const f32 value ) -> eastl::optional<float4x4> {
        const auto rest{ 1.0f - value };

        if ( name == "opacity" ) {
            return float4x4{ value };
        }

        if ( name == "brightness" ) {
            return FromRows( { value, 0, 0, 0 }, { 0, value, 0, 0 }, { 0, 0, value, 0 } );
        }

        if ( name == "contrast" ) {
            const auto grey{ 0.5f * rest };
            return FromRows( { value, 0, 0, grey }, { 0, value, 0, grey }, { 0, 0, value, grey } );
        }

        if ( name == "invert" ) {
            const auto amount{ glm::clamp( value, 0.0f, 1.0f ) };
            const auto scale{ 1.0f - 2.0f * amount };
            return FromRows( { scale, 0, 0, amount }, { 0, scale, 0, amount }, { 0, 0, scale, amount } );
        }

        if ( name == "grayscale" ) {
            const auto luminance{ value * float3{ 0.2126f, 0.7152f, 0.0722f } };
            return FromRows( { luminance.x + rest, luminance.y, luminance.z, 0 },
                { luminance.x, luminance.y + rest, luminance.z, 0 },
                { luminance.x, luminance.y, luminance.z + rest, 0 } );
        }

        if ( name == "sepia" ) {
            const auto red{ value * float3{ 0.393f, 0.769f, 0.189f } };
            const auto green{ value * float3{ 0.349f, 0.686f, 0.168f } };
            const auto blue{ value * float3{ 0.272f, 0.534f, 0.131f } };
            return FromRows( { red.x + rest, red.y, red.z, 0 }, { green.x, green.y + rest, green.z, 0 }, { blue.x, blue.y, blue.z + rest, 0 } );
        }

        if ( name == "hue-rotate" ) {
            const auto s{ glm::sin( value ) };
            const auto c{ glm::cos( value ) };
            return FromRows( { 0.213f + 0.787f * c - 0.213f * s, 0.715f - 0.715f * c - 0.715f * s, 0.072f - 0.072f * c + 0.928f * s, 0 },
                { 0.213f - 0.213f * c + 0.143f * s, 0.715f + 0.285f * c + 0.140f * s, 0.072f - 0.072f * c - 0.283f * s, 0 },
                { 0.213f - 0.213f * c - 0.787f * s, 0.715f - 0.715f * c + 0.715f * s, 0.072f + 0.928f * c + 0.072f * s, 0 } );
        }

        if ( name == "saturate" ) {
            return FromRows( { 0.213f + 0.787f * value, 0.715f - 0.715f * value, 0.072f - 0.072f * value, 0 },
                { 0.213f - 0.213f * value, 0.715f + 0.285f * value, 0.072f - 0.072f * value, 0 },
                { 0.213f - 0.213f * value, 0.715f - 0.715f * value, 0.072f + 0.928f * value, 0 } );
        }

        return eastl::nullopt;
    }

    auto RmlRenderInterface::CompileFilter( const Rml::String &name, const Rml::Dictionary &parameters ) -> Rml::CompiledFilterHandle {
        UiFilter filter{};

        // Parameters as RmlUi's filters give them, the same as its GL3 backend reads them.
        if ( name == "blur" ) {
            filter.mKind = UiFilterKind::eBlur;
            filter.mSigma = Rml::Get( parameters, "sigma", 1.0f );
        }
        else if ( name == "drop-shadow" ) {
            const auto color{ Rml::Get( parameters, "color", Rml::Colourb() ).ToPremultiplied() };
            const auto offset{ Rml::Get( parameters, "offset", Rml::Vector2f{ 0.0f } ) };

            filter.mKind = UiFilterKind::eDropShadow;
            filter.mSigma = Rml::Get( parameters, "sigma", 0.0f );
            filter.mColor = float4{ color.red, color.green, color.blue, color.alpha } * kColorByteScale;
            filter.mOffset = { offset.x, offset.y };
        }
        else if ( const auto matrix{ MakeColorMatrix( { name.data(), name.size() }, Rml::Get( parameters, "value", 1.0f ) ) } ) {
            filter.mMatrix = *matrix;
        }
        else {
            Rml::Log::Message( Rml::Log::LT_WARNING, "UI: the filter '%s' is not supported.", name.c_str() );
            return {};
        }

        const auto slot{ Allocate( mFilters, mFreeFilters ) };
        mFilters[slot] = filter;
        return ToHandle( slot );
    }

    auto RmlRenderInterface::ReleaseFilter( const Rml::CompiledFilterHandle filter ) -> void {
        mFreeFilters.push_back( ToSlot( filter ) );
    }

}// namespace mikoto::ui
