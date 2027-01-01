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

#ifndef MIKOTO_UI_RML_INTERFACES_HH
#define MIKOTO_UI_RML_INTERFACES_HH

#include <chrono>

#include <EASTL/shared_ptr.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/RenderInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Assets/AssetTexture.hh>
#include <Assets/TextureUploader.hh>

#include <Renderer/Rhi/GpuDevice.hh>

#include <Ui/UiTypes.hh>

namespace mikoto::ui {

    /** RmlUi's drawing, recorded rather than drawn: while a target's context renders, every call
     * lands in that target's draw list, which the frame graph's UI pass uploads and replays
     * ( renderer::GameUiReplay ): triangles, clip masks, layers and the filters between them.
     */
    class RmlRenderInterface final : public Rml::RenderInterface {
    public:
        explicit RmlRenderInterface( renderer::rhi::IGpuDevice *device );

        /** Calls until EndTarget record into this list ( cleared first ). */
        auto BeginTarget( UiDrawList &list, core::uint2 size ) -> void;
        auto EndTarget() -> void;

        /** Frees textures RmlUi released once the GPU can no longer be reading them. */
        auto CollectReleased( core::u64 frameIndex ) -> void;

        /** Drops every texture and geometry ( shutdown ). */
        auto Clear() -> void;

        auto ReleaseGeometry( Rml::CompiledGeometryHandle geometry ) -> void override;
        auto CompileGeometry( Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices ) -> Rml::CompiledGeometryHandle override;
        auto RenderGeometry( Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture ) -> void override;

        auto ReleaseTexture( Rml::TextureHandle texture ) -> void override;
        auto LoadTexture( Rml::Vector2i &dimensions, const Rml::String &source ) -> Rml::TextureHandle override;
        auto GenerateTexture( Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions ) -> Rml::TextureHandle override;

        auto EnableScissorRegion( bool enable ) -> void override;
        auto SetScissorRegion( Rml::Rectanglei region ) -> void override;

        auto EnableClipMask( bool enable ) -> void override;
        auto RenderToClipMask( Rml::ClipMaskOperation operation, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation ) -> void override;

        auto SetTransform( const Rml::Matrix4f *transform ) -> void override;

        auto ReleaseShader( Rml::CompiledShaderHandle shader ) -> void override;
        auto CompileShader( const Rml::String &name, const Rml::Dictionary &parameters ) -> Rml::CompiledShaderHandle override;
        auto RenderShader( Rml::CompiledShaderHandle shader, Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture ) -> void override;

        auto PopLayer() -> void override;
        auto PushLayer() -> Rml::LayerHandle override;
        auto SaveLayerAsTexture() -> Rml::TextureHandle override;
        auto SaveLayerAsMaskImage() -> Rml::CompiledFilterHandle override;
        auto CompositeLayers( Rml::LayerHandle source, Rml::LayerHandle destination, Rml::BlendMode blend, Rml::Span<const Rml::CompiledFilterHandle> filters ) -> void override;

        auto ReleaseFilter( Rml::CompiledFilterHandle filter ) -> void override;
        auto CompileFilter( const Rml::String &name, const Rml::Dictionary &parameters ) -> Rml::CompiledFilterHandle override;

        ~RmlRenderInterface() override;

    private:
        // [Internal types]
        struct Geometry {
            eastl::vector<UiVertex> mVertices{};
            eastl::vector<core::u32> mIndices{};
            // Where this frame's list already holds it, so a geometry drawn twice uploads once.
            core::u64 mRecordedPass{};
            core::u32 mFirstVertex{};
            core::u32 mFirstIndex{};
        };

        struct Texture {
            renderer::rhi::TextureHandle mTexture{};
            asset::AssetHandle<asset::Texture> mAsset{};// keeps images from the asset registry loaded
            core::u32 mFlags{};
            eastl::shared_ptr<UiSavedLayer> mSavedLayer{};
            // The draw list's slot for this texture this pass.
            core::u64 mRecordedPass{};
            core::u32 mListIndex{ kUiInvalidIndex };
        };

        // A pushed layer: where its commands start, and whether they left the list for a texture.
        struct Layer {
            core::usize mFirstCommand{};
            bool mSaved{};
        };

        struct ReleasedTexture {
            renderer::rhi::TextureHandle mTexture{};
            asset::AssetHandle<asset::Texture> mAsset{};
            core::u64 mFrame{};
        };

    private:
        // [Internal usage]
        auto SubmitUploads() -> void;
        auto PushCommand( UiCommandKind kind ) -> UiDrawCommand &;
        auto SetGeometry( UiDrawCommand &command, const Geometry &geometry, Rml::Vector2f translation ) const -> void;
        auto PushDraw( const Geometry &geometry, Rml::Vector2f translation, core::u32 texture, core::u32 gradient ) -> void;

        /** Moves the top layer's commands, with all they use, into a list of their own. */
        auto ExtractLayer( UiDrawList &list ) -> void;

        /** The scissor and clip level a draw has now. */
        MKT_NODISCARD auto CurrentState() const -> UiDrawCommand;
        MKT_NODISCARD auto RecordTexture( Rml::TextureHandle texture ) -> core::u32;
        MKT_NODISCARD auto RecordGeometry( Rml::CompiledGeometryHandle geometry ) -> Geometry *;

        template<typename T>
        MKT_NODISCARD static auto Allocate( eastl::vector<T> &slots, eastl::vector<core::u32> &free ) -> core::u32;

    private:
        renderer::rhi::IGpuDevice *mDevice{};
        eastl::unique_ptr<asset::TextureUploader> mUploads{};

        // Handles are slot + 1, so 0 stays RmlUi's "none".
        eastl::vector<Geometry> mGeometries{};
        eastl::vector<core::u32> mFreeGeometries{};
        eastl::vector<Texture> mTextures{};
        eastl::vector<core::u32> mFreeTextures{};
        eastl::vector<UiGradient> mGradients{};
        eastl::vector<core::u32> mFreeGradients{};
        eastl::vector<UiFilter> mFilters{};
        eastl::vector<core::u32> mFreeFilters{};

        eastl::vector<ReleasedTexture> mReleased{};

        // The target being recorded.
        UiDrawList *mList{};
        core::uint2 mSize{};
        core::u64 mPass{};
        core::u64 mFrame{};

        // State RmlUi sets between draws.
        core::float4x4 mTransform{ 1.0f };
        glm::ivec4 mScissor{};// min x, min y, max x, max y in pixels
        glm::ivec4 mClip{};
        bool mScissorEnabled{};
        bool mClipEnabled{};
        core::u32 mClipLevel{};// how many shapes the clip mask adds up

        eastl::vector<Layer> mLayers{};
    };

    /** Time, logging, translation and the clipboard for RmlUi. */
    class RmlSystemInterface final : public Rml::SystemInterface {
    public:
        auto GetElapsedTime() -> double override;

        /** Text that is a localization key, alone, shows its translation: <p>game_ui_start</p>. */
        auto TranslateString( Rml::String &translated, const Rml::String &input ) -> int override;

        auto LogMessage( Rml::Log::Type type, const Rml::String &message ) -> bool override;

        /** A text field is edited, or not anymore: phones show a keyboard for it. */
        auto ActivateKeyboard( Rml::Vector2f caretPosition, float lineHeight ) -> void override;
        auto DeactivateKeyboard() -> void override;

        auto GetClipboardText( Rml::String &text ) -> void override;
        auto SetClipboardText( const Rml::String &text ) -> void override;

        /** Also adds every error and warning to @p messages, each once, until the next call; null ends it. */
        auto Record( eastl::vector<eastl::string> *messages ) -> void;

    private:
        std::chrono::steady_clock::time_point mStart{ std::chrono::steady_clock::now() };
        eastl::vector<eastl::string> *mMessages{};
    };

    /** Files for RmlUi: engine resources by their relative path ( Resources/... ), anything else
     * from the project's folder. */
    class RmlFileInterface final : public Rml::FileInterface {
    public:
        auto Close( Rml::FileHandle file ) -> void override;
        auto Tell( Rml::FileHandle file ) -> size_t override;
        auto Length( Rml::FileHandle file ) -> size_t override;
        auto Open( const Rml::String &path ) -> Rml::FileHandle override;
        auto Seek( Rml::FileHandle file, long offset, int origin ) -> bool override;
        auto Read( void *buffer, size_t size, Rml::FileHandle file ) -> size_t override;

        /** Where a document's path is read from ( see the class ). */
        MKT_NODISCARD static auto Resolve( const Rml::String &path ) -> Rml::String;
    };

}// namespace mikoto::ui

#endif// MIKOTO_UI_RML_INTERFACES_HH
