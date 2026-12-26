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

#include <string>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Material/Utility.hh>

#include <Scene/CameraShake.hh>
#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

namespace mikoto::scene {

    static auto SerializeFocus( const CameraFocus &focus, YAML::Emitter &emitter ) -> void {
        emitter << YAML::Key << "Focus" << YAML::Value << YAML::BeginMap;
        emitter << YAML::Key << "Mode" << YAML::Value << core::as<core::u32>( focus.mMode );
        emitter << YAML::Key << "Actor" << YAML::Value << focus.mActor;
        emitter << YAML::Key << "Joint" << YAML::Value << focus.mJoint.c_str();
        emitter << YAML::Key << "Offset" << YAML::Value << focus.mOffset;
        emitter << YAML::Key << "ScreenPoint" << YAML::Value << YAML::Flow << YAML::BeginSeq
                << focus.mScreenPoint.x << focus.mScreenPoint.y << YAML::EndSeq;
        emitter << YAML::Key << "ScreenRadius" << YAML::Value << focus.mScreenRadius;
        emitter << YAML::Key << "Smoothing" << YAML::Value << focus.mSmoothing;
        emitter << YAML::Key << "Delay" << YAML::Value << focus.mDelay;
        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( const CameraComponent &cameraComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << YAML::BeginMap;

        if ( cameraComponent.HasCamera() ) {
            const auto &camera{ cameraComponent.GetCamera() };
            emitter << YAML::Key << "Projection" << YAML::Value << static_cast<core::i32>( camera.GetProjectionType() );
            emitter << YAML::Key << "Fov" << YAML::Value << camera.GetFOV();
            emitter << YAML::Key << "Near" << YAML::Value << camera.GetNearPlane();
            emitter << YAML::Key << "Far" << YAML::Value << camera.GetFarPlane();
            emitter << YAML::Key << "OrthographicHeight" << YAML::Value << camera.GetOrthographicHeight();
            emitter << YAML::Key << "Main" << YAML::Value << cameraComponent.IsMainCamera();

            // Files without them stay as they were.
            if ( cameraComponent.GetPriority() != 0 ) {
                emitter << YAML::Key << "Priority" << YAML::Value << cameraComponent.GetPriority();
            }

            if ( cameraComponent.GetBlendTime() > 0.0f ) {
                emitter << YAML::Key << "BlendTime" << YAML::Value << cameraComponent.GetBlendTime();
            }

            emitter << YAML::Key << "FixedAspect" << YAML::Value << cameraComponent.IsAspectRatioFixed();
            emitter << YAML::Key << "Viewport" << YAML::Value << mikoto::core::float3{ camera.GetViewPort().first, camera.GetViewPort().second, 0 };
            emitter << YAML::Key << "ClearFlags" << YAML::Value << static_cast<core::i32>( cameraComponent.GetClearFlags() );
            emitter << YAML::Key << "ClearColor" << YAML::Value << mikoto::core::float4{ cameraComponent.GetClearColor() };
            emitter << YAML::Key << "SkyboxBlur" << YAML::Value << cameraComponent.GetSkyboxBlur();

            const auto &settings{ camera.GetDepthOfFieldSettings() };
            emitter << YAML::Key << "DepthOfField" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "Enabled" << YAML::Value << settings.mEnabled;
            emitter << YAML::Key << "Aperture" << YAML::Value << settings.mAperture;
            emitter << YAML::Key << "FocalLength" << YAML::Value << settings.mFocalLength;
            emitter << YAML::Key << "FocusDistance" << YAML::Value << settings.mFocusDistance;
            emitter << YAML::Key << "MaxBlurPercent" << YAML::Value << settings.mMaxBlurPercent;
            emitter << YAML::Key << "MaxAperture" << YAML::Value << settings.mMaxAperture;
            emitter << YAML::Key << "SensorWidth" << YAML::Value << settings.mSensorWidth;
            emitter << YAML::Key << "UsePhysicalLens" << YAML::Value << settings.mUsePhysicalLens;
            emitter << YAML::Key << "BladeCount" << YAML::Value << settings.mBladeCount;
            emitter << YAML::Key << "BladeCurvature" << YAML::Value << settings.mBladeCurvature;
            emitter << YAML::Key << "BladeRotation" << YAML::Value << settings.mBladeRotation;
            SerializeFocus( settings.mFocus, emitter );
            emitter << YAML::EndMap;

            const auto &vignette{ camera.GetVignetteSettings() };
            emitter << YAML::Key << "Vignette" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "Enabled" << YAML::Value << vignette.mEnabled;
            emitter << YAML::Key << "Shape" << YAML::Value << core::as<core::u32>( vignette.mShape );
            emitter << YAML::Key << "Center" << YAML::Value << YAML::Flow << YAML::BeginSeq
                    << vignette.mCenter.x << vignette.mCenter.y << YAML::EndSeq;
            emitter << YAML::Key << "HalfSize" << YAML::Value << YAML::Flow << YAML::BeginSeq
                    << vignette.mHalfSize.x << vignette.mHalfSize.y << YAML::EndSeq;
            emitter << YAML::Key << "Feather" << YAML::Value << vignette.mFeather;
            emitter << YAML::Key << "Strength" << YAML::Value << vignette.mStrength;
            emitter << YAML::Key << "Color" << YAML::Value << vignette.mColor;
            emitter << YAML::Key << "AspectCorrect" << YAML::Value << vignette.mAspectCorrect;
            emitter << YAML::EndMap;

            emitter << YAML::Key << "FilmGrain" << YAML::Value << material::SerializeFilmGrain( camera.GetFilmGrainSettings() );
            emitter << YAML::Key << "Exposure" << YAML::Value << SerializeExposure( camera.GetExposureSettings() );
        }

        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( const SpringArmComponent &arm, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Target" << YAML::Value << arm.mTarget;
        emitter << YAML::Key << "PivotHeight" << YAML::Value << arm.mPivotHeight;
        emitter << YAML::Key << "ArmLength" << YAML::Value << arm.mArmLength;
        emitter << YAML::Key << "MinArmLength" << YAML::Value << arm.mMinArmLength;
        emitter << YAML::Key << "MaxArmLength" << YAML::Value << arm.mMaxArmLength;
        emitter << YAML::Key << "Yaw" << YAML::Value << arm.mYaw;
        emitter << YAML::Key << "Pitch" << YAML::Value << arm.mPitch;
        emitter << YAML::Key << "MinPitch" << YAML::Value << arm.mMinPitch;
        emitter << YAML::Key << "MaxPitch" << YAML::Value << arm.mMaxPitch;
        emitter << YAML::Key << "Roll" << YAML::Value << arm.mRoll;
        emitter << YAML::Key << "RotationSpeed" << YAML::Value << arm.mRotationSpeed;
        emitter << YAML::Key << "ZoomSensitivity" << YAML::Value << arm.mZoomSensitivity;
        emitter << YAML::Key << "ShoulderOffset" << YAML::Value << arm.mShoulderOffset;
        emitter << YAML::Key << "HeightNear" << YAML::Value << arm.mHeightNear;
        emitter << YAML::Key << "HeightFar" << YAML::Value << arm.mHeightFar;
        emitter << YAML::Key << "RightShoulder" << YAML::Value << arm.mRightShoulder;
        emitter << YAML::Key << "AutoSwapShoulder" << YAML::Value << arm.mAutoSwapShoulder;
        emitter << YAML::Key << "ShoulderSwapTime" << YAML::Value << arm.mShoulderSwapTime;
        emitter << YAML::Key << "Collision" << YAML::Value << arm.mCollision;
        emitter << YAML::Key << "ProbeRadius" << YAML::Value << arm.mProbeRadius;
        emitter << YAML::Key << "FollowSpeed" << YAML::Value << arm.mFollowSpeed;
        emitter << YAML::Key << "AimArmLength" << YAML::Value << arm.mAimArmLength;
        emitter << YAML::Key << "AimShoulderOffset" << YAML::Value << arm.mAimShoulderOffset;
        emitter << YAML::Key << "AimFieldOfView" << YAML::Value << arm.mAimFieldOfView;
        emitter << YAML::Key << "AimBlendTime" << YAML::Value << arm.mAimBlendTime;
        emitter << YAML::Key << "FieldOfView" << YAML::Value << arm.mFieldOfView;
        emitter << YAML::EndMap;
    }

    static auto DeserializeSpringArm( const YAML::Node &node ) -> SpringArmComponent {
        SpringArmComponent arm{};
        arm.mTarget = node["Target"].as<core::u64>( 0 );
        arm.mPivotHeight = node["PivotHeight"].as<core::f32>( arm.mPivotHeight );
        arm.mArmLength = node["ArmLength"].as<core::f32>( arm.mArmLength );
        arm.mMinArmLength = node["MinArmLength"].as<core::f32>( arm.mMinArmLength );
        arm.mMaxArmLength = node["MaxArmLength"].as<core::f32>( arm.mMaxArmLength );
        arm.mYaw = node["Yaw"].as<core::f32>( arm.mYaw );
        arm.mPitch = node["Pitch"].as<core::f32>( arm.mPitch );
        arm.mMinPitch = node["MinPitch"].as<core::f32>( arm.mMinPitch );
        arm.mMaxPitch = node["MaxPitch"].as<core::f32>( arm.mMaxPitch );
        arm.mRoll = node["Roll"].as<core::f32>( arm.mRoll );
        arm.mRotationSpeed = node["RotationSpeed"].as<core::f32>( arm.mRotationSpeed );
        arm.mZoomSensitivity = node["ZoomSensitivity"].as<core::f32>( arm.mZoomSensitivity );
        arm.mShoulderOffset = node["ShoulderOffset"].as<core::f32>( arm.mShoulderOffset );
        arm.mHeightNear = node["HeightNear"].as<core::f32>( arm.mHeightNear );
        arm.mHeightFar = node["HeightFar"].as<core::f32>( arm.mHeightFar );
        arm.mRightShoulder = node["RightShoulder"].as<bool>( arm.mRightShoulder );
        arm.mAutoSwapShoulder = node["AutoSwapShoulder"].as<bool>( arm.mAutoSwapShoulder );
        arm.mShoulderSwapTime = node["ShoulderSwapTime"].as<core::f32>( arm.mShoulderSwapTime );
        arm.mCollision = node["Collision"].as<bool>( arm.mCollision );
        arm.mProbeRadius = node["ProbeRadius"].as<core::f32>( arm.mProbeRadius );
        arm.mFollowSpeed = node["FollowSpeed"].as<core::f32>( arm.mFollowSpeed );
        arm.mAimArmLength = node["AimArmLength"].as<core::f32>( arm.mAimArmLength );
        arm.mAimShoulderOffset = node["AimShoulderOffset"].as<core::f32>( arm.mAimShoulderOffset );
        arm.mAimFieldOfView = node["AimFieldOfView"].as<core::f32>( arm.mAimFieldOfView );
        arm.mAimBlendTime = node["AimBlendTime"].as<core::f32>( arm.mAimBlendTime );
        arm.mFieldOfView = node["FieldOfView"].as<core::f32>( arm.mFieldOfView );
        arm.Sanitize();
        return arm;
    }

    // A shake's layers as their channels' amplitudes and frequencies by axis, and their keys.
    static auto SerializeCameraShake( const CameraShake &shake, YAML::Emitter &emitter ) -> void {
        const auto axes{ []( const eastl::array<CameraShakeChannel, kCameraShakeAxes> &channels, bool amplitude ) {
            return core::float3{ amplitude ? channels[0].mAmplitude : channels[0].mFrequency, amplitude ? channels[1].mAmplitude : channels[1].mFrequency,
                amplitude ? channels[2].mAmplitude : channels[2].mFrequency };
        } };

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Duration" << YAML::Value << shake.mDuration;
        emitter << YAML::Key << "BlendIn" << YAML::Value << shake.mBlendIn;
        emitter << YAML::Key << "BlendOut" << YAML::Value << shake.mBlendOut;
        emitter << YAML::Key << "Layers" << YAML::Value << YAML::BeginSeq;

        for ( const auto &layer: shake.mLayers ) {
            emitter << YAML::BeginMap;
            emitter << YAML::Key << "Pattern" << YAML::Value << static_cast<core::u32>( layer.mPattern );
            emitter << YAML::Key << "LocationAmplitude" << YAML::Value << axes( layer.mLocation, true );
            emitter << YAML::Key << "LocationFrequency" << YAML::Value << axes( layer.mLocation, false );
            emitter << YAML::Key << "RotationAmplitude" << YAML::Value << axes( layer.mRotation, true );
            emitter << YAML::Key << "RotationFrequency" << YAML::Value << axes( layer.mRotation, false );
            emitter << YAML::Key << "FieldOfViewAmplitude" << YAML::Value << layer.mFieldOfView.mAmplitude;
            emitter << YAML::Key << "FieldOfViewFrequency" << YAML::Value << layer.mFieldOfView.mFrequency;
            emitter << YAML::Key << "Keys" << YAML::Value << YAML::BeginSeq;

            for ( const auto &key: layer.mKeys ) {
                emitter << YAML::BeginMap;
                emitter << YAML::Key << "Time" << YAML::Value << key.mTime;
                emitter << YAML::Key << "Location" << YAML::Value << key.mLocation;
                emitter << YAML::Key << "Rotation" << YAML::Value << key.mRotation;
                emitter << YAML::Key << "FieldOfView" << YAML::Value << key.mFieldOfView;
                emitter << YAML::EndMap;
            }

            emitter << YAML::EndSeq;
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndSeq;
        emitter << YAML::EndMap;
    }

    static auto DeserializeCameraShake( const YAML::Node &node ) -> CameraShake {
        CameraShake shake{};
        shake.mDuration = node["Duration"].as<core::f32>( shake.mDuration );
        shake.mBlendIn = node["BlendIn"].as<core::f32>( shake.mBlendIn );
        shake.mBlendOut = node["BlendOut"].as<core::f32>( shake.mBlendOut );

        const auto read{ []( const YAML::Node &value ) { return value ? value.as<core::float3>() : core::float3{}; } };

        if ( const auto layers{ node["Layers"] }; layers && layers.IsSequence() ) {
            for ( const auto &entry: layers ) {
                CameraShakeLayer layer{};
                layer.mPattern = static_cast<CameraShakePattern>( entry["Pattern"].as<core::u32>( 0 ) );
                const auto locationAmplitude{ read( entry["LocationAmplitude"] ) };
                const auto locationFrequency{ read( entry["LocationFrequency"] ) };
                const auto rotationAmplitude{ read( entry["RotationAmplitude"] ) };
                const auto rotationFrequency{ read( entry["RotationFrequency"] ) };

                for ( core::u32 axis{}; axis < kCameraShakeAxes; ++axis ) {
                    layer.mLocation[axis] = { .mAmplitude = locationAmplitude[axis], .mFrequency = locationFrequency[axis] };
                    layer.mRotation[axis] = { .mAmplitude = rotationAmplitude[axis], .mFrequency = rotationFrequency[axis] };
                }

                layer.mFieldOfView = { .mAmplitude = entry["FieldOfViewAmplitude"].as<core::f32>( 0.0f ),
                    .mFrequency = entry["FieldOfViewFrequency"].as<core::f32>( layer.mFieldOfView.mFrequency ) };

                if ( const auto keys{ entry["Keys"] }; keys && keys.IsSequence() ) {
                    for ( const auto &key: keys ) {
                        layer.mKeys.push_back( { .mTime = key["Time"].as<core::f32>( 0.0f ), .mLocation = read( key["Location"] ),
                            .mRotation = read( key["Rotation"] ), .mFieldOfView = key["FieldOfView"].as<core::f32>( 0.0f ) } );
                    }
                }

                shake.mLayers.push_back( eastl::move( layer ) );
            }
        }

        shake.Sanitize();
        return shake;
    }

    static auto SerializeComponent( const CameraShakeSourceComponent &source, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Scale" << YAML::Value << source.mScale;
        emitter << YAML::Key << "InnerRadius" << YAML::Value << source.mInnerRadius;
        emitter << YAML::Key << "OuterRadius" << YAML::Value << source.mOuterRadius;
        emitter << YAML::Key << "Falloff" << YAML::Value << source.mFalloff;
        emitter << YAML::Key << "PlayOnStart" << YAML::Value << source.mPlayOnStart;
        emitter << YAML::Key << "Shake" << YAML::Value;
        SerializeCameraShake( source.mShake, emitter );
        emitter << YAML::EndMap;
    }

    static auto DeserializeCameraShakeSource( const YAML::Node &node ) -> CameraShakeSourceComponent {
        CameraShakeSourceComponent source{};
        source.mScale = node["Scale"].as<core::f32>( source.mScale );
        source.mInnerRadius = node["InnerRadius"].as<core::f32>( source.mInnerRadius );
        source.mOuterRadius = node["OuterRadius"].as<core::f32>( source.mOuterRadius );
        source.mFalloff = node["Falloff"].as<core::f32>( source.mFalloff );
        source.mPlayOnStart = node["PlayOnStart"].as<bool>( false );

        if ( const auto shake{ node["Shake"] }; shake && shake.IsMap() ) {
            source.mShake = DeserializeCameraShake( shake );
        }

        source.Sanitize();
        return source;
    }

    static auto DeserializeFocus( const YAML::Node &node ) -> CameraFocus {
        CameraFocus focus{};

        if ( !node ) {
            return focus;
        }

        const auto mode{ node["Mode"].as<core::u32>( 0 ) };
        focus.mMode = mode < core::as<core::u32>( CameraFocusMode::eCount ) ? core::as<CameraFocusMode>( mode ) : focus.mMode;
        focus.mActor = node["Actor"].as<core::u64>( focus.mActor );
        focus.mJoint = node["Joint"].as<std::string>( std::string{} ).c_str();
        focus.mOffset = node["Offset"].as<core::float3>( focus.mOffset );

        if ( const auto &point{ node["ScreenPoint"] }; point && point.IsSequence() && point.size() == 2 ) {
            focus.mScreenPoint = { point[0].as<core::f32>( focus.mScreenPoint.x ), point[1].as<core::f32>( focus.mScreenPoint.y ) };
        }

        focus.mScreenRadius = node["ScreenRadius"].as<core::f32>( focus.mScreenRadius );
        focus.mSmoothing = node["Smoothing"].as<core::f32>( focus.mSmoothing );
        focus.mDelay = node["Delay"].as<core::f32>( focus.mDelay );
        return focus;
    }

    static auto DeserializeDepthOfField( const YAML::Node &depthOfField ) -> DepthOfFieldSettings {
        DepthOfFieldSettings settings{};

        if ( !depthOfField ) {
            return settings;
        }

        settings.mEnabled = depthOfField["Enabled"].as<bool>( settings.mEnabled );
        settings.mAperture = depthOfField["Aperture"].as<core::f32>( settings.mAperture );
        settings.mFocalLength = depthOfField["FocalLength"].as<core::f32>( settings.mFocalLength );
        settings.mFocusDistance = depthOfField["FocusDistance"].as<core::f32>( settings.mFocusDistance );
        settings.mMaxBlurPercent = depthOfField["MaxBlurPercent"].as<core::f32>( settings.mMaxBlurPercent );
        settings.mMaxAperture = depthOfField["MaxAperture"].as<core::f32>(
            glm::min( settings.mMaxAperture, settings.mAperture ) );
        settings.mSensorWidth = depthOfField["SensorWidth"].as<core::f32>( settings.mSensorWidth );
        settings.mUsePhysicalLens = depthOfField["UsePhysicalLens"].as<bool>( settings.mUsePhysicalLens );
        settings.mBladeCount = depthOfField["BladeCount"].as<core::u32>( settings.mBladeCount );
        settings.mBladeCurvature = depthOfField["BladeCurvature"].as<core::f32>(
            settings.mBladeCurvature );
        settings.mBladeRotation = depthOfField["BladeRotation"].as<core::f32>( settings.mBladeRotation );
        settings.mFocus = DeserializeFocus( depthOfField["Focus"] );
        return settings;
    }

    static auto DeserializeVignette( const YAML::Node &vignette ) -> VignetteSettings {
        VignetteSettings vignetteSettings{};

        if ( !vignette ) {
            return vignetteSettings;
        }

        vignetteSettings.mEnabled = vignette["Enabled"].as<bool>( vignetteSettings.mEnabled );
        vignetteSettings.mShape = core::as<VignetteShape>( vignette["Shape"].as<core::u32>( 0 ) );
        const auto readPair{ []( const YAML::Node &node, core::float2 fallback ) -> core::float2 {
            if ( !node ) {
                return fallback;
            }

            if ( !node.IsSequence() || node.size() != 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Expected a two-component vignette parameter." );
            }

            return { node[0].as<core::f32>(), node[1].as<core::f32>() };
        } };
        vignetteSettings.mCenter = readPair( vignette["Center"], vignetteSettings.mCenter );
        vignetteSettings.mHalfSize = readPair( vignette["HalfSize"], vignetteSettings.mHalfSize );
        vignetteSettings.mFeather = vignette["Feather"].as<core::f32>( vignetteSettings.mFeather );
        vignetteSettings.mStrength = vignette["Strength"].as<core::f32>( vignetteSettings.mStrength );

        if ( const auto color{ vignette["Color"] } ) {
            vignetteSettings.mColor = ReadVector( color );
        }

        vignetteSettings.mAspectCorrect = vignette["AspectCorrect"].as<bool>( vignetteSettings.mAspectCorrect );
        return vignetteSettings;
    }

    static auto ReadCamera( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &cameraNode{ reader.mNode };
        const core::f32 nearPlane{ cameraNode["Near"].as<core::f32>( 0.1f ) };
        const core::f32 farPlane{ cameraNode["Far"].as<core::f32>( 1000 ) };

        const bool orthographic{ cameraNode["Projection"].as<core::i32>( 1 ) == 0 };

        if ( nearPlane < 0 || ( !orthographic && nearPlane == 0 ) || farPlane <= nearPlane ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid camera depth range." );
        }

        const auto lens{ DeserializeDepthOfField( cameraNode["DepthOfField"] ) };
        const auto vignette{ DeserializeVignette( cameraNode["Vignette"] ) };
        const auto grain{ cameraNode["FilmGrain"] ? material::DeserializeFilmGrain( cameraNode["FilmGrain"] ) : FilmGrainSettings{} };
        const auto exposure{ DeserializeExposure( cameraNode["Exposure"] ) };

        return [node = cameraNode, lens, vignette, grain, exposure]( ComponentTarget &target ) {
            auto &cameraComponent{ target.mActor.AddComponent<CameraComponent>() };
            auto &camera{ cameraComponent.GetCamera() };
            camera.SetProjectionType( node["Projection"].as<core::i32>( 1 ) == 0
                                          ? ProjectionType::eOrthographic
                                          : ProjectionType::ePerspective );
            camera.SetClipPlanes( node["Near"].as<core::f32>( 0.1f ), node["Far"].as<core::f32>( 1000 ) );
            camera.SetFieldOfView( node["Fov"].as<core::f32>( 45 ) );
            camera.SetOrthographicHeight( node["OrthographicHeight"].as<core::f32>( 20 ) );

            if ( node["Viewport"] ) {
                const auto viewport{ ReadVector( node["Viewport"] ) };

                if ( viewport.x > 0 && viewport.y > 0 ) {
                    camera.SetViewportSize( viewport.x, viewport.y );
                }
            }

            const bool mainCamera{ node["Main"].as<bool>( true ) && ( !target.mAppending || !target.mHasMainCamera ) };
            cameraComponent.SetMainCamera( mainCamera );
            target.mHasMainCamera |= mainCamera;
            cameraComponent.SetPriority( node["Priority"].as<core::i32>( 0 ) );
            cameraComponent.SetBlendTime( node["BlendTime"].as<core::f32>( 0.0f ) );
            cameraComponent.SetFixedAspectRatio( node["FixedAspect"].as<bool>( false ) );
            cameraComponent.SetSkyboxBlur( node["SkyboxBlur"].as<core::f32>( 0.3f ) );
            cameraComponent.SetClearFlags( static_cast<CameraClearFlags>( node["ClearFlags"].as<core::i32>( 0 ) ) );

            if ( const auto color{ node["ClearColor"] }; color && color.IsSequence() && color.size() == 4 ) {
                cameraComponent.SetClearColor( mikoto::core::float4{
                    color[0].as<core::f32>(), color[1].as<core::f32>(), color[2].as<core::f32>(),
                    color[3].as<core::f32>() } );
            }

            camera.SetDepthOfFieldSettings( lens );
            camera.SetFilmGrainSettings( grain );
            camera.SetExposureSettings( exposure );
            camera.SetVignetteSettings( vignette );
        };
    }

    // The volume whose exposure the camera takes. The metering starts over.
    static auto ReconnectCamera( ActorReferences &references ) -> void {
        if ( !references.mActor.HasComponent<CameraComponent>() || !references.mActor.GetComponent<CameraComponent>().HasCamera() ) {
            return;
        }

        auto &camera{ references.mActor.GetComponent<CameraComponent>().GetCamera() };
        auto exposure{ camera.GetExposureSettings() };
        exposure.mVolumeEntityID = references.mFind( exposure.mVolumeEntityID );
        camera.SetExposureSettings( exposure );
        camera.ResetExposure();

        auto lens{ camera.GetDepthOfFieldSettings() };
        lens.mFocus.mActor = references.mFind( lens.mFocus.mActor );
        camera.SetDepthOfFieldSettings( lens );
    }

    auto AddCameraSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "CameraComponent",
            .mHas = &HasComponentToWrite<CameraComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<CameraComponent>(), writer.mOutput );
            },
            .mRead = &ReadCamera,
            .mCopy = &CopyComponent<CameraComponent>,
            .mReconnect = &ReconnectCamera,
        } );

        serializers.Add( {
            .mKey = "SpringArmComponent",
            .mHas = &HasComponentToWrite<SpringArmComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SpringArmComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeSpringArm( reader.mNode ) );
            },
            .mCopy = &CopyComponent<SpringArmComponent>,
        } );

        serializers.Add( {
            .mKey = "CameraShakeSourceComponent",
            .mHas = &HasComponentToWrite<CameraShakeSourceComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<CameraShakeSourceComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeCameraShakeSource( reader.mNode ) );
            },
            .mCopy = &CopyComponent<CameraShakeSourceComponent>,
        } );
    }
}// namespace mikoto::scene
