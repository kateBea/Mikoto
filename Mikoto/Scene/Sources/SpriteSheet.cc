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
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
#include <string>
#include <string_view>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <ankerl/unordered_dense.h>

#include <glm/common.hpp>

#include <Assets/AsepriteFile.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/ImageProcessing.hh>
#include <Assets/TextureUploader.hh>

#include <Core/String.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Scene/SpriteSheet.hh>

namespace mikoto::scene {

    // A PNG's size is in its IHDR chunk, right after the 8-byte signature: width and height as
    // big-endian 32-bit values at bytes 16 and 20. https://www.w3.org/TR/png/#11IHDR
    static constexpr std::array<unsigned char, 8> kPngSignature{ 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    static constexpr std::size_t kPngWidthOffset{ 16 };
    static constexpr std::size_t kPngHeaderSize{ 24 };

    static constexpr std::string_view kAtlasExtension{ ".xml" };
    static constexpr core::u32 kChannels{ 4 };
    static constexpr std::chrono::seconds kRefreshTime{ 1 };

    struct CachedSheet {
        eastl::shared_ptr<const SpriteSheet> mSheet{};

        // When its file and its image were written. They are one for a drawing.
        std::filesystem::file_time_type mWritten{};
        std::filesystem::file_time_type mImageWritten{};
    };

    static ankerl::unordered_dense::map<std::string, CachedSheet> sSheets{};
    static core::u64 sRevision{};

    static auto ToNative( const filesystem::Path &path ) -> std::filesystem::path {
        return path.GetPathTyped<std::filesystem::path>();
    }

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

    // A PNG says it at once; other pictures have to be read for it.
    static auto ReadImageSize( const std::filesystem::path &path ) -> core::float2 {
        if ( const auto size{ ReadPngSize( path ) }; size.x > 0.0f ) {
            return size;
        }

        try {
            const auto image{ asset::ProcessImage2D( filesystem::Path{ path } ) };
            return { image->mWidth, image->mHeight };
        } catch ( const std::exception & ) {
            return {};
        }
    }

    // The beginning of time without an image.
    static auto GetImageTime( const eastl::shared_ptr<const SpriteSheet> &sheet ) -> std::filesystem::file_time_type {
        std::error_code error{};
        const auto written{ sheet ? std::filesystem::last_write_time( ToNative( sheet->GetImagePath() ), error ) : std::filesystem::file_time_type{} };
        return error ? std::filesystem::file_time_type{} : written;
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

    // ---------------------------------------------------------------- SpriteAnimation

    auto SpriteAnimation::GetFrameSeconds( const core::usize frame ) const -> core::f32 {
        const auto seconds{ frame < mSeconds.size() ? mSeconds[frame] : mFramesPerSecond > 0.0f ? 1.0f / mFramesPerSecond : 0.0f };
        return std::max( seconds, kShortestFrame );
    }

    auto SpriteAnimation::GetStep( const core::f32 time ) const -> core::u64 {
        const auto count{ mFrames.size() };

        // Zero frames a second show the first frame forever.
        if ( count < 2 || ( mSeconds.empty() && mFramesPerSecond <= 0.0f ) ) {
            return 0;
        }

        if ( mSeconds.empty() ) {
            const auto step{ static_cast<core::u64>( std::floor( time * mFramesPerSecond ) ) };
            return mLooping ? step : std::min<core::u64>( step, count - 1 );
        }

        core::f32 round{};

        for ( core::usize frame{}; frame < count; ++frame ) {
            round += GetFrameSeconds( frame );
        }

        const auto rounds{ mLooping ? std::floor( time / round ) : 0.0f };
        auto rest{ time - rounds * round };
        core::usize frame{};

        while ( frame + 1 < count && rest >= GetFrameSeconds( frame ) ) {
            rest -= GetFrameSeconds( frame++ );
        }

        return static_cast<core::u64>( rounds ) * count + frame;
    }

    auto SpriteAnimation::IsOver( const core::f32 time ) const -> bool {
        if ( mLooping || ( mSeconds.empty() && mFramesPerSecond <= 0.0f ) ) {
            return false;
        }

        core::f32 length{};

        for ( core::usize frame{}; frame < mFrames.size(); ++frame ) {
            length += GetFrameSeconds( frame );
        }

        return time >= length;
    }

    // ---------------------------------------------------------------- SpriteSheet

    auto SpriteSheet::IsSheetFile( const filesystem::Path &path ) -> bool {
        const auto extension{ ToNative( path ).extension() };
        return extension == SpriteSheetFile::kExtension || extension == kAtlasExtension || asset::IsAsepriteFile( path );
    }

    auto SpriteSheet::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet> {
        const auto file{ ToNative( path ) };
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( file, error ) };

        if ( error ) {
            return nullptr;
        }

        auto [entry, isNew]{ sSheets.try_emplace( file.generic_string() ) };
        auto &cached{ entry->second };

        // One that couldn't be read isn't tried again until it changes.
        if ( isNew || cached.mWritten != written || cached.mImageWritten != GetImageTime( cached.mSheet ) ) {
            cached.mSheet = Read( path );
            cached.mWritten = written;
            cached.mImageWritten = GetImageTime( cached.mSheet );
            ++sRevision;
        }

        return cached.mSheet;
    }

    auto SpriteSheet::RefreshChanged() -> void {
        static auto sNextLook{ std::chrono::steady_clock::now() };

        if ( std::chrono::steady_clock::now() < sNextLook ) {
            return;
        }

        sNextLook = std::chrono::steady_clock::now() + kRefreshTime;
        eastl::vector<filesystem::Path> changed{};

        for ( const auto &[file, cached]: sSheets ) {
            std::error_code error{};

            if ( const auto written{ std::filesystem::last_write_time( file, error ) }; !error && ( written != cached.mWritten || cached.mImageWritten != GetImageTime( cached.mSheet ) ) ) {
                changed.push_back( filesystem::Path{ std::filesystem::path{ file } } );
            }
        }

        for ( const auto &path: changed ) {
            ( void )Load( path );
        }
    }

    auto SpriteSheet::GetRevision() -> core::u64 {
        return sRevision;
    }

    auto SpriteSheet::Read( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet> {
        const auto extension{ ToNative( path ).extension() };

        try {
            if ( extension == kAtlasExtension ) {
                return ReadAtlas( path );
            }

            if ( extension == SpriteSheetFile::kExtension ) {
                return ReadSprites( path );
            }

            return asset::IsAsepriteFile( path ) ? ReadAseprite( path ) : eastl::const_pointer_cast<SpriteSheet>( FromImage( path ) );
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: {}", path.GetC_Str(), exception.what() );
            return nullptr;
        }
    }

    auto SpriteSheet::AddFrame( const eastl::string_view name, const core::float2 &origin, const core::float2 &pixels, const core::float2 &imageSize ) -> void {
        mFrames.push_back( {
            .mName = eastl::string{ name },
            .mUv = { origin / imageSize, ( origin + pixels ) / imageSize },
            .mPixels = pixels,
        } );
    }

    auto SpriteSheet::ReadAtlas( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet> {
        const auto file{ ToNative( path ) };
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
        const auto size{ ReadImageSize( image ) };

        if ( size.x <= 0.0f || size.y <= 0.0f ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: its image {} can't be read.", path.GetC_Str(), image.string() );
            return nullptr;
        }

        for ( auto position{ text.find( "<SubTexture", atlasStart ) }; position != std::string::npos; position = text.find( "<SubTexture", position + 1 ) ) {
            const std::string_view tag{ std::string_view{ text }.substr( position, text.find( '>', position ) - position ) };
            const auto name{ ReadAttribute( tag, "name" ) };
            sheet->AddFrame( { name.data(), name.size() }, { ReadNumber( tag, "x" ), ReadNumber( tag, "y" ) }, { ReadNumber( tag, "width" ), ReadNumber( tag, "height" ) }, size );
        }

        return sheet;
    }

    auto SpriteSheet::ReadSprites( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet> {
        const auto file{ SpriteSheetFile::Load( path ) };
        const auto size{ ReadImageSize( ToNative( file.mImage ) ) };

        if ( size.x <= 0.0f || size.y <= 0.0f ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: its image {} can't be read.", path.GetC_Str(), file.mImage.GetC_Str() );
            return nullptr;
        }

        auto sheet{ eastl::make_shared<SpriteSheet>() };
        sheet->mImagePath = file.mImage;
        sheet->mLook = file.mLook;
        sheet->mAnimations = file.mAnimations;

        for ( const auto &sprite: file.mSprites ) {
            sheet->AddFrame( sprite.mName, core::float2{ sprite.mPosition }, core::float2{ sprite.mSize }, size );
        }

        return sheet;
    }

    // All frames go into one image, in about as many rows as columns: a strip of them would soon be wider than a texture can be.
    auto SpriteSheet::ReadAseprite( const filesystem::Path &path ) -> eastl::shared_ptr<SpriteSheet> {
        const auto drawing{ asset::AsepriteFile::Load( path ) };
        const auto name{ string::ConvertToEastl( ToNative( path ).stem().string() ) };
        const auto count{ static_cast<core::u32>( drawing.mSeconds.size() ) };
        const auto columns{ static_cast<core::u32>( std::ceil( std::sqrt( static_cast<core::f32>( count ) ) ) ) };
        const core::uint2 size{ core::uint2{ columns, ( count + columns - 1 ) / columns } * drawing.mSize };
        const auto frameBytes{ core::usize{ drawing.mSize.x } * drawing.mSize.y * kChannels };
        const auto rowBytes{ core::usize{ drawing.mSize.x } * kChannels };

        auto sheet{ eastl::make_shared<SpriteSheet>() };
        sheet->mImagePath = path;
        sheet->mLook = SpriteLook::ePixels;
        sheet->mPixels = Pixels{ .mSize = size };
        sheet->mPixels->mTexels.resize( core::usize{ size.x } * size.y * kChannels );

        for ( core::u32 frame{}; frame < count; ++frame ) {
            const core::uint2 origin{ core::uint2{ frame % columns, frame / columns } * drawing.mSize };
            sheet->AddFrame( string::Format( "{}_{}", name, frame ), core::float2{ origin }, core::float2{ drawing.mSize }, core::float2{ size } );

            for ( core::u32 row{}; row < drawing.mSize.y; ++row ) {
                const auto *from{ drawing.mPixels.data() + frame * frameBytes + row * rowBytes };
                eastl::copy( from, from + rowBytes, sheet->mPixels->mTexels.data() + ( core::usize{ origin.y + row } * size.x + origin.x ) * kChannels );
            }
        }

        const auto addAnimation{ [&]( const eastl::string &tag, const eastl::vector<core::u32> &frames, const bool isLooping ) {
            SpriteAnimation animation{ .mName = tag, .mLooping = isLooping };

            for ( const auto frame: frames ) {
                for ( const auto &event: drawing.mEvents ) {
                    if ( event.mFrame == frame ) {
                        animation.mEvents.push_back( { .mFrame = static_cast<core::u32>( animation.mFrames.size() ), .mName = event.mName } );
                    }
                }

                animation.mFrames.push_back( string::Format( "{}_{}", name, frame ) );
                animation.mSeconds.push_back( drawing.mSeconds[frame] );
            }

            sheet->mAnimations.push_back( eastl::move( animation ) );
        } };

        for ( const auto &tag: drawing.mTags ) {
            addAnimation( tag.mName, tag.mFrames, tag.mRepeat == 0 );
        }

        // A drawing without tags is one animation.
        if ( drawing.mTags.empty() && count > 1 ) {
            eastl::vector<core::u32> all( count );
            std::iota( all.begin(), all.end(), 0u );
            addAnimation( name, all, true );
        }

        return sheet;
    }

    auto SpriteSheet::FromImage( const filesystem::Path &path ) -> eastl::shared_ptr<const SpriteSheet> {
        const auto size{ ReadImageSize( ToNative( path ) ) };

        if ( size.x <= 0.0f || size.y <= 0.0f ) {
            return nullptr;
        }

        auto sheet{ eastl::make_shared<SpriteSheet>() };
        sheet->mImagePath = path;
        sheet->mFrames.push_back( { .mName = eastl::string{ ToNative( path ).stem().string().c_str() }, .mPixels = size } );
        return sheet;
    }

    auto SpriteSheet::Find( eastl::string_view name ) const -> const SpriteFrame * {
        if ( mByName.size() != mFrames.size() ) {
            mByName.resize( mFrames.size() );
            std::iota( mByName.begin(), mByName.end(), 0u );
            eastl::stable_sort( mByName.begin(), mByName.end(), [this]( const core::u32 left, const core::u32 right ) { return mFrames[left].mName < mFrames[right].mName; } );
        }

        const auto found{ eastl::lower_bound( mByName.begin(), mByName.end(), name, [this]( const core::u32 place, const eastl::string_view value ) { return eastl::string_view{ mFrames[place].mName } < value; } ) };
        return found != mByName.end() && mFrames[*found].mName == name ? &mFrames[*found] : nullptr;
    }

    auto SpriteSheet::GetFrames() const -> eastl::span<const SpriteFrame> {
        return { mFrames.data(), mFrames.size() };
    }

    auto SpriteSheet::GetAnimations() const -> eastl::span<const SpriteAnimation> {
        return { mAnimations.data(), mAnimations.size() };
    }

    auto SpriteSheet::GetImagePath() const -> const filesystem::Path & {
        return mImagePath;
    }

    auto SpriteSheet::GetLook() const -> SpriteLook {
        return mLook;
    }

    auto SpriteSheet::GetTexture( const SpriteLook look ) const -> renderer::rhi::TextureHandle {
        // A drawing's picture exists only here, whatever its look.
        const bool isDrawing{ mPixels || asset::IsAsepriteFile( mImagePath ) };

        if ( look == SpriteLook::ePixels || isDrawing ) {
            if ( !mHasTriedPixels ) {
                mHasTriedPixels = true;
                mPixelTexture = MakePixelTexture();
                mPixels.reset();
            }

            return mPixelTexture;
        }

        if ( !mTexture && !mImagePath.IsEmpty() ) {
            mTexture = asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( mImagePath, renderer::rhi::TextureDimension::eTexture2D );
        }

        const auto resource{ mTexture ? mTexture.GetIfReady() : nullptr };
        return resource ? resource->GetResource() : renderer::rhi::TextureHandle{};
    }

    // Transparent pixels are often black, and a hard edge is still blended across one pixel of the screen: it would get a dark
    // line. So they take the color of their visible neighbors.
    static auto SpreadColors( const core::uint2 &size, eastl::vector<core::u8> &texels ) -> void {
        const auto source{ texels };
        const core::int2 last{ core::int2{ size } - 1 };
        const auto find{ [&size]( const core::int2 &place ) { return ( static_cast<core::usize>( place.y ) * size.x + static_cast<core::usize>( place.x ) ) * kChannels; } };

        for ( core::int2 place{}; place.y <= last.y; ++place.y ) {
            for ( place.x = 0; place.x <= last.x; ++place.x ) {
                const auto target{ find( place ) };

                if ( source[target + 3] != 0 ) {
                    continue;
                }

                core::uint3 sum{};
                core::u32 count{};

                for ( core::i32 y{ std::max( place.y - 1, 0 ) }; y <= std::min( place.y + 1, last.y ); ++y ) {
                    for ( core::i32 x{ std::max( place.x - 1, 0 ) }; x <= std::min( place.x + 1, last.x ); ++x ) {
                        if ( const auto neighbor{ find( { x, y } ) }; source[neighbor + 3] != 0 ) {
                            sum += core::uint3{ source[neighbor], source[neighbor + 1], source[neighbor + 2] };
                            ++count;
                        }
                    }
                }

                for ( core::i32 channel{}; channel < 3 && count > 0; ++channel ) {
                    texels[target + static_cast<core::usize>( channel )] = static_cast<core::u8>( sum[channel] / count );
                }
            }
        }
    }

    auto SpriteSheet::GetNormals() const -> renderer::rhi::TextureHandle {
        static constexpr core::cstr kNormalsSuffix{ "_n" };

        if ( !mHasTriedNormals ) {
            mHasTriedNormals = true;

            // A drawing has its normal map as a picture.
            const auto image{ ToNative( mImagePath ) };
            auto path{ image };
            path.replace_filename( image.stem().string() + kNormalsSuffix + ( asset::IsAsepriteFile( mImagePath ) ? ".png" : image.extension().string() ) );
            std::error_code error{};

            if ( std::filesystem::is_regular_file( path, error ) ) {
                const filesystem::Path file{ path };
                mNormals = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ file }, asset::TextureLoadDescription{
                    .mPath = file,
                    .mKind = asset::TextureKind::eNormal,
                } );
            }
        }

        const auto resource{ mNormals ? mNormals.GetIfReady() : nullptr };
        return resource ? resource->GetResource() : renderer::rhi::TextureHandle{};
    }

    auto SpriteSheet::GetOutline( const SpriteFrame &frame ) const -> eastl::span<const OutlineEdge> {
        if ( mOutlines.empty() ) {
            FindOutlines();
        }

        return mOutlines[static_cast<core::usize>( &frame - mFrames.data() )];
    }

    auto SpriteSheet::FindOutlines() const -> void {
        // Shadows don't need every pixel of a large picture.
        static constexpr core::i32 kMostCells{ 64 };
        static constexpr core::u8 kVisible{ 128 };

        mOutlines.resize( mFrames.size() );
        Pixels pixels{};

        try {
            pixels = ReadPixels();
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: {}", mImagePath.GetC_Str(), exception.what() );
            return;
        }

        const core::int2 last{ core::int2{ pixels.mSize } - 1 };

        for ( core::usize index{}; index < mFrames.size(); ++index ) {
            const auto &frame{ mFrames[index] };
            const core::int2 origin{ glm::round( core::float2{ frame.mUv.x, frame.mUv.y } * core::float2{ pixels.mSize } ) };
            const core::int2 size{ glm::max( core::int2{ frame.mPixels }, core::int2{ 1 } ) };
            const auto step{ ( std::max( size.x, size.y ) + kMostCells - 1 ) / kMostCells };
            const auto cells{ ( size + step - 1 ) / step };

            // The middle of a cell speaks for it. Cells count from below, pixels from above.
            mOutlines[index] = FindCellOutline( cells, [&]( const core::int2 &cell ) {
                const core::int2 place{ glm::clamp( origin + core::int2{ cell.x * step + step / 2, size.y - 1 - ( cell.y * step + step / 2 ) }, core::int2{ 0 }, last ) };
                return pixels.mTexels[( static_cast<core::usize>( place.y ) * pixels.mSize.x + static_cast<core::usize>( place.x ) ) * kChannels + 3] >= kVisible;
            } );

            for ( auto &edge: mOutlines[index] ) {
                const auto scale{ static_cast<core::f32>( step ) / core::float2{ size } };
                edge.mStart = glm::min( edge.mStart * scale, core::float2{ 1.0f } );
                edge.mEnd = glm::min( edge.mEnd * scale, core::float2{ 1.0f } );
            }
        }
    }

    auto SpriteSheet::ReadPixels() const -> Pixels {
        if ( mPixels ) {
            return *mPixels;
        }

        if ( asset::IsAsepriteFile( mImagePath ) ) {
            return eastl::move( *ReadAseprite( mImagePath )->mPixels );
        }

        const auto image{ asset::ProcessImage2D( mImagePath ) };
        const auto bytes{ core::usize{ image->mWidth } * image->mHeight * kChannels };

        if ( image->mFormat != asset::ImageFormat::eRGBA8_UINT || image->mBufferSpan->GetSize() < bytes ) {
            MKT_THROW_RUNTIME_ERROR( "its picture doesn't have 8 bits for each color." );
        }

        const auto *first{ static_cast<const core::u8 *>( image->mBufferSpan->GetData() ) };
        return Pixels{ .mSize = { image->mWidth, image->mHeight }, .mTexels = { first, first + bytes } };
    }

    auto SpriteSheet::MakePixelTexture() const -> renderer::rhi::TextureHandle {
        auto *rendering{ renderer::RenderSystem::GetPtr() };

        // A server has no pictures to show.
        if ( !rendering || !rendering->GetGpuDevice() ) {
            return {};
        }

        const auto device{ rendering->GetGpuDevice() };

        try {
            auto pixels{ ReadPixels() };
            SpreadColors( pixels.mSize, pixels.mTexels );

            auto texture{ device->CreateTexture( renderer::rhi::TextureCreateDescription{}
                .SetName( "Sprite pixels" )
                .SetWidth( pixels.mSize.x )
                .SetHeight( pixels.mSize.y )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest )
                .SetFormat( asset::GetTextureFormat( asset::ImageFormat::eRGBA8_UINT ) ) ) };

            asset::TextureUploader uploads{ *device };
            uploads.Write( texture, pixels.mTexels.data(), pixels.mTexels.size() );
            uploads.Submit();
            return texture;
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_ERROR( "Sprite sheet {}: {}", mImagePath.GetC_Str(), exception.what() );
            return {};
        }
    }

    // ---------------------------------------------------------------- SpriteSheetFile

    static constexpr eastl::array<core::cstr, 2> kLookNames{ "Smooth", "Pixels" };
    static constexpr eastl::array<core::cstr, static_cast<core::usize>( SpriteCut::eCount )> kCutNames{ "Grid", "Gaps", "Hand" };

    template<typename Enum, core::usize Count>
    static auto ReadName( const yaml::Node &node, const eastl::array<core::cstr, Count> &names, const Enum fallback ) -> Enum {
        const auto text{ node.as<std::string>( "" ) };
        const auto found{ eastl::find_if( names.begin(), names.end(), [&text]( const core::cstr name ) { return text == name; } ) };
        return found != names.end() ? static_cast<Enum>( found - names.begin() ) : fallback;
    }

    static auto ReadPixels( const yaml::Node &node, const core::int2 &fallback ) -> core::int2 {
        return node && node.IsSequence() && node.size() == 2 ? core::int2{ node[0].as<core::i32>( 0 ), node[1].as<core::i32>( 0 ) } : fallback;
    }

    static auto WritePixels( yaml::Emitter &out, const core::cstr key, const core::int2 &value ) -> void {
        out << yaml::kKey << key << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << value.x << value.y << yaml::kEndSequence;
    }

    auto WriteSpriteAnimation( yaml::Emitter &out, const SpriteAnimation &animation ) -> void {
        out << yaml::kBeginMap;
        out << yaml::kKey << "Name" << yaml::kValue << animation.mName.c_str();
        out << yaml::kKey << "Frames" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence;

        for ( const auto &frame: animation.mFrames ) {
            out << frame.c_str();
        }

        out << yaml::kEndSequence;
        out << yaml::kKey << "FramesPerSecond" << yaml::kValue << animation.mFramesPerSecond;
        out << yaml::kKey << "Looping" << yaml::kValue << animation.mLooping;

        if ( !animation.mSeconds.empty() ) {
            out << yaml::kKey << "Seconds" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence;

            for ( const auto seconds: animation.mSeconds ) {
                out << seconds;
            }

            out << yaml::kEndSequence;
        }

        if ( !animation.mEvents.empty() ) {
            out << yaml::kKey << "Events" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &event: animation.mEvents ) {
                out << yaml::kFlow << yaml::kBeginMap;
                out << yaml::kKey << "Frame" << yaml::kValue << event.mFrame;
                out << yaml::kKey << "Name" << yaml::kValue << event.mName.c_str();
                out << yaml::kEndMap;
            }

            out << yaml::kEndSequence;
        }

        out << yaml::kEndMap;
    }

    auto ReadSpriteAnimation( const yaml::Node &node ) -> SpriteAnimation {
        SpriteAnimation animation{
            .mName = node["Name"].as<std::string>( "" ).c_str(),
            .mFramesPerSecond = node["FramesPerSecond"].as<core::f32>( 10.0f ),
            .mLooping = node["Looping"].as<bool>( true ),
        };

        for ( const auto &frame: node["Frames"] ) {
            animation.mFrames.push_back( frame.as<std::string>( "" ).c_str() );
        }

        if ( const auto seconds{ node["Seconds"] }; seconds && seconds.IsSequence() ) {
            for ( const auto &entry: seconds ) {
                animation.mSeconds.push_back( entry.as<core::f32>( 0.0f ) );
            }
        }

        if ( const auto events{ node["Events"] }; events && events.IsSequence() ) {
            for ( const auto &event: events ) {
                animation.mEvents.push_back( { .mFrame = event["Frame"].as<core::u32>( 0 ), .mName = event["Name"].as<std::string>( "" ).c_str() } );
            }
        }

        return animation;
    }

    auto SpriteSheetFile::Load( const filesystem::Path &path ) -> SpriteSheetFile {
        const auto source{ ToNative( path ) };
        const auto node{ core::YamlParser::ParseFile( source ) };
        SpriteSheetFile file{};
        const auto image{ node["Image"].as<std::string>( "" ) };
        file.mImage = image.empty() ? filesystem::Path{} : filesystem::Path{ source.parent_path() / std::filesystem::path{ std::u8string{ image.begin(), image.end() } } };
        file.mLook = ReadName( node["Look"], kLookNames, file.mLook );
        file.mCut = ReadName( node["Cut"], kCutNames, file.mCut );
        file.mCellSize = glm::max( ReadPixels( node["CellSize"], file.mCellSize ), core::int2{ 1 } );
        file.mCellGap = glm::max( ReadPixels( node["CellGap"], {} ), core::int2{ 0 } );
        file.mMargin = glm::max( ReadPixels( node["Margin"], {} ), core::int2{ 0 } );

        if ( const auto sprites{ node["Sprites"] }; sprites && sprites.IsSequence() ) {
            for ( const auto &sprite: sprites ) {
                file.mSprites.push_back( {
                    .mName = sprite["Name"].as<std::string>( "" ).c_str(),
                    .mPosition = ReadPixels( sprite["Position"], {} ),
                    .mSize = glm::max( ReadPixels( sprite["Size"], {} ), core::int2{ 1 } ),
                } );
            }
        }

        if ( const auto animations{ node["Animations"] }; animations && animations.IsSequence() ) {
            for ( const auto &animation: animations ) {
                file.mAnimations.push_back( ReadSpriteAnimation( animation ) );
            }
        }

        return file;
    }

    auto SpriteSheetFile::Save( const filesystem::Path &path ) const -> bool {
        std::error_code error{};
        const auto image{ std::filesystem::proximate( ToNative( mImage ), ToNative( path ).parent_path(), error ).generic_u8string() };
        yaml::Emitter out{};
        out << yaml::kBeginMap;
        out << yaml::kKey << "Image" << yaml::kValue << std::string{ image.begin(), image.end() };
        out << yaml::kKey << "Look" << yaml::kValue << kLookNames[static_cast<core::usize>( mLook )];
        out << yaml::kKey << "Cut" << yaml::kValue << kCutNames[static_cast<core::usize>( mCut )];
        WritePixels( out, "CellSize", mCellSize );
        WritePixels( out, "CellGap", mCellGap );
        WritePixels( out, "Margin", mMargin );
        out << yaml::kKey << "Sprites" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &sprite: mSprites ) {
            out << yaml::kBeginMap;
            out << yaml::kKey << "Name" << yaml::kValue << sprite.mName.c_str();
            WritePixels( out, "Position", sprite.mPosition );
            WritePixels( out, "Size", sprite.mSize );
            out << yaml::kEndMap;
        }

        out << yaml::kEndSequence;
        out << yaml::kKey << "Animations" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &animation: mAnimations ) {
            WriteSpriteAnimation( out, animation );
        }

        out << yaml::kEndSequence << yaml::kEndMap;
        const std::string text{ out.c_str() };
        return filesystem::ReplaceFileContents( path, text.data(), text.size() );
    }

    // ---------------------------------------------------------------- Cutting

    auto SpriteImage::IsVisible( const core::i32 x, const core::i32 y ) const -> bool {
        const bool isInside{ x >= 0 && y >= 0 && x < static_cast<core::i32>( mSize.x ) && y < static_cast<core::i32>( mSize.y ) };
        return isInside && mTexels[( static_cast<core::usize>( y ) * mSize.x + static_cast<core::usize>( x ) ) * kChannels + 3] != 0;
    }

    static auto HasVisiblePixel( const SpriteImage &image, const core::int2 &position, const core::int2 &size ) -> bool {
        for ( auto y{ position.y }; y < position.y + size.y; ++y ) {
            for ( auto x{ position.x }; x < position.x + size.x; ++x ) {
                if ( image.IsVisible( x, y ) ) {
                    return true;
                }
            }
        }

        return false;
    }

    static auto CutGrid( const SpriteSheetFile &file, const SpriteImage &image ) -> eastl::vector<SpriteRectangle> {
        const auto cell{ glm::max( file.mCellSize, core::int2{ 1 } ) };
        const auto step{ cell + glm::max( file.mCellGap, core::int2{ 0 } ) };
        const core::int2 end{ core::int2{ image.mSize } - file.mMargin - cell };
        eastl::vector<SpriteRectangle> sprites{};

        for ( auto y{ file.mMargin.y }; y <= end.y; y += step.y ) {
            for ( auto x{ file.mMargin.x }; x <= end.x; x += step.x ) {
                if ( HasVisiblePixel( image, { x, y }, cell ) ) {
                    sprites.push_back( { .mPosition = { x, y }, .mSize = cell } );
                }
            }
        }

        return sprites;
    }

    /** What touches, also at a corner, as one rectangle: the last place is the last pixel in it. */
    struct Island {
        core::int2 mFirst{};
        core::int2 mLast{};
    };

    static auto FindIslands( const SpriteImage &image ) -> eastl::vector<Island> {
        const core::int2 size{ image.mSize };
        eastl::vector<core::u8> isSeen( core::usize{ image.mSize.x } * image.mSize.y );
        eastl::vector<Island> islands{};
        eastl::vector<core::int2> open{};
        const auto visit{ [&]( const core::int2 &place ) {
            auto &seen{ isSeen[static_cast<core::usize>( place.y ) * image.mSize.x + static_cast<core::usize>( place.x )] };
            const bool isNew{ seen == 0 && image.IsVisible( place.x, place.y ) };
            seen = 1;

            if ( isNew ) {
                open.push_back( place );
            }
        } };

        for ( core::int2 start{}; start.y < size.y; ++start.y ) {
            for ( start.x = 0; start.x < size.x; ++start.x ) {
                visit( start );

                if ( open.empty() ) {
                    continue;
                }

                Island island{ .mFirst = start, .mLast = start };

                while ( !open.empty() ) {
                    const auto place{ open.back() };
                    open.pop_back();
                    island.mFirst = glm::min( island.mFirst, place );
                    island.mLast = glm::max( island.mLast, place );

                    for ( core::i32 y{ std::max( place.y - 1, 0 ) }; y <= std::min( place.y + 1, size.y - 1 ); ++y ) {
                        for ( core::i32 x{ std::max( place.x - 1, 0 ) }; x <= std::min( place.x + 1, size.x - 1 ); ++x ) {
                            visit( { x, y } );
                        }
                    }
                }

                islands.push_back( island );
            }
        }

        return islands;
    }

    // Parts of one sprite, such as a flying spark, whose rectangles come closer than the gap. Joined ones are larger and may reach others.
    static auto JoinIslands( eastl::vector<Island> &islands, const core::int2 &gap ) -> void {
        for ( bool hasChanged{ true }; hasChanged; ) {
            hasChanged = false;

            for ( core::usize index{}; index < islands.size(); ++index ) {
                for ( auto other{ index + 1 }; other < islands.size(); ) {
                    auto &island{ islands[index] };
                    const auto distance{ glm::max( islands[other].mFirst - island.mLast, island.mFirst - islands[other].mLast ) - 1 };

                    if ( distance.x > gap.x || distance.y > gap.y ) {
                        ++other;
                        continue;
                    }

                    island.mFirst = glm::min( island.mFirst, islands[other].mFirst );
                    island.mLast = glm::max( island.mLast, islands[other].mLast );
                    islands.erase_unsorted( islands.begin() + static_cast<ptrdiff_t>( other ) );
                    hasChanged = true;
                }
            }
        }
    }

    // Like words on a page: in lines from the top, each from the left.
    static auto SortByLines( eastl::vector<Island> &islands ) -> void {
        std::sort( islands.begin(), islands.end(), []( const Island &left, const Island &right ) {
            return left.mFirst.y != right.mFirst.y ? left.mFirst.y < right.mFirst.y : left.mFirst.x < right.mFirst.x;
        } );

        for ( auto first{ islands.begin() }; first != islands.end(); ) {
            auto bottom{ first->mLast.y };
            auto last{ first };

            // A line goes on as long as the next sprite's middle is above the line's bottom.
            while ( last != islands.end() && ( last->mFirst.y + last->mLast.y ) / 2 <= bottom ) {
                bottom = std::max( bottom, last->mLast.y );
                ++last;
            }

            last = last == first ? first + 1 : last;
            std::sort( first, last, []( const Island &left, const Island &right ) { return left.mFirst.x < right.mFirst.x; } );
            first = last;
        }
    }

    auto CutSprites( const SpriteSheetFile &file, const SpriteImage &image, const eastl::string_view name ) -> eastl::vector<SpriteRectangle> {
        eastl::vector<SpriteRectangle> sprites{};

        switch ( file.mCut ) {
            case SpriteCut::eGrid: sprites = CutGrid( file, image ); break;
            case SpriteCut::eGaps: {
                auto islands{ FindIslands( image ) };
                JoinIslands( islands, glm::max( file.mCellGap, core::int2{ 0 } ) );
                SortByLines( islands );

                for ( const auto &island: islands ) {
                    sprites.push_back( { .mPosition = island.mFirst, .mSize = island.mLast - island.mFirst + 1 } );
                }

                break;
            }
            default: return file.mSprites;
        }

        for ( core::usize index{}; index < sprites.size(); ++index ) {
            sprites[index].mName = string::Format( "{}_{}", name, index );
        }

        return sprites;
    }

}// namespace mikoto::scene
