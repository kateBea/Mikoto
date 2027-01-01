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
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    static auto SerializeFocus( const CameraFocus &focus, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kKey << "Focus" << yaml::kValue << yaml::kBeginMap;
        emitter << yaml::kKey << "Mode" << yaml::kValue << core::as<core::u32>( focus.mMode );
        emitter << yaml::kKey << "Actor" << yaml::kValue << focus.mActor;
        emitter << yaml::kKey << "Joint" << yaml::kValue << focus.mJoint.c_str();
        emitter << yaml::kKey << "Offset" << yaml::kValue << focus.mOffset;
        emitter << yaml::kKey << "ScreenPoint" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence
                << focus.mScreenPoint.x << focus.mScreenPoint.y << yaml::kEndSequence;
        emitter << yaml::kKey << "ScreenRadius" << yaml::kValue << focus.mScreenRadius;
        emitter << yaml::kKey << "Smoothing" << yaml::kValue << focus.mSmoothing;
        emitter << yaml::kKey << "Delay" << yaml::kValue << focus.mDelay;
        emitter << yaml::kEndMap;
    }

    static auto SerializeComponent( const CameraComponent &cameraComponent, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << yaml::kBeginMap;

        if ( cameraComponent.HasCamera() ) {
            const auto &camera{ cameraComponent.GetCamera() };
            emitter << yaml::kKey << "Projection" << yaml::kValue << static_cast<core::i32>( camera.GetProjectionType() );
            emitter << yaml::kKey << "Fov" << yaml::kValue << camera.GetFOV();
            emitter << yaml::kKey << "Near" << yaml::kValue << camera.GetNearPlane();
            emitter << yaml::kKey << "Far" << yaml::kValue << camera.GetFarPlane();
            emitter << yaml::kKey << "OrthographicHeight" << yaml::kValue << camera.GetOrthographicHeight();
            emitter << yaml::kKey << "Main" << yaml::kValue << cameraComponent.IsMainCamera();

            // Files without them stay as they were.
            if ( cameraComponent.GetPriority() != 0 ) {
                emitter << yaml::kKey << "Priority" << yaml::kValue << cameraComponent.GetPriority();
            }

            if ( cameraComponent.GetBlendTime() > 0.0f ) {
                emitter << yaml::kKey << "BlendTime" << yaml::kValue << cameraComponent.GetBlendTime();
            }

            if ( const auto &pixels{ camera.GetPixelArt() }; pixels != PixelArtSettings{} ) {
                emitter << yaml::kKey << "PixelArt" << yaml::kValue << yaml::kFlow << yaml::kBeginMap;
                emitter << yaml::kKey << "Enabled" << yaml::kValue << pixels.mEnabled;
                emitter << yaml::kKey << "PictureHeight" << yaml::kValue << pixels.mPictureHeight;
                emitter << yaml::kEndMap;
            }

            emitter << yaml::kKey << "FixedAspect" << yaml::kValue << cameraComponent.IsAspectRatioFixed();
            emitter << yaml::kKey << "Viewport" << yaml::kValue << mikoto::core::float3{ camera.GetViewPort().first, camera.GetViewPort().second, 0 };
            emitter << yaml::kKey << "ClearFlags" << yaml::kValue << static_cast<core::i32>( cameraComponent.GetClearFlags() );
            emitter << yaml::kKey << "ClearColor" << yaml::kValue << mikoto::core::float4{ cameraComponent.GetClearColor() };
            emitter << yaml::kKey << "SkyboxBlur" << yaml::kValue << cameraComponent.GetSkyboxBlur();

            const auto &settings{ camera.GetDepthOfFieldSettings() };
            emitter << yaml::kKey << "DepthOfField" << yaml::kValue << yaml::kBeginMap;
            emitter << yaml::kKey << "Enabled" << yaml::kValue << settings.mEnabled;
            emitter << yaml::kKey << "Aperture" << yaml::kValue << settings.mAperture;
            emitter << yaml::kKey << "FocalLength" << yaml::kValue << settings.mFocalLength;
            emitter << yaml::kKey << "FocusDistance" << yaml::kValue << settings.mFocusDistance;
            emitter << yaml::kKey << "MaxBlurPercent" << yaml::kValue << settings.mMaxBlurPercent;
            emitter << yaml::kKey << "MaxAperture" << yaml::kValue << settings.mMaxAperture;
            emitter << yaml::kKey << "SensorWidth" << yaml::kValue << settings.mSensorWidth;
            emitter << yaml::kKey << "UsePhysicalLens" << yaml::kValue << settings.mUsePhysicalLens;
            emitter << yaml::kKey << "BladeCount" << yaml::kValue << settings.mBladeCount;
            emitter << yaml::kKey << "BladeCurvature" << yaml::kValue << settings.mBladeCurvature;
            emitter << yaml::kKey << "BladeRotation" << yaml::kValue << settings.mBladeRotation;
            SerializeFocus( settings.mFocus, emitter );
            emitter << yaml::kEndMap;

            const auto &vignette{ camera.GetVignetteSettings() };
            emitter << yaml::kKey << "Vignette" << yaml::kValue << yaml::kBeginMap;
            emitter << yaml::kKey << "Enabled" << yaml::kValue << vignette.mEnabled;
            emitter << yaml::kKey << "Shape" << yaml::kValue << core::as<core::u32>( vignette.mShape );
            emitter << yaml::kKey << "Center" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence
                    << vignette.mCenter.x << vignette.mCenter.y << yaml::kEndSequence;
            emitter << yaml::kKey << "HalfSize" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence
                    << vignette.mHalfSize.x << vignette.mHalfSize.y << yaml::kEndSequence;
            emitter << yaml::kKey << "Feather" << yaml::kValue << vignette.mFeather;
            emitter << yaml::kKey << "Strength" << yaml::kValue << vignette.mStrength;
            emitter << yaml::kKey << "Color" << yaml::kValue << vignette.mColor;
            emitter << yaml::kKey << "AspectCorrect" << yaml::kValue << vignette.mAspectCorrect;
            emitter << yaml::kEndMap;

            emitter << yaml::kKey << "FilmGrain" << yaml::kValue << material::SerializeFilmGrain( camera.GetFilmGrainSettings() );
            emitter << yaml::kKey << "Exposure" << yaml::kValue << SerializeExposure( camera.GetExposureSettings() );
        }

        emitter << yaml::kEndMap;
    }

    static auto SerializeComponent( const SpringArmComponent &arm, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Target" << yaml::kValue << arm.mTarget;
        emitter << yaml::kKey << "PivotHeight" << yaml::kValue << arm.mPivotHeight;
        emitter << yaml::kKey << "ArmLength" << yaml::kValue << arm.mArmLength;
        emitter << yaml::kKey << "MinArmLength" << yaml::kValue << arm.mMinArmLength;
        emitter << yaml::kKey << "MaxArmLength" << yaml::kValue << arm.mMaxArmLength;
        emitter << yaml::kKey << "Yaw" << yaml::kValue << arm.mYaw;
        emitter << yaml::kKey << "Pitch" << yaml::kValue << arm.mPitch;
        emitter << yaml::kKey << "MinPitch" << yaml::kValue << arm.mMinPitch;
        emitter << yaml::kKey << "MaxPitch" << yaml::kValue << arm.mMaxPitch;
        emitter << yaml::kKey << "Roll" << yaml::kValue << arm.mRoll;
        emitter << yaml::kKey << "RotationSpeed" << yaml::kValue << arm.mRotationSpeed;
        emitter << yaml::kKey << "ZoomSensitivity" << yaml::kValue << arm.mZoomSensitivity;
        emitter << yaml::kKey << "ShoulderOffset" << yaml::kValue << arm.mShoulderOffset;
        emitter << yaml::kKey << "HeightNear" << yaml::kValue << arm.mHeightNear;
        emitter << yaml::kKey << "HeightFar" << yaml::kValue << arm.mHeightFar;
        emitter << yaml::kKey << "RightShoulder" << yaml::kValue << arm.mRightShoulder;
        emitter << yaml::kKey << "AutoSwapShoulder" << yaml::kValue << arm.mAutoSwapShoulder;
        emitter << yaml::kKey << "ShoulderSwapTime" << yaml::kValue << arm.mShoulderSwapTime;
        emitter << yaml::kKey << "Collision" << yaml::kValue << arm.mCollision;
        emitter << yaml::kKey << "ProbeRadius" << yaml::kValue << arm.mProbeRadius;
        emitter << yaml::kKey << "FollowSpeed" << yaml::kValue << arm.mFollowSpeed;
        emitter << yaml::kKey << "AimArmLength" << yaml::kValue << arm.mAimArmLength;
        emitter << yaml::kKey << "AimShoulderOffset" << yaml::kValue << arm.mAimShoulderOffset;
        emitter << yaml::kKey << "AimFieldOfView" << yaml::kValue << arm.mAimFieldOfView;
        emitter << yaml::kKey << "AimBlendTime" << yaml::kValue << arm.mAimBlendTime;
        emitter << yaml::kKey << "FieldOfView" << yaml::kValue << arm.mFieldOfView;
        emitter << yaml::kEndMap;
    }

    static auto SerializeComponent( const KeepInViewComponent &keep, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Height" << yaml::kValue << keep.mHeight
                << yaml::kKey << "Radius" << yaml::kValue << keep.mRadius
                << yaml::kKey << "Remaining" << yaml::kValue << keep.mRemaining
                << yaml::kKey << "FadeSeconds" << yaml::kValue << keep.mFadeSeconds;

        if ( keep.mLayer ) {
            emitter << yaml::kKey << "Layer" << yaml::kValue << *keep.mLayer;
        }

        emitter << yaml::kEndMap;
    }

    static auto DeserializeKeepInView( const yaml::Node &node ) -> KeepInViewComponent {
        KeepInViewComponent keep{};
        keep.mHeight = node["Height"].as<core::f32>( keep.mHeight );
        keep.mRadius = glm::max( node["Radius"].as<core::f32>( keep.mRadius ), 0.0f );
        keep.mRemaining = glm::clamp( node["Remaining"].as<core::f32>( keep.mRemaining ), 0.0f, 1.0f );
        keep.mFadeSeconds = glm::max( node["FadeSeconds"].as<core::f32>( keep.mFadeSeconds ), 0.0f );

        if ( const auto layer{ node["Layer"] } ) {
            keep.mLayer = layer.as<core::u32>();
        }

        return keep;
    }

    static auto DeserializeSpringArm( const yaml::Node &node ) -> SpringArmComponent {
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
    static auto SerializeCameraShake( const CameraShake &shake, yaml::Emitter &emitter ) -> void {
        const auto axes{ []( const eastl::array<CameraShakeChannel, kCameraShakeAxes> &channels, bool amplitude ) {
            return core::float3{ amplitude ? channels[0].mAmplitude : channels[0].mFrequency, amplitude ? channels[1].mAmplitude : channels[1].mFrequency,
                amplitude ? channels[2].mAmplitude : channels[2].mFrequency };
        } };

        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Duration" << yaml::kValue << shake.mDuration;
        emitter << yaml::kKey << "BlendIn" << yaml::kValue << shake.mBlendIn;
        emitter << yaml::kKey << "BlendOut" << yaml::kValue << shake.mBlendOut;
        emitter << yaml::kKey << "Layers" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &layer: shake.mLayers ) {
            emitter << yaml::kBeginMap;
            emitter << yaml::kKey << "Pattern" << yaml::kValue << static_cast<core::u32>( layer.mPattern );
            emitter << yaml::kKey << "LocationAmplitude" << yaml::kValue << axes( layer.mLocation, true );
            emitter << yaml::kKey << "LocationFrequency" << yaml::kValue << axes( layer.mLocation, false );
            emitter << yaml::kKey << "RotationAmplitude" << yaml::kValue << axes( layer.mRotation, true );
            emitter << yaml::kKey << "RotationFrequency" << yaml::kValue << axes( layer.mRotation, false );
            emitter << yaml::kKey << "FieldOfViewAmplitude" << yaml::kValue << layer.mFieldOfView.mAmplitude;
            emitter << yaml::kKey << "FieldOfViewFrequency" << yaml::kValue << layer.mFieldOfView.mFrequency;
            emitter << yaml::kKey << "Keys" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &key: layer.mKeys ) {
                emitter << yaml::kBeginMap;
                emitter << yaml::kKey << "Time" << yaml::kValue << key.mTime;
                emitter << yaml::kKey << "Location" << yaml::kValue << key.mLocation;
                emitter << yaml::kKey << "Rotation" << yaml::kValue << key.mRotation;
                emitter << yaml::kKey << "FieldOfView" << yaml::kValue << key.mFieldOfView;
                emitter << yaml::kEndMap;
            }

            emitter << yaml::kEndSequence;
            emitter << yaml::kEndMap;
        }

        emitter << yaml::kEndSequence;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeCameraShake( const yaml::Node &node ) -> CameraShake {
        CameraShake shake{};
        shake.mDuration = node["Duration"].as<core::f32>( shake.mDuration );
        shake.mBlendIn = node["BlendIn"].as<core::f32>( shake.mBlendIn );
        shake.mBlendOut = node["BlendOut"].as<core::f32>( shake.mBlendOut );

        const auto read{ []( const yaml::Node &value ) { return value ? value.as<core::float3>() : core::float3{}; } };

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

    static auto SerializeComponent( const CameraShakeSourceComponent &source, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Scale" << yaml::kValue << source.mScale;
        emitter << yaml::kKey << "InnerRadius" << yaml::kValue << source.mInnerRadius;
        emitter << yaml::kKey << "OuterRadius" << yaml::kValue << source.mOuterRadius;
        emitter << yaml::kKey << "Falloff" << yaml::kValue << source.mFalloff;
        emitter << yaml::kKey << "PlayOnStart" << yaml::kValue << source.mPlayOnStart;
        emitter << yaml::kKey << "Shake" << yaml::kValue;
        SerializeCameraShake( source.mShake, emitter );
        emitter << yaml::kEndMap;
    }

    static auto DeserializeCameraShakeSource( const yaml::Node &node ) -> CameraShakeSourceComponent {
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

    static auto DeserializeFocus( const yaml::Node &node ) -> CameraFocus {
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

    static auto DeserializeDepthOfField( const yaml::Node &depthOfField ) -> DepthOfFieldSettings {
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

    static auto DeserializeVignette( const yaml::Node &vignette ) -> VignetteSettings {
        VignetteSettings vignetteSettings{};

        if ( !vignette ) {
            return vignetteSettings;
        }

        vignetteSettings.mEnabled = vignette["Enabled"].as<bool>( vignetteSettings.mEnabled );
        vignetteSettings.mShape = core::as<VignetteShape>( vignette["Shape"].as<core::u32>( 0 ) );
        const auto readPair{ []( const yaml::Node &node, core::float2 fallback ) -> core::float2 {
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

            if ( const auto pixels{ node["PixelArt"] } ) {
                camera.SetPixelArt( {
                    .mEnabled = pixels["Enabled"].as<bool>( false ),
                    .mPictureHeight = pixels["PictureHeight"].as<core::u32>( PixelArtSettings{}.mPictureHeight ),
                } );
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
            .mKey = "KeepInViewComponent",
            .mHas = &HasComponentToWrite<KeepInViewComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<KeepInViewComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeKeepInView( reader.mNode ) );
            },
            .mCopy = &CopyComponent<KeepInViewComponent>,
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
