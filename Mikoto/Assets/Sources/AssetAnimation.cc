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

#include <array>
#include <bit>
#include <cstring>
#include <filesystem>
#include <limits>
#include <mutex>

#include <nlohmann/json.hpp>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>

#include <Core/Exception.hh>
#include <Filesystem/File.hh>
#include <Filesystem/SavedPath.hh>

#include <Animation/Utility.hh>
#include <Assets/AnimationFactory.hh>
#include <Assets/AssetAnimation.hh>

#include <Logging/Logger.hh>

namespace mikoto::asset {

    static constexpr std::array<char, 8> kAnimationMagic{ 'M', 'K', 'T', 'A', 'N', 'I', 'M', '\0' };
    static constexpr core::u32 kAnimationVersion{ 1 };
    // Magic, version, metadata length, payload length and payload checksum.
    static constexpr core::usize kAnimationVersionOffset{ 8 };
    static constexpr core::usize kAnimationMetadataOffset{ 12 };
    static constexpr core::usize kAnimationPayloadLengthOffset{ 16 };
    static constexpr core::usize kAnimationChecksumOffset{ 24 };
    static constexpr core::usize kAnimationHeaderBytes{ 32 };

    template<typename Integer>
    static auto AppendAnimationInteger( eastl::string &bytes, Integer value ) -> void {
        if constexpr ( std::endian::native == std::endian::big ) {
            value = std::byteswap( value );
        }
        bytes.append( reinterpret_cast<const char *>( &value ), sizeof( value ) );
    }

    template<typename Integer>
    static auto ReadAnimationInteger( const char *bytes ) -> Integer {
        Integer value{};
        std::memcpy( &value, bytes, sizeof( value ) );
        if constexpr ( std::endian::native == std::endian::big ) {
            value = std::byteswap( value );
        }
        return value;
    }

    static auto ResolveAnimationPath( const filesystem::Path &asset, const std::string &value ) -> filesystem::Path {
        return filesystem::Path{ filesystem::ResolveSavedPath( value, asset.GetDirectory().GetPathTyped<std::filesystem::path>() ) };
    }

    static auto RelativeAnimationPath( const filesystem::Path &asset, const filesystem::Path &source ) -> std::string {
        return filesystem::MakeSavedPath( source.GetPathTyped<std::filesystem::path>(), asset.ToAbsolute().GetDirectory().GetPathTyped<std::filesystem::path>() );
    }

    // By name, a time and a value after the other. Clips without morph targets have none.
    static auto ReadAnimationCurves( const nlohmann::json &metadata ) -> eastl::vector<animation::ClipCurve> {
        eastl::vector<animation::ClipCurve> curves{};
        const auto stored{ metadata.find( "Curves" ) };

        if ( stored == metadata.end() || !stored->is_object() ) {
            return curves;
        }

        for ( const auto &[name, keys]: stored->items() ) {
            auto &curve{ curves.emplace_back() };
            curve.mName = name.c_str();

            for ( core::usize index{}; index + 1 < keys.size(); index += 2 ) {
                curve.mKeys.push_back( { .mTime = keys[index].get<core::f32>(), .mValue = keys[index + 1].get<core::f32>() } );
            }
        }

        return curves;
    }

    Animation::Animation( const AnimationLoadDescription &description )
        : mPath{ description.mPath } {
        const filesystem::File file{ description.mPath };
        const auto &bytes{ file.GetContentsString() };
        if ( bytes.size() < kAnimationHeaderBytes || std::memcmp( bytes.data(), kAnimationMagic.data(), kAnimationMagic.size() ) != 0 ||
             ReadAnimationInteger<core::u32>( bytes.data() + kAnimationVersionOffset ) != kAnimationVersion ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported or truncated Mikoto animation asset." );
        }

        const auto metadataBytes{ ReadAnimationInteger<core::u32>( bytes.data() + kAnimationMetadataOffset ) };
        const auto payloadBytes{ ReadAnimationInteger<core::u64>( bytes.data() + kAnimationPayloadLengthOffset ) };
        const auto checksum{ ReadAnimationInteger<core::u64>( bytes.data() + kAnimationChecksumOffset ) };
        if ( payloadBytes < 16 || metadataBytes > bytes.size() - kAnimationHeaderBytes ||
             payloadBytes != bytes.size() - kAnimationHeaderBytes - metadataBytes ) {
            MKT_THROW_RUNTIME_ERROR( "Animation asset lengths do not match its stored payload." );
        }
        const auto *payload{ bytes.data() + kAnimationHeaderBytes + metadataBytes };
        if ( animation::HashAnimationData( 0, payload, static_cast<core::usize>( payloadBytes ) ) != checksum ) {
            MKT_THROW_RUNTIME_ERROR( "Animation asset payload checksum does not match." );
        }

        const auto metadata = nlohmann::json::parse( bytes.data() + kAnimationHeaderBytes, payload );
        mImport.mSource = ResolveAnimationPath( description.mPath, metadata.at( "Source" ).get<std::string>() );
        mImport.mSkeletonModel = ResolveAnimationPath( description.mPath, metadata.at( "SkeletonModel" ).get<std::string>() );
        mImport.mName = metadata.at( "Name" ).get<std::string>().c_str();
        mImport.mClipIndex = metadata.at( "ClipIndex" ).get<core::u32>();
        mImport.mRigIndex = metadata.at( "RigIndex" ).get<core::u32>();
        mImport.mSampleRate = metadata.at( "SampleRate" ).get<core::f32>();
        mImport.mStartTime = metadata.at( "StartTime" ).get<core::f32>();
        mImport.mEndTime = metadata.at( "EndTime" ).get<core::f32>();
        mSkeletonSignature = metadata.at( "SkeletonSignature" ).get<core::u64>();
        mChannelCount = metadata.at( "Channels" ).get<core::u32>();

        // Size and checksum are checked before the Ozz archive reader, which
        // assumes a complete stream. Loading a baked clip never visits its source.
        ozz::io::MemoryStream stream{};
        stream.Write( payload, static_cast<core::usize>( payloadBytes ) );
        stream.Seek( 0, ozz::io::Stream::kSet );
        ozz::io::IArchive archive{ &stream };
        if ( !archive.TestTag<ozz::animation::Animation>() ) {
            MKT_THROW_RUNTIME_ERROR( "Animation asset does not contain an Ozz runtime clip." );
        }
        auto data{ ozz::make_unique<ozz::animation::Animation>() };
        archive >> *data;
        mOwnedResource = eastl::make_unique<animation::SkinnedAnimation>( eastl::move( data ) );
        mOwnedResource->SetCurves( ReadAnimationCurves( metadata ) );
        mResource = mOwnedResource.get();
        if ( mResource->GetDuration() <= 0 || GetTrackCount() != metadata.at( "Tracks" ).get<core::u32>() ) {
            MKT_THROW_RUNTIME_ERROR( "Animation asset track metadata does not match its runtime clip." );
        }
    }

    Animation::Animation( ModelHandle model, const AnimationLoadDescription &description )
        : mModel{ eastl::move( model ) } {
        if ( !mModel ) {
            MKT_THROW_RUNTIME_ERROR( "Animation requires a loaded model." );
        }
        if ( description.mName.empty() ) {
            const auto &clips{ mModel->GetAnimations( description.mRigIndex ) };
            if ( clips.size() != 1 ) {
                MKT_THROW_RUNTIME_ERROR( "Specify an animation name when the model does not contain exactly one clip." );
            }
            mResource = clips.begin()->second.get();
        }
        else {
            mResource = mModel->FindAnimation( description.mName, description.mRigIndex );
        }
        const auto *skeleton{ mModel->GetSkeleton( description.mRigIndex ) };
        if ( !mResource || !skeleton ) {
            MKT_THROW_RUNTIME_ERROR( "Requested animation or rig is missing from the model." );
        }
        mImport.mSource = description.mPath;
        mImport.mSkeletonModel = mModel->GetPath();
        mImport.mName = mResource->GetName();
        mImport.mRigIndex = description.mRigIndex;
        mSkeletonSignature = skeleton->GetSignature();
    }

    Animation::Animation( ozz::unique_ptr<ozz::animation::Animation> data,
        const AnimationImportDescription &description, core::u64 skeletonSignature, core::u32 channels, eastl::vector<animation::ClipCurve> curves )
        : mChannelCount{ channels },
          mSkeletonSignature{ skeletonSignature },
          mImport{ description },
          mOwnedResource{ eastl::make_unique<animation::SkinnedAnimation>( eastl::move( data ) ) },
          mResource{ mOwnedResource.get() } {
        mOwnedResource->SetCurves( eastl::move( curves ) );
    }

    Animation::~Animation() = default;

    auto Animation::Save( const filesystem::Path &path ) const -> void {
        if ( !mResource || !mResource->GetOzzAnimation() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot save an empty animation." );
        }
        ozz::io::MemoryStream stream{};
        {
            ozz::io::OArchive archive{ &stream };
            archive << *mResource->GetOzzAnimation();
        }
        eastl::string payload( static_cast<core::usize>( stream.Size() ), '\0' );
        stream.Seek( 0, ozz::io::Stream::kSet );
        stream.Read( payload.data(), payload.size() );
        nlohmann::json metadata{
            { "Name", mImport.mName.c_str() },
            { "Source", RelativeAnimationPath( path, mImport.mSource ) },
            { "SkeletonModel", RelativeAnimationPath( path, mImport.mSkeletonModel ) },
            { "ClipIndex", mImport.mClipIndex },
            { "RigIndex", mImport.mRigIndex },
            { "SampleRate", mImport.mSampleRate },
            { "StartTime", mImport.mStartTime },
            { "EndTime", mImport.mEndTime },
            { "SkeletonSignature", mSkeletonSignature },
            { "Channels", mChannelCount },
            { "Tracks", GetTrackCount() }
        };

        for ( const auto &curve: mResource->GetCurves() ) {
            auto &keys{ metadata["Curves"][curve.mName.c_str()] };

            for ( const auto &key: curve.mKeys ) {
                keys.push_back( key.mTime );
                keys.push_back( key.mValue );
            }
        }

        const auto document{ metadata.dump() };
        if ( document.size() > std::numeric_limits<core::u32>::max() ) {
            MKT_THROW_RUNTIME_ERROR( "Animation metadata exceeds the file format's capacity." );
        }
        eastl::string bytes{ kAnimationMagic.data(), kAnimationMagic.size() };
        AppendAnimationInteger( bytes, kAnimationVersion );
        AppendAnimationInteger( bytes, static_cast<core::u32>( document.size() ) );
        AppendAnimationInteger( bytes, static_cast<core::u64>( payload.size() ) );
        AppendAnimationInteger( bytes, animation::HashAnimationData( 0, payload.data(), payload.size() ) );
        bytes.append( document.data(), document.size() );
        bytes.append( payload );
        filesystem::File file{ path, true };
        file.Write( bytes.data(), bytes.size() );
    }

    auto Animation::Refit( const Model &model ) -> bool {
        static std::mutex mutex{};
        const std::scoped_lock lock{ mutex };
        const auto *skeleton{ model.GetSkeleton( mImport.mRigIndex ) };

        if ( !skeleton || mPath.IsEmpty() || IsCompatible( *skeleton ) ) {
            return skeleton && IsCompatible( *skeleton );
        }

        // Another character's clip has to be retargeted, which baking does not do.
        std::error_code error{};
        const auto isSameModel{ std::filesystem::equivalent( mImport.mSkeletonModel.GetPathTyped<std::filesystem::path>(), model.GetPath().GetPathTyped<std::filesystem::path>(), error ) };

        if ( error || !isSameModel || !mImport.mSource.Exists() ) {
            return false;
        }

        try {
            auto baked{ AnimationFactory::Import( mImport, *skeleton ) };
            mChannelCount = baked->mChannelCount;
            mSkeletonSignature = baked->mSkeletonSignature;
            mOwnedResource = eastl::move( baked->mOwnedResource );
            mResource = mOwnedResource.get();
            Save( mPath );
            MKT_CORE_LOGGER_INFO( "The skeleton of '{}' has changed, so '{}' was baked again.", model.GetPath().GetFilename(), mPath.GetFilename() );
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_WARN( "'{}' could not be baked again: {}", mPath.GetC_Str(), exception.what() );
        }

        return IsCompatible( *skeleton );
    }

    auto Animation::GetResource() const -> const animation::SkinnedAnimation * {
        return mResource;
    }

    auto Animation::GetModel() const -> ModelHandle {
        return mModel;
    }

    auto Animation::GetImportDescription() const -> const AnimationImportDescription & {
        return mImport;
    }

    auto Animation::GetChannelCount() const -> core::u32 {
        return mChannelCount;
    }

    auto Animation::GetTrackCount() const -> core::u32 {
        return mResource ? static_cast<core::u32>( mResource->GetOzzAnimation()->num_tracks() ) : 0;
    }

    auto Animation::IsCompatible( const animation::Skeleton &skeleton ) const -> bool {
        return skeleton.GetSignature() == mSkeletonSignature && skeleton.GetOzzSkeleton() &&
               static_cast<core::u32>( skeleton.GetOzzSkeleton()->num_joints() ) == GetTrackCount();
    }

    auto Animation::GetResidentMemoryUsage() const -> AssetMemoryUsage {
        // Model sub-assets count their shared payload in the model registry.
        return { sizeof( *this ) + ( mOwnedResource ? mResource->GetOzzAnimation()->size() : 0 ), 0 };
    }
}// namespace mikoto::asset
