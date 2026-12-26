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

#include <EASTL/numeric_limits.h>

#include <glm/glm.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/Utility.hh>

#include <Particles/ParticleEmitter.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

namespace mikoto::scene {

    static auto SerializeComponent( const MeshComponent &meshComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << YAML::BeginMap;

        emitter << YAML::Key << "MeshIndex" << YAML::Value << meshComponent.GetMeshIndex();
        emitter << YAML::Key << "ModelPath" << YAML::Value << meshComponent.GetModelPath().GetC_Str();

        // Only chosen layers are written; automatic is the default.
        if ( meshComponent.GetDecalLayers() != MeshComponent::kDecalLayersAutomatic ) {
            emitter << YAML::Key << "DecalLayers" << YAML::Value << meshComponent.GetDecalLayers();
        }

        if ( meshComponent.IsDecalMesh() ) {
            emitter << YAML::Key << "DecalMeshMode" << YAML::Value << static_cast<core::u32>( meshComponent.GetDecalMeshMode() );
            emitter << YAML::Key << "DecalMeshChannels" << YAML::Value << meshComponent.GetDecalMeshChannels();
        }

        emitter << YAML::EndMap;
    }

    // Each light's intensity is saved under the name of its unit's quantity ( LightUnits.hh ).
    static constexpr core::cstr kIlluminanceKey{ "Illuminance" };   // directional, lx
    static constexpr core::cstr kPowerKey{ "LuminousPower" };       // point and spot, lm
    static constexpr core::cstr kLuminanceKey{ "Luminance" };       // area, nits

    static auto SerializeLight( const LightComponent &component ) -> YAML::Node {
        MKT_BEGIN_PROFILER();
        YAML::Node node;
        node["Type"] = static_cast<int>( component.GetActiveType() );
        const auto write = [&]( const auto &light, const core::cstr intensityKey ) {
            YAML::Node item;

            for ( int i = 0; i < 3; ++i ) {
                item["Color"].push_back( light.GetColor()[i] );
            }

            item[intensityKey] = light.GetIntensity();
            item["CastShadows"] = light.IsShadowCaster();

            if constexpr ( requires { light.GetSourceRadius(); } ) {
                item["SourceRadius"] = light.GetSourceRadius();
            }

            if constexpr ( requires { light.GetAngularRadius(); } ) {
                item["AngularRadius"] = light.GetAngularRadius();
            }

            if constexpr ( requires { light.GetRadius(); } ) {
                item["Radius"] = light.GetRadius();
            }

            if constexpr ( requires { light.GetRange(); } ) {
                item["Range"] = light.GetRange();
            }

            if constexpr ( requires { light.GetDirection(); } ) {
                for ( int i = 0; i < 3; ++i ) {
                    item["Direction"].push_back( light.GetDirection()[i] );
                }
            }

            if constexpr ( requires { light.GetInnerConeAngle(); } ) {
                item["InnerConeAngle"] = light.GetInnerConeAngle();
                item["OuterConeAngle"] = light.GetOuterConeAngle();
            }

            // Point and spot lights may carry an IES profile ( renderer::IesProfile ).
            if constexpr ( requires { light.GetInnerConeAngle(); } || requires { light.GetSourceRadius(); } ) {
                if ( !light.GetIesProfilePath().IsEmpty() ) {
                    item["IesProfile"] = light.GetIesProfilePath().GetC_Str();
                }
            }

            if constexpr ( requires { light.GetSize(); light.IsTwoSided(); } ) {
                item["Shape"] = static_cast<int>( light.GetShape() );
                item["Size"].push_back( light.GetSize().x );
                item["Size"].push_back( light.GetSize().y );
                item["TwoSided"] = light.IsTwoSided();
                item["UseMaterialEmission"] = light.IsMaterialEmissionEnabled();
                item["EmissionSource"] = light.GetEmissionSourceEntityID();
            }

            return item;
        };
        node["Directional"] = write( component.Get<renderer::DirectionalLight>(), kIlluminanceKey );
        node["Point"] = write( component.Get<renderer::PointLight>(), kPowerKey );
        node["Spot"] = write( component.Get<renderer::SpotLight>(), kPowerKey );
        node["Area"] = write( component.Get<renderer::AreaLight>(), kLuminanceKey );
        return node;
    }

    static auto DeserializeLight( const YAML::Node &node ) -> LightComponent {
        MKT_BEGIN_PROFILER();
        LightComponent result;

        if ( node["Type"] ) {
            const int type = node["Type"].as<int>();

            if ( type < 0 || type > 4 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid light type." );
            }

            result.SetActiveType( static_cast<renderer::LightType>( type ) );
        }

        const auto scalar = []( const YAML::Node &value ) {
            const float f = value.as<float>();
            return f;
        };
        const auto vector = [&]( const YAML::Node &value ) {
            if ( !value.IsSequence() || value.size() != 3 ) {
                MKT_THROW_RUNTIME_ERROR( "Light vectors require three numbers." );
            }

            return core::float3{ scalar( value[0] ), scalar( value[1] ), scalar( value[2] ) };
        };
        const auto read = [&]( auto &light, const YAML::Node &item, const core::cstr intensityKey ) {
            if ( !item ) {
                return;
            }

            if ( item["Color"] ) {
                light.SetColor( vector( item["Color"] ) );
            }

            if ( item[intensityKey] ) {
                light.SetIntensity( scalar( item[intensityKey] ) );
            }

            if ( item["CastShadows"] ) {
                light.SetIsShadowCaster( item["CastShadows"].as<bool>() );
            }

            if constexpr ( requires { light.SetSourceRadius( 0.0f ); } ) {
                if ( item["SourceRadius"] ) {
                    light.SetSourceRadius( scalar( item["SourceRadius"] ) );
                }
            }

            if constexpr ( requires { light.SetAngularRadius( 0.0f ); } ) {
                if ( item["AngularRadius"] ) {
                    light.SetAngularRadius( scalar( item["AngularRadius"] ) );
                }
            }

            if constexpr ( requires { light.GetRadius(); } ) {
                if ( item["Radius"] ) {
                    light.SetRadius( scalar( item["Radius"] ) );
                }
            }

            if constexpr ( requires { light.GetDirection(); } ) {
                if ( item["Direction"] ) {
                    light.SetDirection( vector( item["Direction"] ) );
                }
            }

            if constexpr ( requires { light.GetInnerConeAngle(); } ) {
                // Old scenes stored an outer half-angle plus fade width. Convert
                // those values once on load, then save explicit inner/outer angles.
                const float legacyOuter{ item["Angle"] ? scalar( item["Angle"] ) : light.GetOuterConeAngle() };
                const float legacySoftness{ item["Softness"] ? scalar( item["Softness"] ) :
                    light.GetOuterConeAngle() - light.GetInnerConeAngle() };
                const float outer{ item["OuterConeAngle"] ? scalar( item["OuterConeAngle"] ) : legacyOuter };
                const float inner{ item["InnerConeAngle"] ? scalar( item["InnerConeAngle"] ) :
                    glm::max( 0.0f, legacyOuter - legacySoftness ) };
                light.SetConeAngles( inner, outer );
            }

            if constexpr ( requires { light.GetInnerConeAngle(); } || requires { light.GetSourceRadius(); } ) {
                if ( item["IesProfile"] ) {
                    light.SetIesProfile( filesystem::Path{ item["IesProfile"].as<std::string>().c_str() } );
                }
            }

            if constexpr ( requires { light.GetSize(); light.IsTwoSided(); } ) {
                if ( const auto shape{ item["Shape"] } ) {
                    const int value{ shape.as<int>() };

                    if ( value < 0 || value > static_cast<int>( renderer::AreaLightShape::eTube ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid area light shape." );
                    }

                    light.SetShape( static_cast<renderer::AreaLightShape>( value ) );
                }

                if ( item["Range"] ) {
                    light.SetRange( scalar( item["Range"] ) );
                }

                if ( const auto size{ item["Size"] } ) {
                    if ( !size.IsSequence() || size.size() != 2 ) {
                        MKT_THROW_RUNTIME_ERROR( "Area light size requires two numbers." );
                    }

                    light.SetSize( { scalar( size[0] ), scalar( size[1] ) } );
                }

                if ( item["TwoSided"] ) {
                    light.SetTwoSided( item["TwoSided"].as<bool>() );
                }
                if ( item["UseMaterialEmission"] ) {
                    light.SetMaterialEmissionEnabled( item["UseMaterialEmission"].as<bool>() );
                }
                if ( item["EmissionSource"] ) {
                    light.SetEmissionSourceEntityID( item["EmissionSource"].as<core::u64>() );
                }
            }
        };

        read( result.Get<renderer::DirectionalLight>(), node["Directional"], kIlluminanceKey );
        read( result.Get<renderer::PointLight>(), node["Point"], kPowerKey );
        read( result.Get<renderer::SpotLight>(), node["Spot"], kPowerKey );
        read( result.Get<renderer::AreaLight>(), node["Area"], kLuminanceKey );
        return result;
    }

    static auto SerializeComponent( const LightComponent &lightComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeLight( lightComponent );
    }

    static auto SerializeComponent( const SkyLightComponent &sky, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        emitter << YAML::BeginMap
                << YAML::Key << "Enabled" << YAML::Value << sky.IsEnabled()
                << YAML::Key << "Source" << YAML::Value << core::as<core::u32>( sky.GetSource() )
                << YAML::Key << "Intensity" << YAML::Value << sky.GetIntensity()
                << YAML::Key << "OcclusionEnabled" << YAML::Value << sky.IsOcclusionEnabled()
                << YAML::Key << "OcclusionDistance" << YAML::Value << sky.GetOcclusionDistance()
                << YAML::Key << "OcclusionSamplesPerFrame" << YAML::Value << sky.GetOcclusionSamplesPerFrame();

        if ( sky.GetEnvironmentMaterial() ) {
            emitter << YAML::Key << "MaterialPath" << YAML::Value << materialFiles.Save( sky.GetEnvironmentMaterial() ).GetC_Str();
        }

        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( SkyboxMaterialComponent component, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        MKT_BEGIN_PROFILER();
        YAML::Node node{};

        if ( auto material{ component.GetMaterial() } ) {
            node["MaterialPath"] = materialFiles.Save( material ).GetC_Str();
        }

        emitter << node;
    }

    static auto SerializeComponent( const PostProcessMaterialComponent &component, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        YAML::Node node{};
        node["CameraEntityID"] = component.GetCameraEntityID();

        if ( const auto material{ component.GetMaterial() } ) {
            node["MaterialPath"] = materialFiles.Save( material ).GetC_Str();
        }

        emitter << node;
    }

    static auto SerializeComponent( const PostProcessVolumeComponent &component, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        auto node{ SerializePostProcessVolume( component.GetSettings() ) };
        node["SceneMaterialEntityID"] = component.GetSceneMaterialEntityID();
        if ( const auto material{ component.GetMaterial() } ) {
            node["MaterialPath"] = materialFiles.Save( material ).GetC_Str();
        }
        emitter << node;
    }

    static auto SerializeComponent( const DecalComponent &decal, YAML::Emitter &emitter ) -> void {
        const auto &settings{ decal.mSettings };

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "DecalPath" << YAML::Value << decal.mAsset.GetC_Str();
        emitter << YAML::Key << "Size" << YAML::Value;
        EmitFloats( emitter, { decal.mSize.x, decal.mSize.y, decal.mSize.z } );
        emitter << YAML::Key << "Tint" << YAML::Value;
        EmitFloats( emitter, { decal.mTint.r, decal.mTint.g, decal.mTint.b, decal.mTint.a } );
        emitter << YAML::Key << "SortOrder" << YAML::Value << decal.mSortOrder;
        emitter << YAML::Key << "Layers" << YAML::Value << decal.mLayers;
        emitter << YAML::Key << "FadeDistance" << YAML::Value << decal.mFadeDistance;
        emitter << YAML::Key << "FadeLength" << YAML::Value << decal.mFadeLength;
        emitter << YAML::Key << "Frame" << YAML::Value << decal.mFrame;

        emitter << YAML::Key << "BaseColorPath" << YAML::Value << settings.GetTexture( DecalTexture::eBaseColor ).GetC_Str();
        emitter << YAML::Key << "NormalPath" << YAML::Value << settings.GetTexture( DecalTexture::eNormal ).GetC_Str();
        emitter << YAML::Key << "OrmPath" << YAML::Value << settings.GetTexture( DecalTexture::eOrm ).GetC_Str();
        emitter << YAML::Key << "EmissionPath" << YAML::Value << settings.GetTexture( DecalTexture::eEmission ).GetC_Str();
        emitter << YAML::Key << "DecalMaterialPath" << YAML::Value << settings.mMaterial.GetC_Str();
        emitter << YAML::Key << "AlbedoMix" << YAML::Value << settings.mAlbedoMix;
        emitter << YAML::Key << "NormalStrength" << YAML::Value << settings.mNormalStrength;
        emitter << YAML::Key << "EmissionStrength" << YAML::Value << settings.mEmissionStrength;
        emitter << YAML::Key << "Roughness" << YAML::Value << settings.mRoughness;
        emitter << YAML::Key << "Metallic" << YAML::Value << settings.mMetallic;
        emitter << YAML::Key << "Channels" << YAML::Value << settings.mChannels;
        emitter << YAML::Key << "AngleFadeStart" << YAML::Value << settings.mAngleFadeStart;
        emitter << YAML::Key << "AngleFadeEnd" << YAML::Value << settings.mAngleFadeEnd;
        emitter << YAML::Key << "DepthFade" << YAML::Value << settings.mDepthFade;
        emitter << YAML::Key << "Tiling" << YAML::Value;
        EmitFloats( emitter, { settings.mTiling.x, settings.mTiling.y } );
        emitter << YAML::Key << "Offset" << YAML::Value;
        EmitFloats( emitter, { settings.mOffset.x, settings.mOffset.y } );
        emitter << YAML::Key << "AffectsTransparent" << YAML::Value << settings.mAffectsTransparent;
        emitter << YAML::Key << "Frames" << YAML::Value;
        WriteDecalFrames( emitter, settings.mFrames, settings.mFrames.mSheet.GetPathTyped<std::string>() );
        emitter << YAML::EndMap;
    }

    static auto ReadDecalFloats( const YAML::Node &node, core::usize count, core::f32 *values ) -> void {
        if ( node && node.IsSequence() && node.size() == count ) {
            for ( core::usize index{}; index < count; ++index ) {
                values[index] = node[index].as<core::f32>();
            }
        }
    }

    static auto DeserializeDecal( const YAML::Node &node ) -> DecalComponent {
        DecalComponent decal{};
        auto &settings{ decal.mSettings };
        const auto path{ [&]( const char *key ) { return filesystem::Path{ node[key].as<std::string>( "" ).c_str() }; } };

        decal.mAsset = path( "DecalPath" );
        ReadDecalFloats( node["Size"], 3, &decal.mSize.x );
        decal.mTint = ReadFloat4( node["Tint"], core::float4{ 1.0f } );
        decal.mSortOrder = node["SortOrder"].as<core::i32>( 0 );
        decal.mLayers = node["Layers"].as<core::u32>( kDecalLayersAll ) & kDecalLayersAll;
        decal.mFadeDistance = node["FadeDistance"].as<core::f32>( decal.mFadeDistance );
        decal.mFadeLength = node["FadeLength"].as<core::f32>( decal.mFadeLength );
        decal.mFrame = node["Frame"].as<core::i32>( decal.mFrame );

        settings.SetTexture( DecalTexture::eBaseColor, path( "BaseColorPath" ) );
        settings.SetTexture( DecalTexture::eNormal, path( "NormalPath" ) );
        settings.SetTexture( DecalTexture::eOrm, path( "OrmPath" ) );
        settings.SetTexture( DecalTexture::eEmission, path( "EmissionPath" ) );
        settings.mMaterial = path( "DecalMaterialPath" );
        settings.mAlbedoMix = node["AlbedoMix"].as<core::f32>( settings.mAlbedoMix );
        settings.mNormalStrength = node["NormalStrength"].as<core::f32>( settings.mNormalStrength );
        settings.mEmissionStrength = node["EmissionStrength"].as<core::f32>( settings.mEmissionStrength );
        settings.mRoughness = node["Roughness"].as<core::f32>( settings.mRoughness );
        settings.mMetallic = node["Metallic"].as<core::f32>( settings.mMetallic );
        settings.mChannels = node["Channels"].as<core::u32>( settings.mChannels ) & kDecalChannelAll;
        settings.mAngleFadeStart = node["AngleFadeStart"].as<core::f32>( settings.mAngleFadeStart );
        settings.mAngleFadeEnd = node["AngleFadeEnd"].as<core::f32>( settings.mAngleFadeEnd );
        settings.mDepthFade = node["DepthFade"].as<core::f32>( settings.mDepthFade );
        ReadDecalFloats( node["Tiling"], 2, &settings.mTiling.x );
        ReadDecalFloats( node["Offset"], 2, &settings.mOffset.x );
        settings.mAffectsTransparent = node["AffectsTransparent"].as<bool>( false );
        settings.mFrames = ReadDecalFrames( node["Frames"] );
        return decal;
    }

    static auto SerializeComponent( const ReflectionProbeComponent &probe, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Shape" << YAML::Value << static_cast<core::u32>( probe.mShape );
        emitter << YAML::Key << "ProxySize" << YAML::Value;
        EmitFloats( emitter, { probe.mProxySize.x, probe.mProxySize.y, probe.mProxySize.z } );
        emitter << YAML::Key << "ProxyRadius" << YAML::Value << probe.mProxyRadius;
        emitter << YAML::Key << "InfluenceSize" << YAML::Value;
        EmitFloats( emitter, { probe.mInfluenceSize.x, probe.mInfluenceSize.y, probe.mInfluenceSize.z } );
        emitter << YAML::Key << "InfluenceRadius" << YAML::Value << probe.mInfluenceRadius;
        emitter << YAML::Key << "BlendDistance" << YAML::Value << probe.mBlendDistance;
        emitter << YAML::Key << "CaptureOffset" << YAML::Value;
        EmitFloats( emitter, { probe.mCaptureOffset.x, probe.mCaptureOffset.y, probe.mCaptureOffset.z } );
        emitter << YAML::Key << "NearPlane" << YAML::Value << probe.mNearPlane;
        emitter << YAML::Key << "FarPlane" << YAML::Value << probe.mFarPlane;
        emitter << YAML::Key << "Resolution" << YAML::Value << static_cast<core::u32>( probe.mResolution );
        emitter << YAML::Key << "Intensity" << YAML::Value << probe.mIntensity;
        emitter << YAML::Key << "Priority" << YAML::Value << probe.mPriority;
        emitter << YAML::Key << "BoxProjection" << YAML::Value << probe.mBoxProjection;
        emitter << YAML::Key << "Mode" << YAML::Value << static_cast<core::u32>( probe.mMode );
        emitter << YAML::Key << "Refresh" << YAML::Value << static_cast<core::u32>( probe.mRefresh );
        emitter << YAML::Key << "TimeSlicing" << YAML::Value << static_cast<core::u32>( probe.mTimeSlicing );
        emitter << YAML::EndMap;
    }

    static auto DeserializeReflectionProbe( const YAML::Node &node ) -> ReflectionProbeComponent {
        ReflectionProbeComponent probe{};

        ReadDecalFloats( node["ProxySize"], 3, &probe.mProxySize.x );
        ReadDecalFloats( node["InfluenceSize"], 3, &probe.mInfluenceSize.x );
        ReadDecalFloats( node["CaptureOffset"], 3, &probe.mCaptureOffset.x );
        probe.mShape = static_cast<ReflectionProbeShape>( node["Shape"].as<core::u32>( 0 ) );
        probe.mProxyRadius = node["ProxyRadius"].as<core::f32>( probe.mProxyRadius );
        probe.mInfluenceRadius = node["InfluenceRadius"].as<core::f32>( probe.mInfluenceRadius );
        probe.mBlendDistance = node["BlendDistance"].as<core::f32>( probe.mBlendDistance );
        probe.mNearPlane = node["NearPlane"].as<core::f32>( probe.mNearPlane );
        probe.mFarPlane = node["FarPlane"].as<core::f32>( probe.mFarPlane );
        probe.mResolution = static_cast<ReflectionProbeResolution>( node["Resolution"].as<core::u32>( static_cast<core::u32>( probe.mResolution ) ) );
        probe.mIntensity = node["Intensity"].as<core::f32>( probe.mIntensity );
        probe.mPriority = node["Priority"].as<core::i32>( probe.mPriority );
        probe.mBoxProjection = node["BoxProjection"].as<bool>( probe.mBoxProjection );
        probe.mMode = static_cast<ReflectionProbeMode>( node["Mode"].as<core::u32>( 0 ) );
        probe.mRefresh = static_cast<ReflectionProbeRefresh>( node["Refresh"].as<core::u32>( 0 ) );
        probe.mTimeSlicing = static_cast<ReflectionProbeTimeSlicing>( node["TimeSlicing"].as<core::u32>( 0 ) );
        probe.Sanitize();
        return probe;
    }

    static auto SerializeComponent( const ProbeVolumeComponent &volume, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Size" << YAML::Value;
        EmitFloats( emitter, { volume.mSize.x, volume.mSize.y, volume.mSize.z } );
        emitter << YAML::Key << "Spacing" << YAML::Value << volume.mSpacing;
        emitter << YAML::Key << "Levels" << YAML::Value << volume.mLevels;
        emitter << YAML::Key << "BlendDistance" << YAML::Value << volume.mBlendDistance;
        emitter << YAML::EndMap;
    }

    static auto DeserializeProbeVolume( const YAML::Node &node ) -> ProbeVolumeComponent {
        ProbeVolumeComponent volume{};
        ReadDecalFloats( node["Size"], 3, &volume.mSize.x );
        volume.mSpacing = node["Spacing"].as<core::f32>( volume.mSpacing );
        volume.mLevels = node["Levels"].as<core::u32>( volume.mLevels );
        volume.mBlendDistance = node["BlendDistance"].as<core::f32>( volume.mBlendDistance );
        volume.Sanitize();
        return volume;
    }

    static auto SerializeComponent( const SmokeComponent &smoke, YAML::Emitter &emitter ) -> void {
        const auto emitVector{ [&emitter]( const char *key, const core::float3 &value ) {
            emitter << YAML::Key << key << YAML::Value;
            EmitFloats( emitter, { value.x, value.y, value.z } );
        } };

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Mode" << YAML::Value << static_cast<core::u32>( smoke.mMode );
        emitVector( "Color", smoke.mLook.mColor );
        emitter << YAML::Key << "Density" << YAML::Value << smoke.mLook.mDensity;
        emitter << YAML::Key << "Anisotropy" << YAML::Value << smoke.mLook.mAnisotropy;
        emitter << YAML::Key << "Fire" << YAML::Value << smoke.mLook.mFire;
        emitter << YAML::Key << "CastsShadows" << YAML::Value << smoke.mLook.mCastsShadows;
        emitter << YAML::Key << "ReceivesShadows" << YAML::Value << smoke.mLook.mReceivesShadows;
        emitVector( "Size", smoke.mSize );
        emitter << YAML::Key << "VoxelSize" << YAML::Value << smoke.mVoxelSize;
        emitter << YAML::Key << "Lift" << YAML::Value << smoke.mMotion.mLift;
        emitter << YAML::Key << "Swirl" << YAML::Value << smoke.mMotion.mSwirl;
        emitter << YAML::Key << "Turbulence" << YAML::Value << smoke.mMotion.mTurbulence;
        emitter << YAML::Key << "Wind" << YAML::Value << smoke.mMotion.mWind;
        emitter << YAML::Key << "Cooling" << YAML::Value << smoke.mMotion.mCooling;
        emitter << YAML::Key << "Fading" << YAML::Value << smoke.mMotion.mFading;
        emitter << YAML::Key << "Iterations" << YAML::Value << smoke.mMotion.mIterations;
        emitter << YAML::Key << "Sources" << YAML::Value << YAML::BeginSeq;

        for ( const auto &source: smoke.mSources ) {
            emitter << YAML::BeginMap;
            emitVector( "Position", source.mPosition );
            emitter << YAML::Key << "Radius" << YAML::Value << source.mRadius;
            emitVector( "Velocity", source.mVelocity );
            emitter << YAML::Key << "Spread" << YAML::Value << source.mSpread;
            emitter << YAML::Key << "Density" << YAML::Value << source.mDensity;
            emitter << YAML::Key << "Heat" << YAML::Value << source.mHeat;
            emitter << YAML::Key << "Unevenness" << YAML::Value << source.mUnevenness;
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "ClipPath" << YAML::Value << smoke.mClip.GetC_Str();
        emitter << YAML::Key << "Speed" << YAML::Value << smoke.mSpeed;
        emitter << YAML::Key << "Loops" << YAML::Value << smoke.mIsLooping;
        emitter << YAML::EndMap;
    }

    static auto DeserializeSmoke( const YAML::Node &node ) -> SmokeComponent {
        const auto read{ []( const YAML::Node &from, const char *key, auto &value ) {
            if ( from[key] ) {
                value = from[key].as<std::remove_cvref_t<decltype( value )>>();
            }
        } };

        SmokeComponent smoke{};
        smoke.mMode = node["Mode"].as<core::u32>( 0 ) == static_cast<core::u32>( SmokeMode::eClip ) ? SmokeMode::eClip : SmokeMode::eSimulated;
        ReadDecalFloats( node["Color"], 3, &smoke.mLook.mColor.x );
        read( node, "Density", smoke.mLook.mDensity );
        read( node, "Anisotropy", smoke.mLook.mAnisotropy );
        read( node, "Fire", smoke.mLook.mFire );
        read( node, "CastsShadows", smoke.mLook.mCastsShadows );
        read( node, "ReceivesShadows", smoke.mLook.mReceivesShadows );
        ReadDecalFloats( node["Size"], 3, &smoke.mSize.x );
        read( node, "VoxelSize", smoke.mVoxelSize );
        read( node, "Lift", smoke.mMotion.mLift );
        read( node, "Swirl", smoke.mMotion.mSwirl );
        read( node, "Turbulence", smoke.mMotion.mTurbulence );
        read( node, "Wind", smoke.mMotion.mWind );
        read( node, "Cooling", smoke.mMotion.mCooling );
        read( node, "Fading", smoke.mMotion.mFading );
        read( node, "Iterations", smoke.mMotion.mIterations );

        if ( const auto sources{ node["Sources"] }; sources && sources.IsSequence() ) {
            smoke.mSources.clear();

            for ( const auto &entry: sources ) {
                auto &source{ smoke.mSources.push_back() };
                ReadDecalFloats( entry["Position"], 3, &source.mPosition.x );
                read( entry, "Radius", source.mRadius );
                ReadDecalFloats( entry["Velocity"], 3, &source.mVelocity.x );
                read( entry, "Spread", source.mSpread );
                read( entry, "Density", source.mDensity );
                read( entry, "Heat", source.mHeat );
                read( entry, "Unevenness", source.mUnevenness );
            }
        }

        smoke.mClip = filesystem::Path{ node["ClipPath"].as<std::string>( "" ).c_str() };
        read( node, "Speed", smoke.mSpeed );
        read( node, "Loops", smoke.mIsLooping );
        smoke.Sanitize();
        return smoke;
    }

    static auto SerializeComponent( const WeatherComponent &weather, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "IsEverywhere" << YAML::Value << weather.mIsEverywhere;
        emitter << YAML::Key << "Size" << YAML::Value;
        EmitFloats( emitter, { weather.mSize.x, weather.mSize.y, weather.mSize.z } );
        emitter << YAML::Key << "BlendDistance" << YAML::Value << weather.mBlendDistance;
        emitter << YAML::Key << "Priority" << YAML::Value << weather.mPriority;
        emitter << YAML::Key << "Precipitation" << YAML::Value << weather.mState.mPrecipitation;
        emitter << YAML::Key << "Temperature" << YAML::Value << weather.mState.mTemperature;
        emitter << YAML::Key << "Visibility" << YAML::Value << weather.mState.mVisibility;
        emitter << YAML::Key << "LightningPerMinute" << YAML::Value << weather.mState.mLightningPerMinute;
        emitter << YAML::Key << "CloudCoverage" << YAML::Value << weather.mState.mCloudCoverage;
        emitter << YAML::Key << "FogColor" << YAML::Value;
        EmitFloats( emitter, { weather.mState.mFogColor.x, weather.mState.mFogColor.y, weather.mState.mFogColor.z } );
        emitter << YAML::Key << "Wetness" << YAML::Value << weather.mGround.mWetness;
        emitter << YAML::Key << "Puddles" << YAML::Value << weather.mGround.mPuddles;
        emitter << YAML::Key << "SnowDepth" << YAML::Value << weather.mGround.mSnowDepth;
        emitter << YAML::Key << "ChangesGround" << YAML::Value << weather.mChangesGround;
        emitter << YAML::Key << "GroundSpeed" << YAML::Value << weather.mGroundSpeed;
        emitter << YAML::Key << "DryingMinutes" << YAML::Value << weather.mDryingMinutes;
        emitter << YAML::EndMap;
    }

    static auto DeserializeWeather( const YAML::Node &node ) -> WeatherComponent {
        WeatherComponent weather{};
        const auto read{ [&node]( const char *key, auto &value ) {
            if ( node[key] ) {
                value = node[key].as<std::remove_cvref_t<decltype( value )>>();
            }
        } };

        read( "IsEverywhere", weather.mIsEverywhere );
        ReadDecalFloats( node["Size"], 3, &weather.mSize.x );
        read( "BlendDistance", weather.mBlendDistance );
        read( "Priority", weather.mPriority );
        read( "Precipitation", weather.mState.mPrecipitation );
        read( "Temperature", weather.mState.mTemperature );
        read( "Visibility", weather.mState.mVisibility );
        read( "LightningPerMinute", weather.mState.mLightningPerMinute );
        read( "CloudCoverage", weather.mState.mCloudCoverage );
        ReadDecalFloats( node["FogColor"], 3, &weather.mState.mFogColor.x );
        read( "Wetness", weather.mGround.mWetness );
        read( "Puddles", weather.mGround.mPuddles );
        read( "SnowDepth", weather.mGround.mSnowDepth );
        read( "ChangesGround", weather.mChangesGround );
        read( "GroundSpeed", weather.mGroundSpeed );
        read( "DryingMinutes", weather.mDryingMinutes );
        weather.Sanitize();
        weather.mLiveGround = weather.mGround;
        return weather;
    }

    static auto SerializeComponent( const OutlineComponent &outline, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Enabled" << YAML::Value << outline.mEnabled;
        emitter << YAML::Key << "Color" << YAML::Value << outline.mColor;
        emitter << YAML::Key << "Width" << YAML::Value << outline.mWidth;
        emitter << YAML::Key << "BehindObjects" << YAML::Value << outline.mBehindObjects;
        emitter << YAML::Key << "Group" << YAML::Value << outline.mGroup;
        emitter << YAML::EndMap;
    }

    static auto DeserializeOutline( const YAML::Node &node ) -> OutlineComponent {
        OutlineComponent outline{};
        outline.mEnabled = node["Enabled"].as<bool>( outline.mEnabled );
        outline.mColor = node["Color"].as<core::float4>( outline.mColor );
        outline.mWidth = node["Width"].as<core::f32>( outline.mWidth );
        outline.mBehindObjects = node["BehindObjects"].as<core::f32>( outline.mBehindObjects );
        outline.mGroup = node["Group"].as<core::u32>( outline.mGroup );
        outline.Sanitize();
        return outline;
    }

    static auto SerializeComponent( const particles::ParticleSimulatorComponent &component, YAML::Emitter &emitter ) -> void {
        // Simulation is per entity, while a reusable effect remains backend neutral.
        emitter << YAML::BeginMap << YAML::Key << "SimulationMode" << YAML::Value
                << static_cast<core::u32>( component.GetSimulationMode() )
                << YAML::Key << "Effect" << YAML::Value;
        if ( const auto &effect{ component.GetEffect() } ) {
            effect->Serialize( emitter );
        }
        else {
            emitter << YAML::BeginMap << YAML::Key << "Version" << YAML::Value << 2
                    << YAML::Key << "Emitters" << YAML::Value << YAML::BeginSeq << YAML::EndSeq << YAML::EndMap;
        }

        if ( const auto source{ component.GetMeshSource() }; source != 0 ) {
            emitter << YAML::Key << "MeshSource" << YAML::Value << source;
        }

        // The actor's own values for the effect's user parameters, by name.
        if ( const auto overrides{ component.GetOverrides() }; !overrides.empty() ) {
            emitter << YAML::Key << "Parameters" << YAML::Value << YAML::BeginMap;

            for ( const auto &entry: overrides ) {
                const auto &value{ entry.mValue };
                emitter << YAML::Key << entry.mName.c_str() << YAML::Value << YAML::Flow << YAML::BeginSeq << value.x << value.y << value.z << value.w << YAML::EndSeq;
            }

            emitter << YAML::EndMap;
        }

        emitter << YAML::EndMap;
    }

    static auto ReadMesh( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &mesh{ reader.mNode };
        const auto path{ mesh["ModelPath"].as<std::string>() };
        const auto index{ mesh["MeshIndex"].as<int>() };

        if ( path.empty() ) {
            return {};
        }

        const auto model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{ path.c_str() } ).Get() };

        if ( model.IsEmpty() || index < 0 || static_cast<core::usize>( index ) >= model->GetMeshNodeCount() ) {
            MKT_THROW_RUNTIME_ERROR( "Scene mesh could not be loaded." );
        }

        const auto layers{ mesh["DecalLayers"].as<core::u32>( MeshComponent::kDecalLayersAutomatic ) };
        // DecalMesh: true was the blended mesh decal before the modes.
        const auto legacyMode{ mesh["DecalMesh"].as<bool>( false ) ? MeshComponent::DecalMeshMode::eBlended : MeshComponent::DecalMeshMode::eNone };
        const auto mode{ glm::min( mesh["DecalMeshMode"].as<core::u32>( static_cast<core::u32>( legacyMode ) ), static_cast<core::u32>( MeshComponent::DecalMeshMode::eBuffer ) ) };
        const auto channels{ mesh["DecalMeshChannels"].as<core::u32>( kDecalChannelAll ) };

        return [model, index, layers, mode, channels]( ComponentTarget &target ) {
            target.mWorld.GetActorCreation().AttachMesh( target.mActor, model, index );
            auto &component{ target.mActor.GetComponent<MeshComponent>() };
            component.SetDecalLayers( layers );
            component.SetDecalMeshMode( static_cast<MeshComponent::DecalMeshMode>( mode ) );
            component.SetDecalMeshChannels( channels );
        };
    }

    // Surface materials are written once, in the document's table, so actors that share one still do
    // after loading.
    static auto WriteMaterial( ComponentWriter &writer ) -> void {
        const auto source{ writer.mActor.GetComponent<MaterialComponent>().GetMaterial() };
        auto &table{ writer.mMaterials };
        const auto [slot, added]{ table.mIndices.try_emplace( source.GetPtr(), static_cast<core::u32>( table.mIndices.size() ) ) };

        if ( added ) {
            YAML::Node reference{};
            reference["MaterialPath"] = writer.mMaterialFiles.Save( source ).GetC_Str();
            table.mReferences.push_back( reference );
        }

        writer.mOutput << YAML::BeginMap;
        writer.mOutput << YAML::Key << "Reference" << YAML::Value << slot->second;
        writer.mOutput << YAML::EndMap;
    }

    static auto ReadMaterial( const ComponentReader &reader ) -> ComponentInstaller {
        material::MaterialHandle material{};

        if ( reader.mVersion >= 2 ) {
            const auto reference{ reader.mNode["Reference"].as<core::u32>() };

            if ( reference >= reader.mMaterials.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Scene references a missing material." );
            }

            material = reader.mMaterials[reference];
        }
        else if ( reader.mNode.size() ) {
            // Legacy inline materials are independent: matching values alone do not establish
            // shared authoring intent.
            material = reader.mMaterialFiles.ImportLegacy( reader.mNode, "SurfaceMaterial" );
        }

        if ( !material ) {
            return {};
        }

        return [material]( ComponentTarget &target ) {
            target.mActor.AddComponent<MaterialComponent>( material );
        };
    }

    static auto ReadSkyLight( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &properties{ reader.mNode };
        auto &materialFiles{ reader.mMaterialFiles };
        SkyLightComponent sky{};
        sky.SetEnabled( properties["Enabled"].as<bool>( true ) );
        const auto source{ properties["Source"].as<core::u32>( 0 ) };
        if ( source > core::as<core::u32>( SkyLightSource::eEnvironmentMap ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid skylight source." );
        }
        sky.SetSource( core::as<SkyLightSource>( source ) );
        sky.SetIntensity( properties["Intensity"].as<float>( 1.0f ) );
        sky.SetOcclusionEnabled( properties["OcclusionEnabled"].as<bool>( true ) );
        sky.SetOcclusionDistance( properties["OcclusionDistance"].as<float>( 50.0f ) );
        sky.SetOcclusionSamplesPerFrame( properties["OcclusionSamplesPerFrame"].as<core::u32>( 2 ) );
        if ( properties["MaterialPath"] ) {
            sky.SetEnvironmentMaterial( materialFiles.Load( properties ) );
        }

        return InstallComponent( sky );
    }

    static auto ReadSkybox( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &skybox{ reader.mNode };
        material::MaterialHandle material{};

        if ( skybox.size() == 0 ) {
            return {};
        }

        if ( reader.mVersion >= 3 ) {
            material = reader.mMaterialFiles.Load( skybox );
        }
        else {
            auto properties{ YAML::Clone( skybox ) };
            properties["SkyboxType"] = skybox["Type"].as<core::i32>( 1 );
            material = reader.mMaterialFiles.ImportLegacy( properties, "SkyboxMaterial" );
        }

        if ( !dynamic_cast<material::SkyboxMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Skybox component requires a skybox material." );
        }

        return [material]( ComponentTarget &target ) {
            target.mActor.AddComponent<SkyboxMaterialComponent>().SetMaterial( material );
        };
    }

    // A new skybox component gets a default material, so the source's is set after it.
    static auto CopySkybox( ComponentCopy &copy ) -> void {
        if ( copy.mSource.HasComponent<SkyboxMaterialComponent>() ) {
            copy.mResult.AddComponent<SkyboxMaterialComponent>().SetMaterial( copy.mSource.GetComponent<SkyboxMaterialComponent>().GetMaterial() );
        }
    }

    static auto ReadPostProcessMaterial( const ComponentReader &reader ) -> ComponentInstaller {
        auto material{ reader.mMaterialFiles.Load( reader.mNode ) };

        if ( !dynamic_cast<material::PostProcessMaterial *>( material.GetPtr() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Post-process component requires a post-process material." );
        }

        return [material, camera = reader.mNode["CameraEntityID"].as<core::u64>( 0 )]( ComponentTarget &target ) {
            target.mActor.AddComponent<PostProcessMaterialComponent>( material ).SetCameraEntityID( camera );
        };
    }

    // A removed preset camera disables grain rather than invalidating the scene.
    static auto ReconnectPostProcessMaterial( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<PostProcessMaterialComponent>() ) {
            auto &component{ references.mActor.GetComponent<PostProcessMaterialComponent>() };
            component.SetCameraEntityID( references.mFind( component.GetCameraEntityID() ) );
        }
    }

    static auto ReadPostProcessVolume( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &volume{ reader.mNode };
        material::MaterialHandle material{};

        if ( volume["MaterialPath"] ) {
            material = reader.mMaterialFiles.Load( volume );

            if ( !dynamic_cast<material::PostProcessMaterial *>( material.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Post-process volumes require a post-process material." );
            }
        }

        return [material, settings = DeserializePostProcessVolume( volume ), source = volume["SceneMaterialEntityID"].as<core::u64>( 0 )]( ComponentTarget &target ) {
            auto &component{ target.mActor.AddComponent<PostProcessVolumeComponent>( material ) };
            component.SetSettings( settings );
            component.SetSceneMaterialEntityID( source );
        };
    }

    // A missing reference stays inert; zero explicitly means the owned material.
    static auto ReconnectPostProcessVolume( ActorReferences &references ) -> void {
        if ( !references.mActor.HasComponent<PostProcessVolumeComponent>() ) {
            return;
        }

        auto &volume{ references.mActor.GetComponent<PostProcessVolumeComponent>() };

        if ( const auto source{ volume.GetSceneMaterialEntityID() } ) {
            const auto found{ references.mFind( source ) };
            volume.SetSceneMaterialEntityID( found ? found : eastl::numeric_limits<core::u64>::max() );
        }
    }

    // The light the scene was made with: while the sequencer previews keys, not its current frame's.
    static auto GetAuthoredLight( const Actor &actor ) -> LightComponent {
        auto light{ actor.GetComponent<LightComponent>() };

        if ( actor.HasComponent<KeyframeAnimationComponent>() ) {
            if ( const auto &animation{ actor.GetComponent<KeyframeAnimationComponent>() }; animation.IsPreviewing() ) {
                animation.RestoreLightProperties( light );
            }
        }

        return light;
    }

    static auto CopyLight( ComponentCopy &copy ) -> void {
        if ( copy.mSource.HasComponent<LightComponent>() ) {
            copy.mResult.AddComponent<LightComponent>( GetAuthoredLight( copy.mSource ) );
        }
    }

    // The mesh whose material an area light emits.
    static auto ReconnectLight( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<LightComponent>() ) {
            auto &area{ references.mActor.GetComponent<LightComponent>().Get<renderer::AreaLight>() };
            area.SetEmissionSourceEntityID( references.mFind( area.GetEmissionSourceEntityID() ) );
        }
    }

    static auto ReadParticles( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        const auto effect{ particles::ParticleEffect::Deserialize( node["Effect"] ) };

        if ( !effect ) {
            return {};
        }

        eastl::vector<particles::ParticleParameterOverride> parameters{};

        if ( const auto entries{ node["Parameters"] }; entries && entries.IsMap() ) {
            for ( const auto &entry: entries ) {
                const auto &value{ entry.second };

                if ( value.IsSequence() && value.size() == 4 ) {
                    parameters.push_back( { .mName = entry.first.as<std::string>().c_str(),
                        .mValue = { value[0].as<float>(), value[1].as<float>(), value[2].as<float>(), value[3].as<float>() } } );
                }
            }
        }

        const auto gpu{ static_cast<core::u32>( particles::ParticleSimulationMode::eGpu ) };
        const auto mode{ node["SimulationMode"].as<core::u32>( 0 ) == gpu ? particles::ParticleSimulationMode::eGpu : particles::ParticleSimulationMode::eCpu };

        return [effect, parameters, mode, source = node["MeshSource"].as<core::u64>( 0 )]( ComponentTarget &target ) {
            auto &simulator{ target.mActor.AddComponent<particles::ParticleSimulatorComponent>() };
            simulator.SetSimulationMode( mode );
            simulator.SetOverrides( parameters );
            simulator.SetMeshSource( source );
            simulator.SetEffect( effect );
        };
    }

    static auto ReadGroom( const ComponentReader &reader ) -> ComponentInstaller {
        return [node = reader.mNode]( ComponentTarget &target ) {
            target.mActor.AddComponent<GroomComponent>().Deserialize( node );
        };
    }

    auto AddRenderingSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "MeshComponent",
            .mStage = ComponentStage::eMesh,
            .mHas = &HasComponentToWrite<MeshComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<MeshComponent>(), writer.mOutput );
            },
            .mRead = &ReadMesh,
            .mCopy = &CopyComponent<MeshComponent>,
        } );

        serializers.Add( {
            .mKey = "MaterialComponent",
            .mStage = ComponentStage::eMaterial,
            .mHas = []( const World &, const Actor &actor ) {
                return actor.HasComponent<MaterialComponent>() &&
                       dynamic_cast<const material::SurfaceMaterial *>( actor.GetComponent<MaterialComponent>().GetMaterial().GetPtr() );
            },
            .mWrite = &WriteMaterial,
            .mRead = &ReadMaterial,
            .mCopy = &CopyComponent<MaterialComponent>,
        } );

        serializers.Add( {
            .mKey = "GroomComponent",
            .mHas = &HasComponentToWrite<GroomComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                writer.mActor.GetComponent<GroomComponent>().Serialize( writer.mOutput );
            },
            .mRead = &ReadGroom,
            .mCopy = &CopyComponent<GroomComponent>,
        } );

        serializers.Add( {
            .mKey = "SkyLightComponent",
            .mHas = &HasComponentToWrite<SkyLightComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SkyLightComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadSkyLight,
            .mCopy = &CopyComponent<SkyLightComponent>,
        } );

        serializers.Add( {
            .mKey = "SkyboxMaterialComponent",
            .mHas = &HasComponentToWrite<SkyboxMaterialComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SkyboxMaterialComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadSkybox,
            .mCopy = &CopySkybox,
        } );

        serializers.Add( {
            .mKey = "PostProcessMaterialComponent",
            .mHas = &HasComponentToWrite<PostProcessMaterialComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<PostProcessMaterialComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadPostProcessMaterial,
            .mCopy = &CopyComponent<PostProcessMaterialComponent>,
            .mReconnect = &ReconnectPostProcessMaterial,
        } );

        serializers.Add( {
            .mKey = "PostProcessVolumeComponent",
            .mHas = &HasComponentToWrite<PostProcessVolumeComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<PostProcessVolumeComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadPostProcessVolume,
            .mCopy = &CopyComponent<PostProcessVolumeComponent>,
            .mReconnect = &ReconnectPostProcessVolume,
        } );

        serializers.Add( {
            .mKey = "LightComponent",
            .mHas = &HasComponentToWrite<LightComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( GetAuthoredLight( writer.mActor ), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeLight( reader.mNode ) );
            },
            .mCopy = &CopyLight,
            .mReconnect = &ReconnectLight,
        } );

        serializers.Add( {
            .mKey = "DecalComponent",
            .mHas = &HasComponentToWrite<DecalComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<DecalComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeDecal( reader.mNode ) );
            },
            .mCopy = &CopyComponent<DecalComponent>,
        } );

        serializers.Add( {
            .mKey = "ReflectionProbeComponent",
            .mHas = &HasComponentToWrite<ReflectionProbeComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<ReflectionProbeComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeReflectionProbe( reader.mNode ) );
            },
            .mCopy = &CopyComponent<ReflectionProbeComponent>,
        } );

        serializers.Add( {
            .mKey = "ProbeVolumeComponent",
            .mHas = &HasComponentToWrite<ProbeVolumeComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<ProbeVolumeComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeProbeVolume( reader.mNode ) );
            },
            .mCopy = &CopyComponent<ProbeVolumeComponent>,
        } );

        serializers.Add( {
            .mKey = "SmokeComponent",
            .mHas = &HasComponentToWrite<SmokeComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SmokeComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeSmoke( reader.mNode ) );
            },
            .mCopy = &CopyComponent<SmokeComponent>,
        } );

        serializers.Add( {
            .mKey = "WeatherComponent",
            .mHas = &HasComponentToWrite<WeatherComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<WeatherComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeWeather( reader.mNode ) );
            },
            .mCopy = &CopyComponent<WeatherComponent>,
        } );

        serializers.Add( {
            .mKey = "OutlineComponent",
            .mHas = &HasComponentToWrite<OutlineComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<OutlineComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeOutline( reader.mNode ) );
            },
            .mCopy = &CopyComponent<OutlineComponent>,
        } );

        // A copy shares the effect but starts with no live particles.
        serializers.Add( {
            .mKey = "ParticleSimulatorComponent",
            .mHas = &HasComponentToWrite<particles::ParticleSimulatorComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<particles::ParticleSimulatorComponent>(), writer.mOutput );
            },
            .mRead = &ReadParticles,
            .mCopy = &CopyComponent<particles::ParticleSimulatorComponent>,
        } );
    }
}// namespace mikoto::scene
