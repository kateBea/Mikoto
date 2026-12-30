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
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include <EASTL/algorithm.h>

#include <ankerl/unordered_dense.h>

#include <Assets/AssetRegistryService.hh>

#include <Logging/Logger.hh>

#include <Scene/Components/SpriteComponents.hh>

namespace mikoto::scene {

    // A PNG's size is in its IHDR chunk, right after the 8-byte signature: width and height as
    // big-endian 32-bit values at bytes 16 and 20. https://www.w3.org/TR/png/#11IHDR
    static constexpr std::array<unsigned char, 8> kPngSignature{ 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    static constexpr std::size_t kPngWidthOffset{ 16 };
    static constexpr std::size_t kPngHeaderSize{ 24 };

    static constexpr eastl::string_view kXmlExtension{ ".xml" };

    struct CachedSheet {
        std::filesystem::file_time_type mWritten{};
        eastl::shared_ptr<const SpriteSheet> mSheet{};
    };

    static ankerl::unordered_dense::map<std::string, CachedSheet> sSheets{};

    static auto ReadPngSize( const std::filesystem::path &path ) -> core::float2 {
        std::ifstream stream{ path, std::ios::binary };
        std::array<unsigned char, kPngHeaderSize> header{};

        if ( !stream.read( reinterpret_cast<char *>( header.data() ), header.size() ) || !std::equal( kPngSignature.begin(), kPngSignature.end(), header.begin() ) ) {
            return {};
        }

        const auto read = [&]( std::size_t offset ) {
            return static_cast<core::f32>( ( header[offset] << 24 ) | ( header[offset + 1] << 16 ) | ( header[offset + 2] << 8 ) | header[offset + 3] );
        };

        return { read( kPngWidthOffset ), read( kPngWidthOffset + 4 ) };
    }

    // The value of attribute @p name in an XML tag's text, or empty.
    static auto ReadAttribute( std::string_view tag, std::string_view name ) -> std::string_view {
        const auto key{ std::string{ " " } + std::string{ name } + "=\"" };
        const auto start{ tag.find( key ) };

        if ( start == std::string_view::npos ) {
            return {};
        }

        const auto begin{ start + key.size() };
        const auto end{ tag.find( '"', begin ) };
        return end == std::string_view::npos ? std::string_view{} : tag.substr( begin, end - begin );
    }

    static auto ReadNumber( std::string_view tag, std::string_view name ) -> core::f32 {
        const auto text{ ReadAttribute( tag, name ) };

        try {
            return text.empty() ? 0.0f : std::stof( std::string{ text } );
        }
        catch ( const std::exception & ) {
            return 0.0f;
        }
    }

    auto SpriteSheet::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet> {
        const auto file{ path.GetPathTyped<std::filesystem::path>() };
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( file, error ) };

        if ( error ) {
            return nullptr;
        }

        auto &cached{ sSheets[file.generic_string()] };

        if ( cached.mSheet && cached.mWritten == written ) {
            return cached.mSheet;
        }

        if ( file.extension() != std::string_view{ kXmlExtension.data(), kXmlExtension.size() } ) {
            cached = { .mWritten = written, .mSheet = FromImage( path ) };
            return cached.mSheet;
        }

        std::ifstream stream{ file, std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        const auto atlasStart{ text.find( "<TextureAtlas" ) };

        if ( atlasStart == std::string::npos ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: no <TextureAtlas>.", path.GetC_Str() );
            return nullptr;
        }

        auto sheet{ eastl::make_shared<SpriteSheet>() };
        const std::string_view atlasTag{ std::string_view{ text }.substr( atlasStart, text.find( '>', atlasStart ) - atlasStart ) };
        const auto image{ file.parent_path() / std::filesystem::path{ std::string{ ReadAttribute( atlasTag, "imagePath" ) } } };
        sheet->mImagePath = filesystem::Path{ image };
        const auto size{ ReadPngSize( image ) };

        if ( size.x <= 0.0f || size.y <= 0.0f ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: its image {} is missing or not a PNG.", path.GetC_Str(), image.string() );
            return nullptr;
        }

        for ( auto position{ text.find( "<SubTexture", atlasStart ) }; position != std::string::npos; position = text.find( "<SubTexture", position + 1 ) ) {
            const std::string_view tag{ std::string_view{ text }.substr( position, text.find( '>', position ) - position ) };
            const core::float2 origin{ ReadNumber( tag, "x" ), ReadNumber( tag, "y" ) };
            const core::float2 pixels{ ReadNumber( tag, "width" ), ReadNumber( tag, "height" ) };
            const auto name{ ReadAttribute( tag, "name" ) };

            sheet->mFrames.push_back( {
                .mName = eastl::string{ name.data(), name.size() },
                .mUv = { origin.x / size.x, origin.y / size.y, ( origin.x + pixels.x ) / size.x, ( origin.y + pixels.y ) / size.y },
                .mPixels = pixels,
            } );
        }

        cached = { .mWritten = written, .mSheet = sheet };
        return sheet;
    }

    auto SpriteSheet::FromImage( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet> {
        const auto size{ ReadPngSize( path.GetPathTyped<std::filesystem::path>() ) };

        if ( size.x <= 0.0f || size.y <= 0.0f ) {
            return nullptr;
        }

        auto sheet{ eastl::make_shared<SpriteSheet>() };
        sheet->mImagePath = path;
        sheet->mFrames.push_back( { .mName = eastl::string{ path.GetPathTyped<std::filesystem::path>().stem().string().c_str() }, .mPixels = size } );
        return sheet;
    }

    auto SpriteSheet::Find( eastl::string_view name ) const -> const SpriteFrame * {
        const auto found{ eastl::find_if( mFrames.begin(), mFrames.end(), [&]( const SpriteFrame &frame ) { return frame.mName == name; } ) };
        return found != mFrames.end() ? &*found : nullptr;
    }

    auto SpriteSheet::GetFrames() const -> eastl::span<const SpriteFrame> {
        return { mFrames.data(), mFrames.size() };
    }

    auto SpriteSheet::GetImagePath() const -> const filesystem::Path & {
        return mImagePath;
    }

    auto SpriteSheet::GetTexture() const -> const asset::AssetHandle<asset::Texture> & {
        if ( !mTexture && !mImagePath.IsEmpty() ) {
            mTexture = asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( mImagePath, renderer::rhi::TextureDimension::eTexture2D );
        }

        return mTexture;
    }

    auto SpritePlayback::Play( const SpriteRendererComponent &sprite, eastl::string_view animation ) -> bool {
        const auto found{ eastl::find_if( sprite.mAnimations.begin(), sprite.mAnimations.end(), [&]( const SpriteAnimation &entry ) { return entry.mName == animation; } ) };

        if ( found == sprite.mAnimations.end() ) {
            return false;
        }

        // Asking again for the running animation keeps it going ( a walk while walking ).
        if ( mPlaying && mAnimation == animation ) {
            return true;
        }

        mAnimation = found->mName;
        mTime = 0.0f;
        mPlaying = true;
        return true;
    }

    auto SpritePlayback::Stop() -> void {
        mPlaying = false;
    }

    auto SpritePlayback::IsPlaying() const -> bool {
        return mPlaying;
    }

    auto SpritePlayback::GetAnimation() const -> const eastl::string & {
        return mAnimation;
    }

    auto SpritePlayback::Advance( core::f32 seconds ) -> void {
        if ( mPlaying ) {
            mTime += seconds;
        }
    }

    auto SpritePlayback::Reset( const SpriteRendererComponent &sprite ) -> void {
        mAnimation.clear();
        mPlaying = false;
        mTime = 0.0f;

        if ( !sprite.mDefaultAnimation.empty() ) {
            ( void )Play( sprite, sprite.mDefaultAnimation );
        }
    }

    auto SpritePlayback::GetFrame( const SpriteRendererComponent &sprite, const SpriteSheet &sheet ) const -> const SpriteFrame * {
        if ( sheet.GetFrames().empty() ) {
            return nullptr;
        }

        if ( !mAnimation.empty() ) {
            const auto animation{ eastl::find_if( sprite.mAnimations.begin(), sprite.mAnimations.end(), [&]( const SpriteAnimation &entry ) { return entry.mName == mAnimation; } ) };

            if ( animation != sprite.mAnimations.end() && !animation->mFrames.empty() ) {
                const auto count{ animation->mFrames.size() };
                const auto step{ static_cast<core::usize>( std::floor( mTime * std::max( animation->mFramesPerSecond, 0.0f ) ) ) };
                const auto index{ animation->mLooping ? step % count : std::min( step, count - 1 ) };

                if ( const auto *frame{ sheet.Find( animation->mFrames[index] ) } ) {
                    return frame;
                }
            }
        }

        if ( const auto *frame{ sprite.mFrame.empty() ? nullptr : sheet.Find( sprite.mFrame ) } ) {
            return frame;
        }

        return &sheet.GetFrames().front();
    }

    // A sheet that cannot be read is tried again, so a file that appears later shows.
    auto SpriteSheetSlot::Follow( const filesystem::Path &source ) -> void {
        if ( mSource != source || !mSheet ) {
            mSource = source;
            mSheet = source.IsEmpty() ? nullptr : SpriteSheet::Load( source );
        }
    }

    auto SpriteSheetSlot::GetSheet() const -> const eastl::shared_ptr<const SpriteSheet> & {
        return mSheet;
    }

    auto TilemapComponent::GetWidth() const -> core::i32 {
        core::usize width{};

        for ( const auto &row: mRows ) {
            width = std::max( width, row.size() );
        }

        return static_cast<core::i32>( width );
    }

    auto TilemapComponent::GetHeight() const -> core::i32 {
        return static_cast<core::i32>( mRows.size() );
    }

    auto TilemapComponent::GetTile( core::i32 x, core::i32 y ) const -> char {
        const auto height{ GetHeight() };
        x -= mFirstCell.x;
        y -= mFirstCell.y;

        if ( x < 0 || y < 0 || y >= height ) {
            return ' ';
        }

        const auto &row{ mRows[static_cast<core::usize>( height - 1 - y )] };
        return static_cast<core::usize>( x ) < row.size() ? row[static_cast<core::usize>( x )] : ' ';
    }

    auto TilemapComponent::SetTile( const core::i32 x, const core::i32 y, const char symbol ) -> void {
        // What is empty outside the grid stays that way without growing it.
        if ( symbol == ' ' && GetTile( x, y ) == ' ' ) {
            return;
        }

        if ( x < mFirstCell.x ) {
            for ( auto &row: mRows ) {
                row = eastl::string( static_cast<core::usize>( mFirstCell.x - x ), ' ' ) + row;
            }

            mFirstCell.x = x;
        }

        // Rows count from the top: growing downward adds them at the end, growing upward in front.
        if ( y < mFirstCell.y ) {
            mRows.resize( mRows.size() + static_cast<core::usize>( mFirstCell.y - y ) );
            mFirstCell.y = y;
        }

        const auto column{ static_cast<core::usize>( x - mFirstCell.x ) };
        const auto line{ y - mFirstCell.y };

        if ( const auto height{ GetHeight() }; line >= height ) {
            mRows.insert( mRows.begin(), static_cast<core::usize>( line - height + 1 ), eastl::string{} );
        }

        auto &row{ mRows[static_cast<core::usize>( GetHeight() - 1 - line )] };

        if ( column >= row.size() ) {
            row.resize( column + 1, ' ' );
        }

        row[column] = symbol;
        MarkChanged();
    }

    auto TilemapComponent::FindLegend( char symbol ) const -> const TileLegendEntry * {
        const auto found{ eastl::find_if( mLegend.begin(), mLegend.end(), [&]( const TileLegendEntry &entry ) { return entry.mSymbol == symbol; } ) };
        return found != mLegend.end() ? &*found : nullptr;
    }

    auto TilemapComponent::GetRevision() const -> core::u64 {
        return mRevision;
    }

    auto TilemapComponent::MarkChanged() -> void {
        ++mRevision;
    }

}// namespace mikoto::scene
