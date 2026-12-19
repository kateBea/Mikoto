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

#include <EASTL/array.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Material/Graph/MaterialNodeLibrary.hh>
#include <Material/Graph/MaterialPaths.hh>
#include <Material/MaterialGraphRuntime.hh>
#include <Material/VideoMaterial.hh>

namespace mikoto::material {

    using namespace mikoto::core;
    using mediaplayer::VideoFit;
    using mediaplayer::VideoRotation;

    static constexpr i32 kVideoMaterialVersion{ 2 };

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

    auto VideoMaterialDescription::GetPicture() const -> mediaplayer::VideoPictureSettings {
        // The CRT look bends, darkens and lines the picture itself; the other looks are shading.
        const bool crt{ mLook == VideoDisplayLook::eCrt };

        return mediaplayer::VideoPictureSettings{
            .mCrop = mCrop,
            .mTint = mTint,
            .mBorderColor = mBorderColor,
            .mRotation = mRotation,
            .mFit = mFit,
            .mScreenAspect = mScreenAspect,
            .mExposure = mExposure,
            .mContrast = mContrast,
            .mSaturation = mSaturation,
            .mScanlines = crt ? mLookStrength : 0.0f,
            .mCurvature = crt ? mCurvature : 0.0f,
            .mVignette = crt ? mVignette : 0.0f,
            .mFlipX = mFlipX,
            .mFlipY = mFlipY,
            .mCrt = crt,
            .mMipmaps = mMipmaps,
        };
    }

    template<typename Enum>
    MKT_NODISCARD static auto ReadEnum( const YAML::Node &node, Enum fallback ) -> Enum {
        const auto value{ node.as<u32>( static_cast<u32>( fallback ) ) };
        return value < static_cast<u32>( Enum::eCount ) ? static_cast<Enum>( value ) : fallback;
    }

    template<typename Vector>
    MKT_NODISCARD static auto ReadVector( const YAML::Node &node, const Vector &fallback ) -> Vector {
        if ( !node || !node.IsSequence() || node.size() != static_cast<usize>( Vector::length() ) ) {
            return fallback;
        }

        Vector value{};

        for ( i32 component{}; component < Vector::length(); ++component ) {
            value[component] = node[component].template as<f32>();
        }

        return value;
    }

    template<typename Vector>
    MKT_NODISCARD static auto WriteVector( const Vector &value ) -> YAML::Node {
        YAML::Node node{ YAML::NodeType::Sequence };
        node.SetStyle( YAML::EmitterStyle::Flow );

        for ( i32 component{}; component < Vector::length(); ++component ) {
            node.push_back( value[component] );
        }

        return node;
    }

    VideoMaterial::VideoMaterial( const eastl::string_view name, const VideoMaterialDescription &settings )
        : mName{ name },
          mAuthored{ settings } {
    }

    VideoMaterial::VideoMaterial( const VideoMaterial &other )
        : mGraph{ other.mGraph },
          mName{ other.mName },
          mAuthored{ other.mAuthored } {
    }

    VideoMaterial::~VideoMaterial() = default;

    auto VideoMaterial::ApplyGraph() -> void {
        if ( !mGraph.Apply() ) {
            MKT_THROW_RUNTIME_ERROR( graph::FormatDiagnostics( mGraph ).c_str() );
        }

        if ( const auto error{ ResolveSettings() }; !error.empty() ) {
            MKT_THROW_RUNTIME_ERROR( error.c_str() );
        }
    }

    auto VideoMaterial::GetGraph() -> graph::MaterialGraphState * {
        return &mGraph;
    }

    auto VideoMaterial::GetGraph() const -> const graph::MaterialGraphState * {
        return &mGraph;
    }

    auto VideoMaterial::SetCompressionEnabled( const bool enabled ) -> void {
        if ( enabled ) {
            MKT_THROW_RUNTIME_ERROR( "VideoMaterial serialization does not support compression." );
        }
    }

    auto VideoMaterial::IsCompressionEnabled() const -> bool {
        return false;
    }

    auto VideoMaterial::SetName( const eastl::string_view newName ) -> void {
        mName = newName;
    }

    auto VideoMaterial::GetName() const -> const eastl::string & {
        return mName;
    }

    auto VideoMaterial::GetSourcePath() const -> const filesystem::Path & {
        return mSourcePath;
    }

    auto VideoMaterial::SetAuthored( const VideoMaterialDescription &settings ) -> void {
        if ( mAuthored != settings ) {
            mAuthored = settings;
            BumpRevision();
        }
    }

    auto VideoMaterial::GetAuthored() const -> const VideoMaterialDescription & {
        return mAuthored;
    }

    auto VideoMaterial::GetSettingsRevision() const -> u64 {
        // Both counters only grow, so their sum changes whenever either does.
        return GetRevision() + mGraph.GetRevision();
    }

    auto VideoMaterial::GetSettings() const -> const VideoMaterialDescription & {
        if ( mResolvedRevision != GetSettingsRevision() ) {
            if ( const auto error{ ResolveSettings() }; !error.empty() ) {
                MKT_CORE_LOGGER_WARN( "Video material '{}': {}", mName.c_str(), error.c_str() );
            }
        }

        return mSettings;
    }

    auto VideoMaterial::IsSetByGraph( const VideoGraphSetting setting ) const -> bool {
        ( void )GetSettings();
        return setting == VideoGraphSetting::eTint ? mTintFromGraph : mLuminanceFromGraph;
    }

    auto VideoMaterial::ResolveSettings() const -> eastl::string {
        // The program may re-encode first ( parameter collections ), so read it before the revision.
        const auto &program{ mGraph.GetProgram() };

        mSettings = mAuthored;
        mTintFromGraph = false;
        mLuminanceFromGraph = false;
        mResolvedRevision = GetSettingsRevision();

        if ( !mGraph.HasGraph() ) {
            return {};
        }

        eastl::string error{};

        // A linked pin sets the material's value only when the whole screen shares it.
        const auto linked{ [&]( const MaterialGraphOutput output, const eastl::string_view pin ) -> bool {
            if ( !program.IsConnected( output ) ) {
                return false;
            }

            if ( !program.IsConstant( output ) ) {
                error = string::Format( "{} must be the same over the whole screen: use constants and parameters only.", pin );
                return false;
            }

            return true;
        } };

        if ( linked( MaterialGraphOutput::eColor, graph::kVideoTintOutput ) ) {
            mSettings.mTint = float3{ program.GetValue( MaterialGraphOutput::eColor, float4{ 1.0f } ) };
            mTintFromGraph = true;
        }

        if ( linked( MaterialGraphOutput::eEmissionStrength, graph::kVideoLuminanceOutput ) ) {
            mSettings.mLuminance = eastl::max( program.GetValue( MaterialGraphOutput::eEmissionStrength, float4{} ).x, 0.0f );
            mLuminanceFromGraph = true;
        }

        return error;
    }

    auto VideoMaterial::SerializeProperties() const -> YAML::Node {
        const auto &value{ mAuthored };

        YAML::Node data{ YAML::NodeType::Map };
        data["Mode"] = static_cast<u32>( value.mMode );
        data["Luminance"] = value.mLuminance;
        data["Tint"] = WriteVector( value.mTint );
        data["Exposure"] = value.mExposure;
        data["Contrast"] = value.mContrast;
        data["Saturation"] = value.mSaturation;
        data["Crop"] = WriteVector( value.mCrop );
        data["Rotation"] = static_cast<u32>( value.mRotation );
        data["FlipX"] = value.mFlipX;
        data["FlipY"] = value.mFlipY;
        data["Fit"] = static_cast<u32>( value.mFit );
        data["ScreenAspect"] = value.mScreenAspect;
        data["BorderColor"] = WriteVector( value.mBorderColor );
        data["Mipmaps"] = value.mMipmaps;
        data["OffState"] = static_cast<u32>( value.mOffState );
        data["OffColor"] = WriteVector( value.mOffColor );
        data["FadeSeconds"] = value.mFadeSeconds;
        data["Look"] = static_cast<u32>( value.mLook );
        data["LookStrength"] = value.mLookStrength;
        data["Curvature"] = value.mCurvature;
        data["Vignette"] = value.mVignette;
        data["ViewAngleFalloff"] = value.mViewAngleFalloff;

        if ( mGraph.IsAuthored() ) {
            data["Graph"] = mGraph.Serialize();
        }

        return data;
    }

    auto VideoMaterial::RestoreProperties( const YAML::Node &node ) -> void {
        const VideoMaterialDescription defaults{};
        VideoMaterialDescription value{};

        value.mMode = ReadEnum( node["Mode"], defaults.mMode );
        value.mLuminance = node["Luminance"].as<f32>( defaults.mLuminance );
        value.mTint = ReadVector( node["Tint"], defaults.mTint );
        value.mExposure = node["Exposure"].as<f32>( defaults.mExposure );
        value.mContrast = node["Contrast"].as<f32>( defaults.mContrast );
        value.mSaturation = node["Saturation"].as<f32>( defaults.mSaturation );
        value.mCrop = ReadVector( node["Crop"], defaults.mCrop );
        value.mRotation = ReadEnum( node["Rotation"], defaults.mRotation );
        value.mFlipX = node["FlipX"].as<bool>( defaults.mFlipX );
        value.mFlipY = node["FlipY"].as<bool>( defaults.mFlipY );
        value.mFit = ReadEnum( node["Fit"], defaults.mFit );
        value.mScreenAspect = node["ScreenAspect"].as<f32>( defaults.mScreenAspect );
        value.mBorderColor = ReadVector( node["BorderColor"], defaults.mBorderColor );
        value.mMipmaps = node["Mipmaps"].as<bool>( defaults.mMipmaps );
        value.mOffState = ReadEnum( node["OffState"], defaults.mOffState );
        value.mOffColor = ReadVector( node["OffColor"], defaults.mOffColor );
        value.mFadeSeconds = node["FadeSeconds"].as<f32>( defaults.mFadeSeconds );
        value.mLook = ReadEnum( node["Look"], defaults.mLook );
        value.mLookStrength = node["LookStrength"].as<f32>( defaults.mLookStrength );
        value.mCurvature = node["Curvature"].as<f32>( defaults.mCurvature );
        value.mVignette = node["Vignette"].as<f32>( defaults.mVignette );
        value.mViewAngleFalloff = node["ViewAngleFalloff"].as<f32>( defaults.mViewAngleFalloff );
        mAuthored = value;

        if ( node["Graph"] ) {
            mGraph.Deserialize( node["Graph"] );
        }
    }

    auto VideoMaterial::Serialize( const filesystem::Path &filename ) const -> void {
        MKT_BEGIN_PROFILER();

        YAML::Node root{};
        root["Version"] = kVideoMaterialVersion;
        root["Type"] = kType;
        root["Name"] = mName.c_str();
        root["Material"] = SerializeProperties();

        // Graph texture paths are stored relative to this file.
        const auto directory{ filename.ToAbsolute().GetPathTyped<std::filesystem::path>().parent_path() };
        graph::RelativizeGraphPaths( root["Material"]["Graph"], directory );

        YAML::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not encode video material." );
        }

        // Unchanged materials are left alone, so their files keep their time.
        ( void )filesystem::WriteTextIfChanged( filename, emitter.c_str() );
        mSourcePath = filename.ToAbsolute();
    }

    auto VideoMaterial::Serialize( filesystem::FileHandle file ) const -> void {
        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        Serialize( file->GetPath() );
        file->UpdateContentsFromDisk();
    }

    auto VideoMaterial::Deserialize( const filesystem::Path &filename ) -> void {
        Deserialize( filesystem::FileHandle::New( filename ) );
    }

    auto VideoMaterial::Deserialize( filesystem::FileHandle file ) -> void {
        if ( !file ) {
            MKT_THROW_INVALID_ARGUMENT( "Material file is null." );
        }

        MKT_BEGIN_PROFILER();

        auto root{ YAML::Load( file->GetContentsString().c_str() ) };

        if ( !root.IsMap() || root["Version"].as<i32>( 0 ) != kVideoMaterialVersion || !root["Material"].IsMap() ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported video material file version or missing properties." );
        }

        if ( root["Type"].as<std::string>( "" ) != kType ) {
            MKT_THROW_RUNTIME_ERROR( "Material asset has a different type." );
        }

        graph::ResolveGraphPaths( root["Material"]["Graph"], file->GetDirectory().GetPathTyped<std::filesystem::path>() );

        // Restore into a candidate so a malformed file leaves this material unchanged.
        VideoMaterial value{ root["Name"].as<std::string>( "Video material" ).c_str() };
        value.RestoreProperties( root["Material"] );

        mSourcePath = file->GetPath();
        mGraph = eastl::move( value.mGraph );
        mName = eastl::move( value.mName );
        mAuthored = value.mAuthored;
        BumpRevision();
    }
}// namespace mikoto::material
