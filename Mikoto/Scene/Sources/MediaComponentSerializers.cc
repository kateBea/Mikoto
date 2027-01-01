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
#include <string>

#include <EASTL/algorithm.h>

#include <glm/common.hpp>

#include <Audio/AudioSettings.hh>
#include <Audio/Utility.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Math/Math.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::graphics;

    static auto SerializeAudioSettings( const audio::SourceSettings &value ) -> yaml::Node {
        MKT_BEGIN_PROFILER();
        yaml::Node node;
        node["Volume"] = value.mVolume;
        node["Pan"] = value.mPan;
        constexpr std::array<core::cstr, 5> names{ "Volume", "SpatialBlend", "Spread", "LowPass", "Reverb" };

        for ( size_t i{}; i < value.mCurves.size(); ++i ) {
            const auto &curve{ value.mCurves[i] };
            auto target{ node["DistanceCurves"][names[i]] };
            target["Enabled"] = curve.mEnabled;
            target["Interpolation"] = curve.mInterpolation == audio::CurveInterpolation::eLinear ? "Linear" : "Smooth";

            for ( core::u32 p{}; p < curve.mCount; ++p ) {
                yaml::Node point;
                point.push_back( curve.mPoints[p].x );
                point.push_back( curve.mPoints[p].y );
                target["Points"].push_back( point );
            }
        }

        node["Pitch"] = value.mPitch;
        node["Doppler"] = value.mDoppler;
        node["MinDistance"] = value.mMinDistance;
        node["MaxDistance"] = value.mMaxDistance;
        node["Rolloff"] = value.mRolloff;
        node["Muted"] = value.mMuted;
        node["Looping"] = value.mLooping;
        node["Spatialized"] = value.mSpatialized;
        node["Attenuation"] = static_cast<int>( value.mAttenuation );
        return node;
    }

    static auto DeserializeAudioSettings( const yaml::Node &node ) -> audio::SourceSettings {
        MKT_BEGIN_PROFILER();
        audio::SourceSettings value;
        const auto read = [&]( const char *key, float &target ) {
            if ( node[key] ) {
                target = node[key].as<float>();
            }
        };
        read( "Volume", value.mVolume );
        read( "Pan", value.mPan );
        constexpr std::array<core::cstr, 5> names{ "Volume", "SpatialBlend", "Spread", "LowPass", "Reverb" };

        if ( const auto curves{ node["DistanceCurves"] } ) {
            for ( size_t i{}; i < value.mCurves.size(); ++i ) {
                if ( const auto curve{ curves[names[i]] } ) {
                    auto &target{ value.mCurves[i] };
                    target.mEnabled = curve["Enabled"].as<bool>( false );
                    // Older scenes used linear interpolation exclusively.
                    const auto interpolation{ curve["Interpolation"].as<std::string>( "Linear" ) };

                    if ( interpolation != "Linear" && interpolation != "Smooth" ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid audio curve interpolation." );
                    }

                    target.mInterpolation = interpolation == "Linear" ? audio::CurveInterpolation::eLinear : audio::CurveInterpolation::eSmooth;

                    if ( const auto points{ curve["Points"] }; points && points.IsSequence() && points.size() >= 2 ) {
                        target.mCount = core::u32( std::min( points.size(), size_t( audio::DistanceCurve::kMaxPoints ) ) );

                        for ( core::u32 p{}; p < target.mCount; ++p ) {
                            target.mPoints[p] = { points[p][0].as<float>(), points[p][1].as<float>() };
                        }
                    }
                }
            }
        }

        read( "Pitch", value.mPitch );
        read( "Doppler", value.mDoppler );
        read( "MinDistance", value.mMinDistance );
        read( "MaxDistance", value.mMaxDistance );
        read( "Rolloff", value.mRolloff );

        if ( node["Muted"] ) {
            value.mMuted = node["Muted"].as<bool>();
        }

        if ( node["Looping"] ) {
            value.mLooping = node["Looping"].as<bool>();
        }

        if ( node["Spatialized"] ) {
            value.mSpatialized = node["Spatialized"].as<bool>();
        }

        if ( node["Attenuation"] ) {
            const int model = node["Attenuation"].as<int>();

            if ( model < 0 || model > 3 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid audio attenuation model." );
            }

            value.mAttenuation = static_cast<audio::Attenuation>( model );
        }

        return audio::SanitizeAudio( value );
    }

    static auto SerializeComponent( const AudioSourceComponent &audioComponent, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        auto node = SerializeAudioSettings( audioComponent.GetSettings() );
        node["Output"] = audioComponent.mOutputID;
        const auto clip = audioComponent.GetClip();
        node["ClipPath"] = clip && clip->GetFile() ? clip->GetFile()->GetPath().GetC_Str() : "";

        // Scenes that don't use it stay as they are.
        if ( audioComponent.mPlaysOnStart ) {
            node["PlayOnStart"] = true;
        }

        emitter << node;
    }

    static auto SerializeComponent( const VideoComponent &component, yaml::Emitter &emitter ) -> void {
        yaml::Node node{};
        const auto &playback{ component.GetPlaybackSettings() };
        node["ClipPath"] = component.GetClip().GetPath().GetC_Str();
        node["PlayOnStart"] = playback.mPlayOnStart;
        node["Looping"] = playback.mLooping;
        node["AudioEnabled"] = playback.mAudioEnabled;
        node["AudioTrack"] = playback.mAudioTrack;
        node["Speed"] = playback.mSpeed;
        node["ScreenSizedSound"] = playback.mScreenSizedSound;
        node["VideoMaterialPath"] = component.GetMaterialAsset().GetC_Str();
        node["Audio"] = SerializeAudioSettings( playback.mAudio );
        emitter << node;
    }

    static auto SerializeComponent( const TextureRenderComponent &component, yaml::Emitter &emitter, const World &scene ) -> void {
        yaml::Node node{};
        node["Resolution"] = core::as<core::u32>( component.GetResolution() );
        node["FrameRate"] = component.GetFrameRate();
        node["RenderPath"] = core::as<core::u32>( component.GetRenderPath() );
        node["VideoMaterialPath"] = component.GetMaterialAsset().GetC_Str();
        node["CameraEntityID"] = core::u64{};

        for ( const auto [entity, camera, tag]: scene.GetRegistry().view<CameraComponent, TagComponent>().each() ) {
            if ( camera.HasCamera() && tag.GetGuid() == component.GetCameraEntityID() ) {
                node["CameraEntityID"] = tag.GetGuid();
                break;
            }
        }

        emitter << node;
    }

    static auto SerializeComponent( const AudioListenerComponent &listener, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        const auto &pose{ listener.GetPose() };
        emitter << yaml::kBeginMap << yaml::kKey << "Enabled" << yaml::kValue << listener.IsEnabled()
                << yaml::kKey << "FollowTransform" << yaml::kValue << listener.FollowsTransform();

        // Left out for the renderer's, so the listener keeps following that setting.
        if ( !listener.UsesRendererCoordinates() ) {
            emitter << yaml::kKey << "CoordinateSystem" << yaml::kValue << core::as<core::u32>( listener.GetCoordinateSystem() );
        }

        emitter << yaml::kKey << "Position" << yaml::kValue << pose.mPosition
                << yaml::kKey << "Forward" << yaml::kValue << pose.mForward
                << yaml::kKey << "Up" << yaml::kValue << pose.mUp
                << yaml::kKey << "Velocity" << yaml::kValue << pose.mVelocity << yaml::kEndMap;
    }

    static auto SerializeComponent( const AudioMixerComponent &mixer, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Volume" << yaml::kValue << mixer.GetVolume()
                << yaml::kKey << "Muted" << yaml::kValue << mixer.IsMuted() << yaml::kEndMap;
    }

    static auto SerializeComponent( const AudioMixerGroupComponent &group, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Mixer" << yaml::kValue << group.mMixerID
                << yaml::kKey << "Output" << yaml::kValue << group.mOutputID
                << yaml::kKey << "Volume" << yaml::kValue << group.mVolume
                << yaml::kKey << "Muted" << yaml::kValue << group.mMuted << yaml::kEndMap;
    }

    static auto ReadAudioSource( const ComponentReader &reader ) -> ComponentInstaller {
        AudioSourceComponent audio{ filesystem::Path{ reader.mNode["ClipPath"].as<std::string>( "" ).c_str() } };
        audio.SetSettings( DeserializeAudioSettings( reader.mNode ) );
        audio.mOutputID = reader.mNode["Output"].as<core::u64>( 0 );
        audio.mPlaysOnStart = reader.mNode["PlayOnStart"].as<bool>( false );
        return InstallComponent( eastl::move( audio ) );
    }

    static auto ReconnectAudioSource( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<AudioSourceComponent>() ) {
            auto &audio{ references.mActor.GetComponent<AudioSourceComponent>() };
            audio.mOutputID = references.mFind( audio.mOutputID );
        }
    }

    static auto ReadVideo( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &video{ reader.mNode };
        VideoComponent component{};
        component.SetClip( asset::AssetRef<asset::VideoClip>{ filesystem::Path{ video["ClipPath"].as<std::string>( "" ).c_str() } } );
        mediaplayer::PlaybackSettings settings{};
        settings.mPlayOnStart = video["PlayOnStart"].as<bool>( true );
        settings.mLooping = video["Looping"].as<bool>( false );
        settings.mAudioEnabled = video["AudioEnabled"].as<bool>( true );
        settings.mAudioTrack = video["AudioTrack"].as<core::u32>( 0 );
        settings.mSpeed = video["Speed"].as<core::f32>( 1.0f );
        settings.mScreenSizedSound = video["ScreenSizedSound"].as<bool>( false );

        if ( video["Audio"] ) {
            settings.mAudio = DeserializeAudioSettings( video["Audio"] );
        }

        component.SetPlaybackSettings( settings );
        component.SetMaterialAsset( filesystem::Path{ video["VideoMaterialPath"].as<std::string>( "" ).c_str() } );

        return InstallComponent( component );
    }

    static auto ReadTextureRender( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &capture{ reader.mNode };
        const auto resolution{ capture["Resolution"].as<core::u32>( core::as<core::u32>( rhi::RenderResolution::e1080P ) ) };
        const auto path{ capture["RenderPath"].as<core::u32>( 0 ) };

        if ( resolution > core::as<core::u32>( rhi::RenderResolution::eSquare512 ) ||
             path > core::as<core::u32>( TextureRenderPath::ePathTracing ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid texture render settings." );
        }

        TextureRenderComponent component{};
        component.SetResolution( core::as<rhi::RenderResolution>( resolution ) );
        component.SetFrameRate( capture["FrameRate"].as<core::u32>( component.GetFrameRate() ) );
        component.SetRenderPath( core::as<TextureRenderPath>( path ) );
        component.SetMaterialAsset( filesystem::Path{ capture["VideoMaterialPath"].as<std::string>( "" ).c_str() } );
        component.SetCameraEntityID( capture["CameraEntityID"].as<core::u64>( 0 ) );

        return InstallComponent( eastl::move( component ) );
    }

    // A capture draws what an actor's camera sees.
    static auto ReconnectTextureRender( ActorReferences &references ) -> void {
        if ( !references.mActor.HasComponent<TextureRenderComponent>() ) {
            return;
        }

        auto &component{ references.mActor.GetComponent<TextureRenderComponent>() };
        component.SetCameraEntityID( references.mFind( component.GetCameraEntityID() ) );
    }

    static auto ReadAudioMixer( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &mixer{ reader.mNode };
        AudioMixerComponent component{};
        component.SetVolume( math::Clamp( mixer["Volume"].as<float>( 1 ), 0.0f, 20.0f ) );
        component.SetMute( mixer["Muted"].as<bool>( false ) );

        return InstallComponent( eastl::move( component ) );
    }

    static auto ReadAudioMixerGroup( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &group{ reader.mNode };
        AudioMixerGroupComponent component{};
        component.mMixerID = group["Mixer"].as<core::u64>( 0 );
        component.mOutputID = group["Output"].as<core::u64>( 0 );
        component.mVolume = math::Clamp( group["Volume"].as<float>( 1 ), 0.0f, 20.0f );
        component.mMuted = group["Muted"].as<bool>( false );

        return InstallComponent( component );
    }

    static auto ReconnectAudioMixerGroup( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<AudioMixerGroupComponent>() ) {
            auto &group{ references.mActor.GetComponent<AudioMixerGroupComponent>() };
            group.mMixerID = references.mFind( group.mMixerID );
            group.mOutputID = references.mFind( group.mOutputID );
        }
    }

    static auto ReadAudioListener( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        const AudioListenerPose defaults{};

        AudioListenerComponent listener{};
        listener.SetEnabled( node["Enabled"].as<bool>( true ) );
        listener.SetFollowsTransform( node["FollowTransform"].as<bool>( true ) );

        // Before the pose, which is written in it.
        if ( const auto system{ node["CoordinateSystem"] }; system && system.as<core::u32>() < core::as<core::u32>( math::CoordinateSystem::eCount ) ) {
            listener.SetCoordinateSystem( static_cast<math::CoordinateSystem>( system.as<core::u32>() ) );
        }

        listener.SetPose( {
            .mPosition = node["Position"].as<core::float3>( defaults.mPosition ),
            .mForward = node["Forward"].as<core::float3>( defaults.mForward ),
            .mUp = node["Up"].as<core::float3>( defaults.mUp ),
            .mVelocity = node["Velocity"].as<core::float3>( defaults.mVelocity ),
        } );

        return InstallComponent( listener );
    }

    static auto SerializeComponent( const MusicComponent &music, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Mood" << yaml::kValue << music.mMood.c_str()
                << yaml::kKey << "FadeSeconds" << yaml::kValue << music.mFadeSeconds
                << yaml::kKey << "Change" << yaml::kValue << static_cast<core::u32>( music.mChange ) << yaml::kEndMap;
    }

    static auto ReadMusic( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        const MusicComponent standard{};
        const auto change{ eastl::min( node["Change"].as<core::u32>( 0 ), static_cast<core::u32>( MusicChange::eGoesOn ) ) };
        return InstallComponent( MusicComponent{
            .mMood = node["Mood"].as<std::string>( "" ).c_str(),
            .mFadeSeconds = glm::max( node["FadeSeconds"].as<core::f32>( standard.mFadeSeconds ), 0.0f ),
            .mChange = static_cast<MusicChange>( change ),
        } );
    }

    static auto SerializeComponent( const EchoAreaComponent &area, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Seconds" << yaml::kValue << area.mEcho.mSeconds
                << yaml::kKey << "Size" << yaml::kValue << area.mEcho.mSize
                << yaml::kKey << "Brightness" << yaml::kValue << area.mEcho.mBrightness
                << yaml::kKey << "Level" << yaml::kValue << area.mEcho.mLevel
                << yaml::kKey << "HalfExtents" << yaml::kValue << area.mHalfExtents
                << yaml::kKey << "FadeDistance" << yaml::kValue << area.mFadeDistance
                << yaml::kKey << "Everywhere" << yaml::kValue << area.mIsEverywhere << yaml::kEndMap;
    }

    static auto ReadEchoArea( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        const EchoAreaComponent standard{};
        return InstallComponent( EchoAreaComponent{
            .mEcho = audio::SanitizeEcho( {
                .mSeconds = node["Seconds"].as<core::f32>( standard.mEcho.mSeconds ),
                .mSize = node["Size"].as<core::f32>( standard.mEcho.mSize ),
                .mBrightness = node["Brightness"].as<core::f32>( standard.mEcho.mBrightness ),
                .mLevel = node["Level"].as<core::f32>( standard.mEcho.mLevel ),
            } ),
            .mHalfExtents = glm::max( node["HalfExtents"].as<core::float3>( standard.mHalfExtents ), core::float3{ 0.0f } ),
            .mFadeDistance = glm::max( node["FadeDistance"].as<core::f32>( standard.mFadeDistance ), 0.0f ),
            .mIsEverywhere = node["Everywhere"].as<bool>( false ),
        } );
    }

    auto AddMediaSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "AudioSourceComponent",
            .mHas = &HasComponentToWrite<AudioSourceComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<AudioSourceComponent>(), writer.mOutput );
            },
            .mRead = &ReadAudioSource,
            .mCopy = &CopyComponent<AudioSourceComponent>,
            .mReconnect = &ReconnectAudioSource,
        } );

        serializers.Add( {
            .mKey = "VideoComponent",
            .mHas = &HasComponentToWrite<VideoComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<VideoComponent>(), writer.mOutput );
            },
            .mRead = &ReadVideo,
            .mCopy = &CopyComponent<VideoComponent>,
        } );

        serializers.Add( {
            .mKey = "TextureRenderComponent",
            .mHas = &HasComponentToWrite<TextureRenderComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<TextureRenderComponent>(), writer.mOutput, writer.mWorld );
            },
            .mRead = &ReadTextureRender,
            .mCopy = &CopyComponent<TextureRenderComponent>,
            .mReconnect = &ReconnectTextureRender,
        } );

        serializers.Add( {
            .mKey = "AudioMixerComponent",
            .mHas = &HasComponentToWrite<AudioMixerComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<AudioMixerComponent>(), writer.mOutput );
            },
            .mRead = &ReadAudioMixer,
            .mCopy = &CopyComponent<AudioMixerComponent>,
        } );

        serializers.Add( {
            .mKey = "AudioMixerGroupComponent",
            .mHas = &HasComponentToWrite<AudioMixerGroupComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<AudioMixerGroupComponent>(), writer.mOutput );
            },
            .mRead = &ReadAudioMixerGroup,
            .mCopy = &CopyComponent<AudioMixerGroupComponent>,
            .mReconnect = &ReconnectAudioMixerGroup,
        } );

        serializers.Add( {
            .mKey = "AudioListenerComponent",
            .mHas = &HasComponentToWrite<AudioListenerComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<AudioListenerComponent>(), writer.mOutput );
            },
            .mRead = &ReadAudioListener,
            .mCopy = &CopyComponent<AudioListenerComponent>,
        } );

        serializers.Add( {
            .mKey = "MusicComponent",
            .mHas = &HasComponentToWrite<MusicComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<MusicComponent>(), writer.mOutput );
            },
            .mRead = &ReadMusic,
            .mCopy = &CopyComponent<MusicComponent>,
        } );

        serializers.Add( {
            .mKey = "EchoAreaComponent",
            .mHas = &HasComponentToWrite<EchoAreaComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<EchoAreaComponent>(), writer.mOutput );
            },
            .mRead = &ReadEchoArea,
            .mCopy = &CopyComponent<EchoAreaComponent>,
        } );
    }
}// namespace mikoto::scene
