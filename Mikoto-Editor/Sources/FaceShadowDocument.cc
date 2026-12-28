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

#include <filesystem>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Application/FaceShadowDocument.hh>
#include <Application/FaceShadowView.hh>
#include <Application/ParallelRows.hh>

#include <Assets/ImageProcessing.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // A saved map counts as mirrored if no more than this share of its texels says otherwise.
    static constexpr f32 kMirroredTolerance{ 0.02f };

    static constexpr f32 kHalf{ 0.5f };
    static constexpr f32 kWhite{ 255.0f };

    // =================================================
    // Pictures

    // A channel of a picture for each texel of the face's texture, 0 to 1.
    MKT_NODISCARD static auto ReadChannel( const asset::Image &image, const u32 size, const i32 channel ) -> eastl::vector<f32> {
        const bool isFloat{ image.mFormat == asset::ImageFormat::eRGBA32_FLOAT };
        const glm::ivec2 last{ static_cast<i32>( image.mWidth ) - 1, static_cast<i32>( image.mHeight ) - 1 };
        const float2 scale{ float2{ image.mWidth, image.mHeight } / static_cast<f32>( size ) };
        eastl::vector<f32> values( static_cast<usize>( size ) * size );

        const auto read{ [&]( const glm::ivec2 &place ) {
            const auto at{ glm::clamp( place, glm::ivec2{ 0 }, last ) };
            const auto index{ ( static_cast<usize>( at.y ) * image.mWidth + at.x ) * 4 + channel };
            return isFloat ? static_cast<const f32 *>( image.mBufferSpan->GetData() )[index] : static_cast<const ubyte *>( image.mBufferSpan->GetData() )[index] / kWhite;
        } };

        RunRows( size, [&]( const u32 begin, const u32 end ) {
            for ( u32 row{ begin }; row < end; ++row ) {
                for ( u32 column{}; column < size; ++column ) {
                    const float2 place{ ( float2{ column, row } + kHalf ) * scale - kHalf };
                    const glm::ivec2 low{ glm::floor( place ) };
                    const float2 share{ place - float2{ low } };
                    values[static_cast<usize>( row ) * size + column] = glm::mix(
                        glm::mix( read( low ), read( low + glm::ivec2{ 1, 0 } ), share.x ),
                        glm::mix( read( low + glm::ivec2{ 0, 1 } ), read( low + glm::ivec2{ 1, 1 } ), share.x ), share.y );
                }
            }
        } );

        return values;
    }

    // With 16 bits where the file has them.
    MKT_NODISCARD static auto ReadPicture( const filesystem::Path &path ) -> asset::ImageHandle {
        auto image{ asset::ProcessImage2D( path, true ) };

        if ( !image || ( image->mFormat != asset::ImageFormat::eRGBA8_UINT && image->mFormat != asset::ImageFormat::eRGBA32_FLOAT ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "{}: {}", MKT_LOC( "face_shadow_unreadable" ), path.GetFilename() ) );
        }

        return image;
    }

    static auto MirrorRows( eastl::vector<f32> &values, const u32 size ) -> void {
        for ( u32 row{}; row < size; ++row ) {
            auto *first{ values.data() + static_cast<usize>( row ) * size };
            eastl::reverse( first, first + size );
        }
    }

    // Light from the right reaches the picture's right half longer.
    MKT_NODISCARD static auto IsLitFromLeft( const FaceTexels &texels, const eastl::vector<f32> &values ) -> bool {
        f64 balance{};

        for ( usize texel{}; texel < values.size(); ++texel ) {
            balance += texels.mIsCovered[texel] ? values[texel] * glm::clamp( texels.mPlaces[texel].x, -1.0f, 1.0f ) : 0.0f;
        }

        return balance < 0.0;
    }

    // =================================================
    // The document

    FaceShadowDocument::FaceShadowDocument( FaceShadowModel model ) : mModel{ eastl::move( model ) } {
        mTexels = BakeFaceTexels( mModel, kStandardSize );
        mMap = FaceShadowMap{ mTexels, kStandardAngles };
    }

    auto FaceShadowDocument::Open( const filesystem::Path &path, const bool hasBothSides ) -> void {
        const auto image{ ReadPicture( path ) };
        u32 size{ kSizes.front() };

        for ( const auto candidate: kSizes ) {
            size = candidate <= image->mWidth ? candidate : size;
        }

        if ( size != mTexels.mSize ) {
            mTexels = BakeFaceTexels( mModel, size );
        }

        auto right{ ReadChannel( *image, size, 0 ) };

        if ( !hasBothSides && IsLitFromLeft( mTexels, right ) ) {
            MirrorRows( right, size );
        }

        mMap = FaceShadowMap::Read( mTexels, mMap.GetAngles(), right, {} );

        if ( hasBothSides ) {
            auto map{ FaceShadowMap::Read( mTexels, mMap.GetAngles(), right, ReadChannel( *image, size, 1 ) ) };
            const auto &left{ map.GetCounts( mTexels, FaceLightSide::eLeft ) };
            const auto &mirrored{ mMap.GetCounts( mTexels, FaceLightSide::eLeft ) };
            usize different{};
            usize covered{};

            for ( usize texel{}; texel < left.size(); ++texel ) {
                covered += mTexels.mIsCovered[texel] ? 1 : 0;
                different += mTexels.mIsCovered[texel] && left[texel] != mirrored[texel] ? 1 : 0;
            }

            if ( static_cast<f32>( different ) > static_cast<f32>( covered ) * kMirroredTolerance ) {
                mMap = eastl::move( map );
            }
        }

        MarkChanged();
    }

    auto FaceShadowDocument::OpenPictures( const filesystem::Path &folder ) -> void {
        eastl::vector<filesystem::Path> files{};
        std::error_code error{};

        for ( const auto &entry: std::filesystem::directory_iterator{ folder.GetPathTyped<std::filesystem::path>(), error } ) {
            const auto extension{ entry.path().extension().string() };

            if ( extension == ".png" || extension == ".PNG" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp" ) {
                files.emplace_back( entry.path() );
            }
        }

        if ( files.size() < 2 || files.size() > FaceShadowMap::kMostAngles ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( fmt::runtime( MKT_LOC( "face_shadow_picture_count" ).c_str() ), FaceShadowMap::kMostAngles, files.size() ) );
        }

        // "2.png" comes before "10.png".
        eastl::sort( files.begin(), files.end(), []( const auto &left, const auto &right ) {
            const eastl::string first{ left.GetFilename() };
            const eastl::string second{ right.GetFilename() };
            return first.size() != second.size() ? first.size() < second.size() : first < second;
        } );

        eastl::vector<eastl::vector<f32>> pictures{};

        for ( const auto &file: files ) {
            pictures.push_back( ReadChannel( *ReadPicture( file ), mTexels.mSize, 0 ) );
        }

        mMap = FaceShadowMap::ReadPictures( mTexels, pictures );
        MarkChanged();
    }

    auto FaceShadowDocument::Save( const filesystem::Path &path ) const -> void {
        const auto pixels{ MakeMapPicture( mTexels, GetValues( FaceLightSide::eRight ), GetValues( FaceLightSide::eLeft ), false ) };
        std::error_code error{};
        std::filesystem::create_directories( path.GetPathTyped<std::filesystem::path>().parent_path(), error );
        asset::WriteImage( path, pixels.data(), mTexels.mSize, mTexels.mSize, asset::ImageFormat::eRGBA8_UINT );
    }

    auto FaceShadowDocument::SetSize( const u32 size ) -> void {
        if ( size == mTexels.mSize ) {
            return;
        }

        auto texels{ BakeFaceTexels( mModel, size ) };
        mMap = mMap.Convert( mTexels, texels, mMap.GetAngles() );
        mTexels = eastl::move( texels );
        MarkChanged();
    }

    auto FaceShadowDocument::SetAngles( const u32 angles ) -> void {
        if ( angles != mMap.GetAngles() ) {
            mMap = mMap.Convert( mTexels, mTexels, angles );
            MarkChanged();
        }
    }

    auto FaceShadowDocument::SetHasOwnSides( const bool value ) -> void {
        if ( value != mMap.HasOwnSides() ) {
            mMap.SetHasOwnSides( mTexels, value );
            MarkChanged();
        }
    }

    auto FaceShadowDocument::GetKeptSide( const FaceLightSide side ) const -> FaceLightSide {
        return mMap.HasOwnSides() ? side : FaceLightSide::eRight;
    }

    auto FaceShadowDocument::CopyToNext( const FaceLightSide side, const u32 angle ) -> void {
        mMap.CopyToNext( GetKeptSide( side ), angle );
        MarkChanged();
    }

    auto FaceShadowDocument::ResetToBall( const FaceLightSide side, const u32 angle ) -> void {
        mMap.ResetToBall( mTexels, GetKeptSide( side ), angle );
        MarkChanged();
    }

    auto FaceShadowDocument::Restore( const State &state ) -> void {
        if ( state.mSize != mTexels.mSize ) {
            mTexels = BakeFaceTexels( mModel, state.mSize );
        }

        mMap = FaceShadowMap::Unpack( state.mMap );
        MarkChanged();
    }

    auto FaceShadowDocument::Capture() const -> State {
        return { .mSize = mTexels.mSize, .mMap = mMap.Pack() };
    }

    auto FaceShadowDocument::MarkChanged() -> void {
        ++mRevision;
    }

    auto FaceShadowDocument::GetModel() const -> const FaceShadowModel & {
        return mModel;
    }

    auto FaceShadowDocument::GetTexels() const -> const FaceTexels & {
        return mTexels;
    }

    auto FaceShadowDocument::GetMap() const -> const FaceShadowMap & {
        return mMap;
    }

    auto FaceShadowDocument::GetValues( const FaceLightSide side ) const -> const eastl::vector<f32> & {
        const auto index{ static_cast<usize>( side ) };

        if ( mValueRevisions[index] != mRevision ) {
            mValues[index] = mMap.Blend( mTexels, side );
            mValueRevisions[index] = mRevision;
        }

        return mValues[index];
    }

    auto FaceShadowDocument::GetRevision() const -> u64 {
        return mRevision;
    }
}// namespace mikoto::editor
