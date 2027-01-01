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

#ifndef MIKOTO_SCENE_SPRITE_SHEET_HH
#define MIKOTO_SCENE_SPRITE_SHEET_HH

#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetTexture.hh>

#include <Scene/SpriteOutline.hh>

namespace mikoto::yaml {
    class Emitter;
    class Node;
}// namespace mikoto::yaml

namespace mikoto::scene {

    /** How a picture looks when it is drawn larger than it is. */
    enum class SpriteLook : core::u8 {
        eSmooth, /**< blurred between its pixels, as photos and painted pictures need it */
        ePixels, /**< with hard edges: pixel art */
    };

    /** One sprite of a sheet: where it lies in the image ( normalized, top left first ) and its
     * size in pixels.
     */
    struct SpriteFrame {
        eastl::string mName{};
        core::float4 mUv{ 0.0f, 0.0f, 1.0f, 1.0f };
        core::float2 mPixels{};
    };

    /** A name that scripts hear when an animation comes to one of its frames ( OnAnimationEvent ). */
    struct SpriteEvent {
        core::u32 mFrame{}; /**< the place in SpriteAnimation::mFrames */
        eastl::string mName{};

        auto operator==( const SpriteEvent & ) const -> bool = default;
    };

    /** A named sequence of a sheet's frames ( a run cycle ). */
    struct SpriteAnimation {
        /** A time that makes no sense for a frame would stop the animation or never end. */
        static constexpr core::f32 kShortestFrame{ 0.001f };

        eastl::string mName{};
        eastl::vector<eastl::string> mFrames{};
        core::f32 mFramesPerSecond{ 10.0f };
        bool mLooping{ true };

        /** How long each frame shows; empty for the same time each, by mFramesPerSecond. */
        eastl::vector<core::f32> mSeconds{};
        eastl::vector<SpriteEvent> mEvents{};

        MKT_NODISCARD auto GetFrameSeconds( core::usize frame ) const -> core::f32;

        /** How many frames have begun after the first, counted on through every round; without a loop it stops at the last. */
        MKT_NODISCARD auto GetStep( core::f32 time ) const -> core::u64;

        /** Whether it has shown its last frame for its time. Never with a loop. */
        MKT_NODISCARD auto IsOver( core::f32 time ) const -> bool;

        auto operator==( const SpriteAnimation & ) const -> bool = default;
    };

    /**
     * A sprite sheet: an image, the named rectangles in it, and animations of them. It comes from
     * - a `.sprites` file, which the editor writes ( SpriteSheetFile );
     * - a drawing of Aseprite ( asset::AsepriteFile ), its tags as animations;
     * - a TexturePacker XML atlas, the form Kenney's packs ship
     *   ( `<TextureAtlas imagePath="..."><SubTexture name x y width height/>` ):
     *   https://www.codeandweb.com/texturepacker/documentation/data-file-formats
     * - an image, as a sheet of one sprite.
     *
     * Sheets are read once per file and shared; a sheet whose file changes is read again.
     */
    class SpriteSheet final {
    public:
        MKT_NODISCARD auto GetImagePath() const -> const filesystem::Path &;
        MKT_NODISCARD auto GetFrames() const -> eastl::span<const SpriteFrame>;
        MKT_NODISCARD auto GetAnimations() const -> eastl::span<const SpriteAnimation>;
        MKT_NODISCARD auto Find( eastl::string_view name ) const -> const SpriteFrame *;

        MKT_NODISCARD auto GetLook() const -> SpriteLook;

        /** The image, loaded on first use; empty until it is ready. Pixels are never compressed, which would smear them. */
        MKT_NODISCARD auto GetTexture( SpriteLook look ) const -> rhi::TextureHandle;

        /** The normal map of the image: a picture beside it with the same name and `_n` behind it. Empty without one, or until it is ready. */
        MKT_NODISCARD auto GetNormals() const -> rhi::TextureHandle;

        /** The outline of what is visible of one of its frames, from 0 to 1 over the frame and Y up. */
        MKT_NODISCARD auto GetOutline( const SpriteFrame &frame ) const -> eastl::span<const OutlineEdge>;

        /** The sheet at @p path, read on first use; null when it cannot be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet>;

        /** A sheet of one sprite: the whole image at @p path. */
        MKT_NODISCARD static auto FromImage( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet>;

        /** Reads the sheets again whose files have changed, such as a drawing that was just saved. Looks once a second at most. */
        static auto RefreshChanged() -> void;

        /** Lets go of all sheets that were read, and with them of their textures, which can't outlive the GPU Device. */
        static auto Clear() -> void;

        /** Counts the sheets read, so that whoever keeps one knows when to ask again. */
        MKT_NODISCARD static auto GetRevision() -> core::u64;

        /** Whether the file can be a sheet of several sprites, by its name. */
        MKT_NODISCARD static auto IsSheetFile( const filesystem::Path &path ) -> bool;

    private:
        // [Internal types]

        /** The image's pixels until the GPU Device has them: RGBA, 8 bits each. */
        struct Pixels {
            core::uint2 mSize{};
            eastl::vector<core::u8> mTexels{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto Read( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet>;
        MKT_NODISCARD static auto ReadAtlas( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet>;
        MKT_NODISCARD static auto ReadSprites( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet>;
        MKT_NODISCARD static auto ReadAseprite( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet>;

        auto AddFrame( eastl::string_view name, const core::float2 &origin, const core::float2 &pixels, const core::float2 &imageSize ) -> void;

        /** Reads the image, or draws the drawing again. @throws std::exception when it can't be read. */
        MKT_NODISCARD auto ReadPixels() const -> Pixels;
        MKT_NODISCARD auto MakePixelTexture() const -> rhi::TextureHandle;
        auto FindOutlines() const -> void;

    private:
        filesystem::Path mImagePath{};
        eastl::vector<SpriteFrame> mFrames{};
        mutable eastl::vector<core::u32> mByName{}; /**< the places in mFrames, sorted by name; made by Find */
        eastl::vector<SpriteAnimation> mAnimations{};
        SpriteLook mLook{ SpriteLook::eSmooth };

        mutable asset::AssetHandle<asset::Texture> mTexture{};

        // Made here: images of drawings have no file, and pixel art stays uncompressed.
        mutable eastl::optional<Pixels> mPixels{};
        mutable rhi::TextureHandle mPixelTexture{};
        mutable bool mHasTriedPixels{};

        mutable asset::AssetHandle<asset::Texture> mNormals{};
        mutable bool mHasTriedNormals{};

        // One for each frame, made when the first one is asked for.
        mutable eastl::vector<eastl::vector<OutlineEdge>> mOutlines{};
    };

    /** How a sheet's sprites were cut. */
    enum class SpriteCut : core::u8 {
        eGrid, /**< in cells of one size */
        eGaps, /**< along what is transparent between them */
        eHand, /**< one by one */
        eCount,
    };

    /** A sprite as its sheet's file names it. */
    struct SpriteRectangle {
        eastl::string mName{};
        core::int2 mPosition{}; /**< in the image's pixels, from its top left */
        core::int2 mSize{};

        auto operator==( const SpriteRectangle & ) const -> bool = default;
    };

    /** A `.sprites` file: how an image is cut, and the animations of what was cut. */
    struct SpriteSheetFile {
        static constexpr core::cstr kExtension{ ".sprites" };

        filesystem::Path mImage{};
        SpriteLook mLook{ SpriteLook::ePixels };

        SpriteCut mCut{ SpriteCut::eGrid };
        core::int2 mCellSize{ 32, 32 };
        core::int2 mCellGap{}; /**< between cells; eGaps: what lies this close together is one sprite */
        core::int2 mMargin{};  /**< around all cells */

        eastl::vector<SpriteRectangle> mSprites{};
        eastl::vector<SpriteAnimation> mAnimations{};

        /** @throws std::exception when the file can't be read. */
        MKT_NODISCARD static auto Load( const filesystem::Path &path ) -> SpriteSheetFile;
        MKT_NODISCARD auto Save( const filesystem::Path &path ) const -> bool;

        auto operator==( const SpriteSheetFile & ) const -> bool = default;
    };

    /** An animation as scenes and `.sprites` files save it; they only name times and events where there are some. */
    auto WriteSpriteAnimation( yaml::Emitter &out, const SpriteAnimation &animation ) -> void;
    MKT_NODISCARD auto ReadSpriteAnimation( const yaml::Node &node ) -> SpriteAnimation;

    /** An image's pixels, to cut it by. */
    struct SpriteImage {
        core::uint2 mSize{};
        const core::u8 *mTexels{}; /**< RGBA, 8 bits each, the top row first */

        MKT_NODISCARD auto IsVisible( core::i32 x, core::i32 y ) const -> bool;
    };

    /** The sprites of an image by the file's cut; cells without a visible pixel are left out. Names count up from @p name. */
    MKT_NODISCARD auto CutSprites( const SpriteSheetFile &file, const SpriteImage &image, eastl::string_view name ) -> eastl::vector<SpriteRectangle>;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SPRITE_SHEET_HH
