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
#include <fstream>
#include <string>
#include <system_error>

#include <yaml-cpp/yaml.h>

#include <ankerl/unordered_dense.h>

#include <Logging/Logger.hh>

#include <MediaPlayer/Video/VideoMaterial.hh>

namespace mikoto::mediaplayer {

    using namespace mikoto::core;

    static constexpr i32 kVideoMaterialVersion{ 1 };

    // Typical white luminance of each kind of display, in nits.
    static constexpr f32 kMonitorNits{ 250.0f };
    static constexpr f32 kTelevisionNits{ 400.0f };
    static constexpr f32 kLedBillboardNits{ 5000.0f };
    static constexpr f32 kProjectorScreenNits{ 50.0f };
    static constexpr f32 kCrtNits{ 120.0f };

    auto MakeVideoMaterialPreset( const VideoMaterialPreset preset ) -> VideoMaterialDescription {
        VideoMaterialDescription description{};

        switch ( preset ) {
            case VideoMaterialPreset::eMonitor:
                description.mLuminance = kMonitorNits;
                description.mFit = VideoFit::eFit;
                description.mLook = VideoDisplayLook::eLcd;
                description.mLookStrength = 0.35f;
                description.mViewAngleFalloff = 0.2f;
                break;

            case VideoMaterialPreset::eTelevision:
                description.mLuminance = kTelevisionNits;
                description.mFit = VideoFit::eFit;
                description.mLook = VideoDisplayLook::eLcd;
                description.mLookStrength = 0.25f;
                description.mViewAngleFalloff = 0.3f;
                break;

            case VideoMaterialPreset::eLedBillboard:
                description.mLuminance = kLedBillboardNits;
                description.mFit = VideoFit::eFill;
                description.mLook = VideoDisplayLook::eLedWall;
                description.mLookStrength = 0.8f;
                description.mViewAngleFalloff = 0.5f;
                break;

            case VideoMaterialPreset::eProjector:
                description.mMode = VideoOutputMode::eBaseColor;
                description.mLuminance = kProjectorScreenNits;
                description.mFit = VideoFit::eFit;
                description.mOffState = VideoOffState::eOffColor;
                description.mOffColor = float3{ 0.8f };
                break;

            case VideoMaterialPreset::eCrt:
                description.mLuminance = kCrtNits;
                description.mScreenAspect = 4.0f / 3.0f;
                description.mFit = VideoFit::eFit;
                description.mLook = VideoDisplayLook::eCrt;
                description.mLookStrength = 0.5f;
                description.mCurvature = 0.08f;
                description.mVignette = 0.35f;
                break;

            case VideoMaterialPreset::eCount:
                break;
        }

        return description;
    }

    auto GetVideoMaterialPresetName( const VideoMaterialPreset preset ) -> eastl::string_view {
        constexpr eastl::array<eastl::string_view, static_cast<usize>( VideoMaterialPreset::eCount )> kNames{
            "Monitor", "Television", "LED billboard", "Projector", "CRT"
        };

        return preset < VideoMaterialPreset::eCount ? kNames[static_cast<usize>( preset )] : eastl::string_view{};
    }

    // Read assets by normalized path. Save replaces an entry and counts a revision.
    static auto GetAssetCache() -> ankerl::unordered_dense::map<std::string, eastl::shared_ptr<const VideoMaterialAsset>> & {
        static ankerl::unordered_dense::map<std::string, eastl::shared_ptr<const VideoMaterialAsset>> cache{};
        return cache;
    }

    static auto GetAssetKey( const filesystem::Path &path ) -> std::string {
        return path.GetPathTyped<std::filesystem::path>().lexically_normal().generic_string();
    }

    static u64 sAssetRevision{ 1 };

    template<typename Enum>
    static auto ReadEnum( const YAML::Node &node, Enum fallback, Enum count ) -> Enum {
        const auto value{ node.as<u32>( static_cast<u32>( fallback ) ) };
        return value < static_cast<u32>( count ) ? static_cast<Enum>( value ) : fallback;
    }

    static auto ReadFloat3( const YAML::Node &node, float3 fallback ) -> float3 {
        return node && node.IsSequence() && node.size() == 3 ? float3{ node[0].as<f32>(), node[1].as<f32>(), node[2].as<f32>() } : fallback;
    }

    static auto ReadFloat4( const YAML::Node &node, float4 fallback ) -> float4 {
        return node && node.IsSequence() && node.size() == 4 ? float4{ node[0].as<f32>(), node[1].as<f32>(), node[2].as<f32>(), node[3].as<f32>() } : fallback;
    }

    template<typename Vector>
    static auto WriteVector( YAML::Emitter &out, const char *key, const Vector &value ) -> void {
        out << YAML::Key << key << YAML::Value << YAML::Flow << YAML::BeginSeq;

        for ( i32 component{}; component < Vector::length(); ++component ) {
            out << value[component];
        }

        out << YAML::EndSeq;
    }

    auto VideoMaterialAsset::GetRevision() -> u64 {
        return sAssetRevision;
    }

    auto VideoMaterialAsset::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const VideoMaterialAsset> {
        auto &cache{ GetAssetCache() };
        const auto file{ path.GetPathTyped<std::filesystem::path>() };
        const auto key{ GetAssetKey( path ) };

        if ( const auto found{ cache.find( key ) }; found != cache.end() ) {
            return found->second;
        }

        std::error_code error{};

        if ( !std::filesystem::is_regular_file( file, error ) ) {
            return nullptr;
        }

        try {
            const auto document{ YAML::LoadFile( file.string() ) };

            if ( document["VideoMaterial"].as<i32>( 0 ) != kVideoMaterialVersion ) {
                MKT_CORE_LOGGER_WARN( "Video material '{}' has an unknown version.", path.GetC_Str() );
                return nullptr;
            }

            auto asset{ eastl::make_shared<VideoMaterialAsset>() };
            asset->mPath = filesystem::Path{ file };

            auto &value{ asset->mDescription };
            const VideoMaterialDescription defaults{};

            value.mMode = ReadEnum( document["Mode"], defaults.mMode, static_cast<VideoOutputMode>( 3 ) );
            value.mLuminance = document["Luminance"].as<f32>( defaults.mLuminance );
            value.mTint = ReadFloat3( document["Tint"], defaults.mTint );
            value.mExposure = document["Exposure"].as<f32>( defaults.mExposure );
            value.mContrast = document["Contrast"].as<f32>( defaults.mContrast );
            value.mSaturation = document["Saturation"].as<f32>( defaults.mSaturation );
            value.mCrop = ReadFloat4( document["Crop"], defaults.mCrop );
            value.mRotation = ReadEnum( document["Rotation"], defaults.mRotation, static_cast<VideoRotation>( 4 ) );
            value.mFlipX = document["FlipX"].as<bool>( defaults.mFlipX );
            value.mFlipY = document["FlipY"].as<bool>( defaults.mFlipY );
            value.mFit = ReadEnum( document["Fit"], defaults.mFit, static_cast<VideoFit>( 3 ) );
            value.mScreenAspect = document["ScreenAspect"].as<f32>( defaults.mScreenAspect );
            value.mBorderColor = ReadFloat3( document["BorderColor"], defaults.mBorderColor );
            value.mMipmaps = document["Mipmaps"].as<bool>( defaults.mMipmaps );
            value.mOffState = ReadEnum( document["OffState"], defaults.mOffState, static_cast<VideoOffState>( 3 ) );
            value.mOffColor = ReadFloat3( document["OffColor"], defaults.mOffColor );
            value.mFadeSeconds = document["FadeSeconds"].as<f32>( defaults.mFadeSeconds );
            value.mLook = ReadEnum( document["Look"], defaults.mLook, static_cast<VideoDisplayLook>( 4 ) );
            value.mLookStrength = document["LookStrength"].as<f32>( defaults.mLookStrength );
            value.mCurvature = document["Curvature"].as<f32>( defaults.mCurvature );
            value.mVignette = document["Vignette"].as<f32>( defaults.mVignette );
            value.mViewAngleFalloff = document["ViewAngleFalloff"].as<f32>( defaults.mViewAngleFalloff );

            cache[key] = asset;
            return asset;
        } catch ( const YAML::Exception &exception ) {
            MKT_CORE_LOGGER_WARN( "Video material '{}' cannot be read: {}", path.GetC_Str(), exception.what() );
            return nullptr;
        }
    }

    auto VideoMaterialAsset::Save( const filesystem::Path &path, const VideoMaterialDescription &value ) -> bool {
        YAML::Emitter out{};
        out << YAML::BeginMap;
        out << YAML::Key << "VideoMaterial" << YAML::Value << kVideoMaterialVersion;
        out << YAML::Key << "Mode" << YAML::Value << static_cast<u32>( value.mMode );
        out << YAML::Key << "Luminance" << YAML::Value << value.mLuminance;
        WriteVector( out, "Tint", value.mTint );
        out << YAML::Key << "Exposure" << YAML::Value << value.mExposure;
        out << YAML::Key << "Contrast" << YAML::Value << value.mContrast;
        out << YAML::Key << "Saturation" << YAML::Value << value.mSaturation;
        WriteVector( out, "Crop", value.mCrop );
        out << YAML::Key << "Rotation" << YAML::Value << static_cast<u32>( value.mRotation );
        out << YAML::Key << "FlipX" << YAML::Value << value.mFlipX;
        out << YAML::Key << "FlipY" << YAML::Value << value.mFlipY;
        out << YAML::Key << "Fit" << YAML::Value << static_cast<u32>( value.mFit );
        out << YAML::Key << "ScreenAspect" << YAML::Value << value.mScreenAspect;
        WriteVector( out, "BorderColor", value.mBorderColor );
        out << YAML::Key << "Mipmaps" << YAML::Value << value.mMipmaps;
        out << YAML::Key << "OffState" << YAML::Value << static_cast<u32>( value.mOffState );
        WriteVector( out, "OffColor", value.mOffColor );
        out << YAML::Key << "FadeSeconds" << YAML::Value << value.mFadeSeconds;
        out << YAML::Key << "Look" << YAML::Value << static_cast<u32>( value.mLook );
        out << YAML::Key << "LookStrength" << YAML::Value << value.mLookStrength;
        out << YAML::Key << "Curvature" << YAML::Value << value.mCurvature;
        out << YAML::Key << "Vignette" << YAML::Value << value.mVignette;
        out << YAML::Key << "ViewAngleFalloff" << YAML::Value << value.mViewAngleFalloff;
        out << YAML::EndMap;

        std::ofstream stream{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        stream << out.c_str();
        stream.close();

        GetAssetCache().erase( GetAssetKey( path ) );
        ++sAssetRevision;
        return static_cast<bool>( stream );
    }

    auto VideoMaterialAsset::GetDescription() const -> const VideoMaterialDescription & {
        return mDescription;
    }

    auto VideoMaterialAsset::GetPath() const -> const filesystem::Path & {
        return mPath;
    }
}// namespace mikoto::mediaplayer
