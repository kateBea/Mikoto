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
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <type_traits>

#include <EASTL/algorithm.h>
#include <EASTL/chrono.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/memory.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/type_traits.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>

#include <entt/entt.hpp>

#include <glm/glm.hpp>
#include <glm/gtx/compatibility.hpp>

#include <nlohmann/json.hpp>

#include <yaml-cpp/yaml.h>

#include <Animation/AnimationController.hh>
#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>
#include <Animation/KeyframeClip.hh>
#include <Animation/Utility.hh>

#include <Assets/AssetRegistryService.hh>

#include <Audio/AudioService.hh>
#include <Audio/AudioSettings.hh>
#include <Audio/Utility.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/Utility.hh>

#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/Shape.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>
#include <Renderer/Gui/Canvas.hh>
#include <Particles/ParticleEmitter.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/Component.hh>
#include <Scene/Actor.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/World.hh>
#include <Scene/Utility.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Script.hh>

#include <Text/Utility.hh>

namespace YAML {
    using namespace mikoto::core;

    template<>
    struct convert<mikoto::core::float3> {
        static auto encode( const mikoto::core::float3 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::float3 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != mikoto::core::float3::length() ) {
                return false;
            }

            rhs.x = node[0].as<mikoto::core::float3::type::value_type>();
            rhs.y = node[1].as<mikoto::core::float3::type::value_type>();
            rhs.z = node[2].as<mikoto::core::float3::type::value_type>();

            return true;
        }
    };

    // Large-world positions: three doubles. Also reads positions written as floats.
    template<>
    struct convert<mikoto::core::double3> {
        static auto encode( const mikoto::core::double3 &rhs ) -> Node {
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::double3 &rhs ) -> bool {
            if ( !node.IsSequence() || node.size() != mikoto::core::double3::length() ) {
                return false;
            }

            rhs.x = node[0].as<mikoto::core::f64>();
            rhs.y = node[1].as<mikoto::core::f64>();
            rhs.z = node[2].as<mikoto::core::f64>();

            return true;
        }
    };

    template<>
    struct convert<mikoto::core::float4> {
        static auto encode( const mikoto::core::float4 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            node.push_back( rhs.w );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::float4 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != glm::vec4::length() ) {
                return false;
            }

            rhs.x = node[0].as<mikoto::core::float4::type::value_type>();
            rhs.y = node[1].as<mikoto::core::float4::type::value_type>();
            rhs.z = node[2].as<mikoto::core::float4::type::value_type>();
            rhs.w = node[3].as<mikoto::core::float4::type::value_type>();

            return true;
        }
    };

    template<>
    struct convert<mikoto::core::float4x4> {
        static auto encode( const mikoto::core::float4x4 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs[0] );
            node.push_back( rhs[1] );
            node.push_back( rhs[2] );
            node.push_back( rhs[3] );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::float4x4 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != 4 ) {
                return false;
            }

            rhs[0] = node[0].as<mikoto::core::float4>();
            rhs[1] = node[1].as<mikoto::core::float4>();
            rhs[2] = node[2].as<mikoto::core::float4>();
            rhs[3] = node[3].as<mikoto::core::float4>();

            return true;
        }
    };
}// namespace YAML

namespace mikoto::scene {

    // Version of the actor document format ( scenes, prefabs and streamed cells ).
    static constexpr core::i32 kSceneDocumentVersion{ 5 };

    using namespace mikoto::core;
    using namespace mikoto::animation;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;

    template<typename T>
    static auto WritePhysicsValue( T value ) -> YAML::Node {
        YAML::Node node{};

        if constexpr ( std::is_enum_v<T> ) {
            node = static_cast<int>( value );
        }
        else if constexpr ( std::is_arithmetic_v<T> ) {
            node = value;
        }
        else if constexpr ( std::is_same_v<T, eastl::string> ) {
            node = value.c_str();
        }
        else if constexpr ( requires { value.GetPath(); } ) {
            node = value.GetPath().GetC_Str();
        }
        else if constexpr ( std::is_same_v<T, core::quat> ) {
            node.push_back( value.w );
            node.push_back( value.x );
            node.push_back( value.y );
            node.push_back( value.z );
        }
        else if constexpr ( requires { value.x; value.y; } ) {
            node.push_back( value.x );
            node.push_back( value.y );

            if constexpr ( requires { value.z; } ) {
                node.push_back( value.z );
            }
        }
        else if constexpr ( requires { value.begin(); value.end(); } ) {
            node = YAML::Node{ YAML::NodeType::Sequence };

            for ( const auto &item: value ) {
                node.push_back( WritePhysicsValue( item ) );
            }
        }
        else {
            VisitPhysicsFields( value, [&]( const char *name, auto &field ) {
                node[name] = WritePhysicsValue( field );
                return false;
            } );
        }

        return node;
    }

    template<typename T>
    static auto ReadPhysicsValue( const YAML::Node &node, T &value ) -> void {
        if constexpr ( std::is_enum_v<T> ) {
            value = static_cast<T>( node.as<int>() );
        }
        else if constexpr ( std::is_arithmetic_v<T> ) {
            value = node.as<T>();
        }
        else if constexpr ( std::is_same_v<T, eastl::string> ) {
            value = node.as<std::string>().c_str();
        }
        else if constexpr ( requires { value.GetPath(); } ) {
            value = T{ filesystem::Path{ node.as<std::string>() } };
        }
        else if constexpr ( std::is_same_v<T, core::quat> ) {
            value = { node[0].as<float>(), node[1].as<float>(), node[2].as<float>(), node[3].as<float>() };
        }
        else if constexpr ( requires { value.x; value.y; } ) {
            value.x = node[0].as<float>();
            value.y = node[1].as<float>();

            if constexpr ( requires { value.z; } ) {
                value.z = node[2].as<float>();
            }
        }
        else if constexpr ( requires { value.resize( 0 ); } ) {
            if ( !node.IsSequence() || node.size() > 1000000 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid physics array." );
            }

            value.resize( node.size() );

            for ( size_t i{}; i < value.size(); ++i ) {
                ReadPhysicsValue( node[i], value[i] );
            }
        }
        else if constexpr ( requires { value.begin(); value.end(); } ) {
            if ( !node.IsSequence() || node.size() != value.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid physics axis array." );
            }

            for ( size_t i{}; i < value.size(); ++i ) {
                ReadPhysicsValue( node[i], value[i] );
            }
        }
        else {
            VisitPhysicsFields( value, [&]( const char *name, auto &field ) {
                if ( const auto child{ node[name] } ) {
                    ReadPhysicsValue( child, field );
                    return true;
                }

                return false;
            } );
        }
    }

    static auto SerializePhysicsComponents( const Actor &entity, YAML::Emitter &emitter ) -> void {
        ForEachExtendedPhysicsComponent( [&]<typename T>( const char *name ) {
            if ( entity.HasComponent<T>() ) {
                emitter << YAML::Key << name << YAML::Value << WritePhysicsValue( entity.GetComponent<T>() );
            }
        } );
    }

    static auto DeserializePhysicsComponents( Actor &entity, const YAML::Node &node ) -> void {
        ForEachExtendedPhysicsComponent( [&]<typename T>( const char *name ) {
            if ( const auto child{ node[name] } ) {
                T value{};
                ReadPhysicsValue( child, value );
                entity.AddComponent<T>( eastl::move( value ) );
            }
        } );
    }

    static auto CopyPhysicsComponents( const Actor &source, Actor &destination ) -> void {
        ForEachExtendedPhysicsComponent( [&]<typename T>( const char * ) {
            if ( source.HasComponent<T>() ) {
                auto &copy{ destination.AddComponent<T>( source.GetComponent<T>() ) };

                if constexpr ( std::is_same_v<T, CharacterControllerComponent> ) {
                    copy.ResetInputs();
                }
            }
        } );
    }

    template<typename T>
    static auto RemapValue( T &value, const std::function<core::u64( core::u64 )> &remap ) -> void {
        if constexpr ( requires { value.begin(); value.end(); } && !std::is_same_v<T, eastl::string> ) {
            for ( auto &item: value ) {
                RemapValue( item, remap );
            }
        }
        else if constexpr ( !std::is_arithmetic_v<T> && !std::is_enum_v<T> && !requires { value.x; } && !requires { value.GetPath(); } && !std::is_same_v<T, eastl::string> ) {
            VisitPhysicsFields( value, [&]( const char *name, auto &field ) {
                using Field = std::remove_cvref_t<decltype( field )>;

                if constexpr ( std::is_same_v<Field, core::u64> ) {
                    if ( std::string_view{ name }.ends_with( "EntityID" ) ) {
                        field = remap( field );
                        return true;
                    }
                }
                else if constexpr ( std::is_same_v<Field, eastl::vector<core::u64>> ) {
                    if ( std::string_view{ name } == "ColliderEntities" ) {
                        for ( auto &id: field ) {
                            id = remap( id );
                        }

                        return true;
                    }
                }
                else {
                    RemapValue( field, remap );
                    return true;
                }

                return false;
            } );
        }
    }

    static auto RemapPhysicsEntities( Actor &entity, const std::function<core::u64( core::u64 )> &remap ) -> void {
        ForEachExtendedPhysicsComponent( [&]<typename T>( const char * ) {
            if ( entity.HasComponent<T>() ) {
                RemapValue( entity.GetComponent<T>(), remap );
            }
        } );
    }

    static auto SerializeVehicleDetails( const VehicleComponent &vehicle, YAML::Emitter &emitter ) -> void {
        emitter << YAML::Key << "VehicleType" << YAML::Value << static_cast<int>( vehicle.GetVehicleType() );
        emitter << YAML::Key << "Wheels" << YAML::Value << WritePhysicsValue( vehicle.GetWheelDescriptions() );
    }

    static auto DeserializeVehicleDetails( VehicleComponent &vehicle, const YAML::Node &node ) -> void {
        const int kind{ node["VehicleType"].as<int>( 0 ) };

        if ( kind < 0 || kind > static_cast<int>( VehicleType::eSixDof ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid vehicle type." );
        }

        vehicle.SetVehicleType( static_cast<VehicleType>( kind ) );

        if ( node["Wheels"] ) {
            eastl::vector<VehicleWheelDescription> wheels{};
            ReadPhysicsValue( node["Wheels"], wheels );
            vehicle.SetWheelDescriptions( wheels );
        }
    }


    struct AtmosphereField {
        core::cstr mName{};
        core::f32 renderer::AtmosphereSettings::*mValue{};
    };

    using ActorMaterialIDs = ankerl::unordered_dense::map<const material::SurfaceMaterial *, core::u32>;

    static constexpr eastl::array<AtmosphereField, 13> kAtmosphereFields{ { { "PlanetRadius", &renderer::AtmosphereSettings::mPlanetRadius },
        { "AtmosphereHeight", &renderer::AtmosphereSettings::mAtmosphereHeight },
        { "WorldUnitsPerKilometer", &renderer::AtmosphereSettings::mWorldUnitsPerKilometer },
        { "GroundHeight", &renderer::AtmosphereSettings::mGroundHeight },
        { "RayleighScale", &renderer::AtmosphereSettings::mRayleighScale },
        { "MieScale", &renderer::AtmosphereSettings::mMieScale },
        { "OzoneScale", &renderer::AtmosphereSettings::mOzoneScale },
        { "MieAnisotropy", &renderer::AtmosphereSettings::mMieAnisotropy },
        { "GroundAlbedo", &renderer::AtmosphereSettings::mGroundAlbedo },
        { "SunElevation", &renderer::AtmosphereSettings::mSunElevation },
        { "SunAzimuth", &renderer::AtmosphereSettings::mSunAzimuth },
        { "SunAngularRadius", &renderer::AtmosphereSettings::mSunAngularRadius },
        { "AerialDistance", &renderer::AtmosphereSettings::mAerialDistance } } };

    // The scene's physics choice. Capabilities are stored as their bits; the
    // backend by name, "Automatic" when the service picks one.
    static constexpr const char *kAutomaticPhysicsBackend{ "Automatic" };

    static auto SerializePhysicsSettings( YAML::Emitter &output, const physics::PhysicsSceneSettings &settings ) -> void {
        output << YAML::BeginMap;
        output << YAML::Key << "Dimension" << YAML::Value << ( settings.mDimension == physics::PhysicsDimension::e2D ? "2D" : "3D" );
        output << YAML::Key << "Backend" << YAML::Value << ( settings.mBackend ? physics::GetPhysicsBackendName( *settings.mBackend ) : kAutomaticPhysicsBackend );
        output << YAML::Key << "Required" << YAML::Value << settings.mRequired.mData;
        output << YAML::Key << "Preferred" << YAML::Value << settings.mPreferred.mData;
        output << YAML::Key << "Gravity" << YAML::Value << static_cast<core::i32>( settings.mGravityBody );
        output << YAML::EndMap;
    }

    static auto DeserializePhysicsSettings( const YAML::Node &node ) -> physics::PhysicsSceneSettings {
        physics::PhysicsSceneSettings settings{};

        // Scenes saved before 31i have no physics settings: 3D, automatic, the default capabilities.
        if ( !node || !node.IsMap() ) {
            return settings;
        }

        settings.mDimension = node["Dimension"].as<std::string>( "3D" ) == "2D" ? physics::PhysicsDimension::e2D : physics::PhysicsDimension::e3D;
        const auto backend{ node["Backend"].as<std::string>( kAutomaticPhysicsBackend ) };

        for ( core::usize index{}; index < physics::kPhysicsBackendCount; ++index ) {
            if ( backend == physics::kPhysicsBackendNames[index] ) {
                settings.mBackend = static_cast<physics::PhysicsBackend>( index );
            }
        }

        settings.mRequired = physics::PhysicsCapabilityFlags{ node["Required"].as<core::u64>( settings.mRequired.mData ) };
        settings.mPreferred = physics::PhysicsCapabilityFlags{ node["Preferred"].as<core::u64>( settings.mPreferred.mData ) };

        const auto gravity{ node["Gravity"].as<core::i32>( static_cast<core::i32>( physics::GravityBody::eEarth ) ) };
        const bool known{ gravity >= static_cast<core::i32>( physics::GravityBody::eEarth ) && gravity <= static_cast<core::i32>( physics::GravityBody::eJupiter ) };
        settings.mGravityBody = known ? static_cast<physics::GravityBody>( gravity ) : physics::GravityBody::eEarth;

        return settings;
    }

    // The atmosphere's own sun, in lux, used when no directional light is the sun.
    static constexpr core::cstr kSunIlluminanceKey{ "SunIlluminanceLux" };

    static auto SerializeAtmosphere( YAML::Emitter &output, const renderer::AtmosphereSettings &settings ) -> void {
        output << YAML::BeginMap;

        for ( const auto &field: kAtmosphereFields ) {
            output << YAML::Key << field.mName << YAML::Value << settings.*( field.mValue );
        }

        output << YAML::Key << kSunIlluminanceKey << YAML::Value << settings.mSunIlluminance;

        output << YAML::Key << "UseDirectionalLight" << YAML::Value << settings.mUseDirectionalLight;
        output << YAML::Key << "SunActor" << YAML::Value << settings.mSunActor;
        output << YAML::Key << "AerialPerspective" << YAML::Value << settings.mAerialPerspective;
        output << YAML::EndMap;
    }

    // A scene's GameMode and GameState: written only when the scene names one.
    static auto SerializeGameClass( YAML::Emitter &output, const char *key, const GameClassReference &reference ) -> void {
        if ( reference.IsEmpty() ) {
            return;
        }

        output << YAML::Key << key << YAML::Value << YAML::BeginMap;
        output << YAML::Key << "Language" << YAML::Value << reference.mLanguage.c_str();
        output << YAML::Key << "Source" << YAML::Value << reference.mSource.c_str();
        output << YAML::Key << "Class" << YAML::Value << reference.mClass.c_str();
        output << YAML::EndMap;
    }

    static auto DeserializeGameClass( const YAML::Node &node ) -> GameClassReference {
        if ( !node || !node.IsMap() ) {
            return {};
        }

        return {
            .mLanguage = node["Language"].as<std::string>( "" ).c_str(),
            .mSource = node["Source"].as<std::string>( "" ).c_str(),
            .mClass = node["Class"].as<std::string>( "" ).c_str(),
        };
    }

    static auto DeserializeGameRules( const YAML::Node &document ) -> SceneGameRules {
        return { .mGameMode = DeserializeGameClass( document["GameMode"] ), .mGameState = DeserializeGameClass( document["GameState"] ) };
    }

    static auto DeserializeAtmosphere( const YAML::Node &node ) -> renderer::AtmosphereSettings {
        renderer::AtmosphereSettings settings{};

        if ( !node ) {
            return settings;
        }

        if ( !node.IsMap() ) {
            throw YAML::RepresentationException( node.Mark(), "Atmosphere must be a map." );
        }

        for ( const auto &field: kAtmosphereFields ) {
            if ( const auto value{ node[field.mName] } ) {
                settings.*( field.mValue ) = value.as<core::f32>();
            }
        }

        if ( const auto value{ node[kSunIlluminanceKey] } ) {
            settings.mSunIlluminance = value.as<core::f32>();
        }

        settings.mUseDirectionalLight = node["UseDirectionalLight"].as<bool>( settings.mUseDirectionalLight );
        settings.mSunActor = node["SunActor"].as<core::u32>( settings.mSunActor );
        settings.mAerialPerspective = node["AerialPerspective"].as<bool>( settings.mAerialPerspective );
        settings.Sanitize();

        return settings;
    }


    static auto SerializeAudioSettings( const audio::SourceSettings &value ) -> YAML::Node {
        MKT_BEGIN_PROFILER();
        YAML::Node node;
        node["Volume"] = value.mVolume;
        node["Pan"] = value.mPan;
        constexpr std::array<core::cstr, 5> names{ "Volume", "SpatialBlend", "Spread", "LowPass", "Reverb" };

        for ( size_t i{}; i < value.mCurves.size(); ++i ) {
            const auto &curve{ value.mCurves[i] };
            auto target{ node["DistanceCurves"][names[i]] };
            target["Enabled"] = curve.mEnabled;
            target["Interpolation"] = curve.mInterpolation == audio::CurveInterpolation::eLinear ? "Linear" : "Smooth";

            for ( core::u32 p{}; p < curve.mCount; ++p ) {
                YAML::Node point;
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


    static auto Vector( const core::float3 &value ) -> nlohmann::json {
        MKT_BEGIN_PROFILER();
        return { value.x, value.y, value.z };
    }


    static auto Vector( const nlohmann::json &value ) -> core::float3 {
        MKT_BEGIN_PROFILER();

        if ( !value.is_array() || value.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( "Expected an IK vector." );
        }

        const core::float3 result{ value[0].get<core::f32>(), value[1].get<core::f32>(), value[2].get<core::f32>() };
        return result;
    }


    static auto Scalar( const nlohmann::json &value, core::f32 minimum, core::f32 maximum ) -> core::f32 {
        MKT_BEGIN_PROFILER();
        const core::f32 result{ value.get<core::f32>() };

        if ( result < minimum || result > maximum ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid animator setting." );
        }

        return result;
    }


    static auto DeserializeAudioSettings( const YAML::Node &node ) -> audio::SourceSettings {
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


    static auto CanvasVector( core::float2 value ) -> YAML::Node {
        YAML::Node n;
        n.push_back( value.x );
        n.push_back( value.y );
        return n;
    }


    static auto CanvasScalar( const YAML::Node &n, float fallback = 0 ) -> float {
        float value = n ? n.as<float>() : fallback;
        return value;
    }


    static auto CanvasVector( const YAML::Node &n, core::float2 fallback = {} ) -> core::float2 {
        if ( !n ) {
            return fallback;
        }

        if ( !n.IsSequence() || n.size() != 2 ) {
            MKT_THROW_RUNTIME_ERROR( "Canvas vector must contain two numbers." );
        }

        return { CanvasScalar( n[0] ), CanvasScalar( n[1] ) };
    }


    static auto SerializeCanvas( const renderer::Canvas &canvas ) -> YAML::Node {
        YAML::Node n;
        n["Version"] = 2;
        n["Overlay"] = canvas.IsOverlay();
        n["ReferenceSize"] = CanvasVector( canvas.GetReferenceSize() );
        n["WorldScale"] = canvas.GetWorldScale();
        n["SortOrder"] = canvas.GetSortOrder();
        n["Elements"] = YAML::Node( YAML::NodeType::Sequence );

        for ( const auto &command: canvas.GetCommands() ) {
            YAML::Node c;
            c["Id"] = command.mId;
            c["Parent"] = command.mParentId;
            c["Name"] = command.mName.c_str();
            c["Interactable"] = command.mInteractable;
            c["Type"] = static_cast<int>( command.mType );
            c["Visible"] = command.mVisible;
            c["Enabled"] = command.mEnabled;
            const auto &t = command.mTransform;
            c["Layout"] = static_cast<int>( t.mLayoutMode );
            c["UniformResize"] = t.mUniformResize;
            c["AnchorMin"] = CanvasVector( t.mAnchorMin );
            c["AnchorMax"] = CanvasVector( t.mAnchorMax );
            c["Pivot"] = CanvasVector( t.mPivot );
            c["Position"] = CanvasVector( t.mAnchoredPosition );
            c["Size"] = CanvasVector( t.mSizeDelta );
            c["Scale"] = CanvasVector( t.mScale );
            c["Rotation"] = t.mRotation;
            c["Edges"].push_back( t.mEdges.mLeft );
            c["Edges"].push_back( t.mEdges.mTop );
            c["Edges"].push_back( t.mEdges.mRight );
            c["Edges"].push_back( t.mEdges.mBottom );
            c["Color"].push_back( command.mColor.mR );
            c["Color"].push_back( command.mColor.mG );
            c["Color"].push_back( command.mColor.mB );
            c["Color"].push_back( command.mColor.mA );
            c["Start"] = CanvasVector( command.mStart );
            c["End"] = CanvasVector( command.mEnd );
            c["Text"] = command.mText.c_str();
            c["FontSize"] = command.mFontSize;
            c["OutlineWidth"] = command.mOutlineWidth;

            for ( core::u32 channel{}; channel < 4; ++channel ) {
                c["OutlineColor"].push_back( command.mOutlineColor[channel] );
            }

            c["Thickness"] = command.mThickness;
            c["Rounding"] = command.mRounding;
            c["Value"] = command.mValue;

            if ( command.mType == renderer::CanvasCommandType::eDropdown || command.mType == renderer::CanvasCommandType::eList ) {
                c["Selected"] = command.mSelected;
            }

            if ( !command.GetTextureAsset().GetRef().GetPath().IsEmpty() ) {
                c["TexturePath"] = command.GetTextureAsset().GetRef().GetPath().GetC_Str();
            }

            if ( !command.mFont.IsEmpty() ) {
                c["FontPath"] = command.mFont->GetPath().GetC_Str();
            }

            n["Elements"].push_back( c );
        }

        return n;
    }


    static auto DeserializeCanvas( const YAML::Node &n ) -> renderer::Canvas {
        renderer::Canvas result;
        const auto version{ n["Version"].as<core::u32>( 1 ) };

        if ( version < 1 || version > 2 ) {
            MKT_THROW_RUNTIME_ERROR( "Unsupported Canvas version." );
        }

        result.SetOverlay( n["Overlay"].as<bool>( true ) );
        result.SetReferenceSize( CanvasVector( n["ReferenceSize"], { 1920, 1080 } ) );
        result.SetWorldScale( CanvasScalar( n["WorldScale"], 0.001f ) );
        result.SetSortOrder( n["SortOrder"].as<int>( 0 ) );
        const auto elements = n["Elements"];

        if ( !elements ) {
            return result;
        }

        if ( !elements.IsSequence() || elements.size() > 65536 ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid Canvas element list." );
        }

        for ( const auto &c: elements ) {
            renderer::CanvasCommand command;

            if ( version >= 2 ) {
                command.mId = c["Id"].as<renderer::CanvasElementId>();
                command.mParentId = c["Parent"].as<renderer::CanvasElementId>( 0 );

                if ( !command.mId ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas widget requires a nonzero ID." );
                }
            }

            command.mName = c["Name"].as<std::string>( "" ).c_str();
            const int type = c["Type"].as<int>();
            const int layout = c["Layout"].as<int>( 0 );

            if ( type < 0 || type > static_cast<int>( renderer::CanvasCommandType::eList ) || layout < 0 || layout > 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid Canvas element type or layout." );
            }

            command.mType = static_cast<renderer::CanvasCommandType>( type );
            command.mInteractable = c["Interactable"].as<bool>( version >= 2 || command.mType >= renderer::CanvasCommandType::eButton );
            command.mVisible = c["Visible"].as<bool>( true );
            command.mEnabled = c["Enabled"].as<bool>( true );
            auto &t = command.mTransform;
            t.mLayoutMode = static_cast<renderer::CanvasLayoutMode>( layout );
            t.mUniformResize = c["UniformResize"].as<bool>( false );
            t.mAnchorMin = CanvasVector( c["AnchorMin"] );
            t.mAnchorMax = CanvasVector( c["AnchorMax"] );
            t.mPivot = CanvasVector( c["Pivot"], { 0.5f, 0.5f } );
            t.mAnchoredPosition = CanvasVector( c["Position"] );
            t.mSizeDelta = CanvasVector( c["Size"] );
            t.mScale = CanvasVector( c["Scale"], { 1, 1 } );
            t.mRotation = CanvasScalar( c["Rotation"] );

            if ( const auto edges = c["Edges"] ) {
                if ( !edges.IsSequence() || edges.size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas edges require four numbers." );
                }

                t.mEdges = { CanvasScalar( edges[0] ), CanvasScalar( edges[1] ), CanvasScalar( edges[2] ), CanvasScalar( edges[3] ) };
            }

            if ( const auto color = c["Color"] ) {
                if ( !color.IsSequence() || color.size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas color requires four numbers." );
                }

                command.mColor = { CanvasScalar( color[0] ), CanvasScalar( color[1] ), CanvasScalar( color[2] ), CanvasScalar( color[3] ) };
            }

            command.mStart = CanvasVector( c["Start"] );
            command.mEnd = CanvasVector( c["End"] );
            // Legacy lines stored endpoints in canvas coordinates. New widgets
            // store them locally so parenting does not apply translation twice.
            if ( version == 1 && command.mType == renderer::CanvasCommandType::eLine ) {
                const auto origin{ t.Resolve( result.GetReferenceSize() ).mPosition };
                command.mStart -= origin;
                command.mEnd -= origin;
            }

            command.mText = c["Text"].as<std::string>( "" ).c_str();
            command.mFontSize = glm::clamp( CanvasScalar( c["FontSize"], 24 ), 1.0f, 2048.0f );

            // Older canvases retain a disabled outline; width is in target pixels.
            command.mOutlineWidth = glm::clamp( CanvasScalar( c["OutlineWidth"] ), 0.0f, 8.0f );

            if ( const auto outline = c["OutlineColor"] ) {
                if ( !outline.IsSequence() || outline.size() != 4 ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas outline color requires four numbers." );
                }

                for ( core::u32 channel{}; channel < 4; ++channel ) {
                    command.mOutlineColor[channel] = glm::clamp( CanvasScalar( outline[channel] ), 0.0f, 1.0f );
                }
            }

            command.mThickness = glm::max( 0.0f, CanvasScalar( c["Thickness"] ) );
            command.mRounding = glm::max( 0.0f, CanvasScalar( c["Rounding"] ) );
            command.mValue = glm::clamp( CanvasScalar( c["Value"] ), 0.0f, 1.0f );
            command.mSelected = glm::max( 0, c["Selected"].as<int>( 0 ) );
            const auto texture = c["TexturePath"].as<std::string>( "" );
            const auto font = c["FontPath"].as<std::string>( "" );

            if ( !texture.empty() ) {
                command.SetTexture( asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( filesystem::Path{ texture.c_str() }, rhi::TextureDimension::eTexture2D ) );
            }

            if ( !font.empty() ) {
                command.mFont = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ font.c_str() } ).GetResource();
            }

            result.GetEditableCommands().push_back( command );
        }
        // Reject ambiguous IDs, missing parents and cycles at the load boundary.
        // Transient hover/focus/capture state deliberately never enters YAML.
        if ( !result.IsHierarchyValid() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid Canvas widget hierarchy." );
        }

        return result;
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

    static auto PhysicsVector( const core::float3 &value ) -> YAML::Node {
        MKT_BEGIN_PROFILER();
        YAML::Node result;
        result.push_back( value.x );
        result.push_back( value.y );
        result.push_back( value.z );
        return result;
    }


    static auto ReadPhysicsVector( const YAML::Node &node ) -> core::float3 {
        MKT_BEGIN_PROFILER();

        if ( !node.IsSequence() || node.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( "Expected a three-component physics vector." );
        }

        core::float3 result{ node[0].as<float>(), node[1].as<float>(), node[2].as<float>() };
        return result;
    }


    static auto ReadPhysicsScalar( const YAML::Node &node, float minimum, float maximum ) -> float {
        MKT_BEGIN_PROFILER();
        const float value = node.as<float>();

        if ( value < minimum || value > maximum ) {
            MKT_THROW_RUNTIME_ERROR( "Physics scalar is out of range." );
        }

        return value;
    }


    static auto SerializeRigidBody( const RigidBodyComponent &rb ) -> YAML::Node {
        MKT_BEGIN_PROFILER();
        YAML::Node node{};
        node["BodyType"] = static_cast<int>( rb.GetBodyType() );
        node["Mass"] = rb.GetMass();
        node["Friction"] = rb.GetFriction();
        node["Restitution"] = rb.GetRestitution();
        node["UseGravity"] = rb.UseGravity();
        node["FreezeRotation"] = rb.IsRotationFrozen();
        node["LinearVelocity"] = PhysicsVector( rb.GetLinearVelocity() );
        node["AngularVelocity"] = PhysicsVector( rb.GetAngularVelocity() );
        return node;
    }


    static auto DeserializeRigidBody( const YAML::Node &node ) -> RigidBodyComponent {
        MKT_BEGIN_PROFILER();
        RigidBodyComponent rb{};

        if ( node["BodyType"] ) {
            const int type = node["BodyType"].as<int>();

            if ( type < 0 || type > 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid rigid body type." );
            }

            rb.SetBodyType( static_cast<RigidBodyComponent::BodyType>( type ) );
        }

        if ( node["Mass"] ) {
            rb.SetMass( ReadPhysicsScalar( node["Mass"], 1, RigidBodyComponent::GetMaxBodyMass() ) );
        }

        if ( node["Friction"] ) {
            rb.SetFriction( ReadPhysicsScalar( node["Friction"], 0, 1 ) );
        }

        if ( node["Restitution"] ) {
            rb.SetRestitution( ReadPhysicsScalar( node["Restitution"], 0, 1 ) );
        }

        if ( node["UseGravity"] ) {
            rb.SetUseGravity( node["UseGravity"].as<bool>() );
        }

        rb.SetFreezeRotation( node["FreezeRotation"].as<bool>( false ) );

        if ( node["LinearVelocity"] ) {
            rb.SetLinearVelocity( ReadPhysicsVector( node["LinearVelocity"] ) );
        }

        if ( node["AngularVelocity"] ) {
            rb.SetAngularVelocity( ReadPhysicsVector( node["AngularVelocity"] ) );
        }

        return rb;
    }

    template<typename Collider>
    static YAML::Node SerializeCollider( const Collider &collider ) {
        MKT_BEGIN_PROFILER();
        YAML::Node node;
        node["Offset"] = PhysicsVector( collider.GetOffset() );
        node["Trigger"] = collider.IsTrigger();

        if constexpr ( std::is_same_v<Collider, BoxColliderComponent> ) {
            node["HalfExtents"] = PhysicsVector( collider.GetHalfExtents() );
        }

        if constexpr ( std::is_same_v<Collider, SphereColliderComponent> || std::is_same_v<Collider, CapsuleColliderComponent> ) {
            node["Radius"] = collider.GetRadius();
        }

        if constexpr ( std::is_same_v<Collider, CapsuleColliderComponent> ) {
            node["HalfHeight"] = collider.GetHalfHeight();
        }

        if constexpr ( std::is_same_v<Collider, MeshColliderComponent> ) {
            node["Convex"] = collider.IsConvex();
        }

        return node;
    }

    template<typename Collider>
    static Collider DeserializeCollider( const YAML::Node &node ) {
        MKT_BEGIN_PROFILER();
        Collider collider;

        if ( node["Offset"] ) {
            collider.SetOffset( ReadPhysicsVector( node["Offset"] ) );
        }

        if ( node["Trigger"] ) {
            collider.SetTrigger( node["Trigger"].as<bool>() );
        }

        if constexpr ( std::is_same_v<Collider, BoxColliderComponent> ) {
            if ( node["HalfExtents"] ) {
                const auto extents = ReadPhysicsVector( node["HalfExtents"] );

                if ( glm::any( glm::lessThan( extents, core::float3{ 0.001f } ) ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Box half extents must be at least 0.001." );
                }

                collider.SetHalfExtents( extents );
            }
        }

        if constexpr ( std::is_same_v<Collider, SphereColliderComponent> || std::is_same_v<Collider, CapsuleColliderComponent> ) {
            if ( node["Radius"] ) {
                collider.SetRadius( ReadPhysicsScalar( node["Radius"], 0.001f, FLT_MAX ) );
            }
        }

        if constexpr ( std::is_same_v<Collider, CapsuleColliderComponent> ) {
            if ( node["HalfHeight"] ) {
                collider.SetHalfHeight( ReadPhysicsScalar( node["HalfHeight"], 0, FLT_MAX ) );
            }
        }

        if constexpr ( std::is_same_v<Collider, MeshColliderComponent> ) {
            if ( node["Convex"] ) {
                collider.SetConvex( node["Convex"].as<bool>() );
            }
        }

        return collider;
    }

    // A scene stores file references while retaining material sharing within that scene.
    // New and legacy companion materials are saved in the shared project Materials folder.
    class ActorMaterialFiles {
    public:
        explicit ActorMaterialFiles( const filesystem::Path &sceneFile, bool copyMaterials = false );

        explicit ActorMaterialFiles( eastl::vector<material::MaterialHandle> &materials );

        auto SetRetainedMaterials( const eastl::vector<material::MaterialHandle> *materials ) -> void;

        auto SetSharedMaterialAssets( bool enabled ) -> void;

        auto Save( const material::MaterialHandle &material ) -> filesystem::Path;

        auto Load( const YAML::Node &reference ) -> material::MaterialHandle;

        auto ImportLegacy( const YAML::Node &data, const char *type ) -> material::MaterialHandle;

    private:
        // [Internal usage]
        auto CreatePath() const -> filesystem::Path;

    private:
        eastl::vector<material::MaterialHandle> *mCapturedMaterials{};
        const eastl::vector<material::MaterialHandle> *mRetainedMaterials{};
        filesystem::Path mSceneFile{};
        bool mCopyMaterials{};
        bool mShareMaterialAssets{};
        ankerl::unordered_dense::map<const material::IMaterial *, filesystem::Path> mSaved{};
        ankerl::unordered_dense::map<eastl::string, material::MaterialHandle> mLoaded{};
    };


    ActorMaterialFiles::ActorMaterialFiles( const filesystem::Path &sceneFile, bool copyMaterials )
        : mSceneFile{ sceneFile },
          mCopyMaterials{ copyMaterials } {
    }

    ActorMaterialFiles::ActorMaterialFiles( eastl::vector<material::MaterialHandle> &materials )
        : mCapturedMaterials{ &materials } {
    }

    auto ActorMaterialFiles::SetRetainedMaterials( const eastl::vector<material::MaterialHandle> *materials ) -> void {
        mRetainedMaterials = materials;
    }

    auto ActorMaterialFiles::SetSharedMaterialAssets( bool enabled ) -> void {
        mShareMaterialAssets = enabled;
    }

    auto ActorMaterialFiles::Save( const material::MaterialHandle &material ) -> filesystem::Path {
        if ( const auto found{ mSaved.find( material.GetPtr() ) }; found != mSaved.end() ) {
            return found->second;
        }

        if ( mCapturedMaterials ) {
            const filesystem::Path path{ string::Format( "@material:{}", mCapturedMaterials->size() ) };
            mCapturedMaterials->push_back( material );
            mSaved.emplace( material.GetPtr(), path );
            return path;
        }

        auto source{ mCopyMaterials ? material::CloneMaterial( *material ) : material };
        const auto path{ mCopyMaterials ? CreatePath() : material::GetMaterialSavePath( *source, mSceneFile ) };
        std::filesystem::create_directories( path.GetDirectory().GetPathTyped<std::filesystem::path>() );
        source->Serialize( path );
        mSaved.emplace( material.GetPtr(), path );
        return path;
    }

    auto ActorMaterialFiles::Load( const YAML::Node &reference ) -> material::MaterialHandle {
        const filesystem::Path path{ reference["MaterialPath"].as<std::string>().c_str() };
        const eastl::string_view text{ path.GetC_Str() };

        if ( text.starts_with( "@material:" ) ) {
            const auto index{ std::stoull( std::string{ text.substr( 10 ).data(), text.size() - 10 } ) };

            if ( !mRetainedMaterials || index >= mRetainedMaterials->size() ) {
                MKT_THROW_RUNTIME_ERROR( "Missing retained prefab material." );
            }

            return ( *mRetainedMaterials )[index];
        }

        const eastl::string key{ path.ToAbsolute().GetC_Str() };

        if ( const auto found{ mLoaded.find( key ) }; found != mLoaded.end() ) {
            return found->second;
        }

        material::MaterialHandle material{};

        if ( mShareMaterialAssets ) {
            // Prefab instances share file-backed material assets through the normal
            // registry cache. World replacement keeps its existing snapshot policy.
            const auto materialAsset{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( path ).Get() };

            if ( !materialAsset ) {
                MKT_THROW_RUNTIME_ERROR( "Cannot load the prefab material asset." );
            }

            material = materialAsset->GetResource();
        }
        else {
            material = material::LoadMaterial( filesystem::FileHandle::New( path ) );
        }

        mLoaded.emplace( key, material );
        return material;
    }

    auto ActorMaterialFiles::ImportLegacy( const YAML::Node &data, const char *type ) -> material::MaterialHandle {
        // Migrate the old envelope unchanged; only the material interprets its properties.
        YAML::Node root{};

        if ( data["Version"] && data["Material"] ) {
            root = YAML::Clone( data );
        }
        else {
            root["Version"] = 1;
            root["Type"] = type;
            root["Name"] = data["Name"].as<std::string>( type );
            root["Material"] = YAML::Clone( data );
        }

        const auto path{ CreatePath() };
        YAML::Emitter emitter{};
        emitter << root;

        if ( !emitter.good() ) {
            MKT_THROW_RUNTIME_ERROR( "Could not migrate embedded scene material." );
        }

        filesystem::FileHandle file{ filesystem::FileService::Get()->CreateNewFile( path ) };

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot open migrated scene material for writing." );
        }

        file->Write( emitter.c_str() );
        return material::LoadMaterial( file );
    }

    auto ActorMaterialFiles::CreatePath() const -> filesystem::Path {
        const auto directory{ material::GetMaterialAssetDirectory( mSceneFile ).GetPathTyped<std::filesystem::path>() };
        std::filesystem::create_directories( directory );
        // Prefab/Play copies need stable names on repeated saves, with distinct
        // owner identities now that their files share a directory.
        if ( mCopyMaterials ) {
            const auto absolute{ mSceneFile.ToAbsolute().GetPathTyped<std::filesystem::path>() };
            const auto relative{ absolute.lexically_relative( directory.parent_path() ) };
            const auto identity{ std::hash<std::filesystem::path>{}( relative.empty() ? absolute : relative ) };
            const auto name{ string::Format( "Material_{}_{}.mktmtl", identity, mSaved.size() ) };
            return filesystem::Path{ directory / name.c_str() };
        }
        for ( ;; ) {
            const auto name{ string::Format( "{}.mktmtl", core::as<core::u64>( math::random::Guid{} ) ) };
            const filesystem::Path path{ directory / name.c_str() };
            if ( !path.Exists() ) {
                return path;
            }
        }
    }

#define MKT_SERIALIZE_COMPONENT_IF_PRESENT( TYPE, KEY_NAME )       \
    if ( root->HasComponent<TYPE>() ) {                            \
        emitter << YAML::Key << KEY_NAME << YAML::Value;           \
        SerializeComponent( root->GetComponent<TYPE>(), emitter ); \
    }

    static auto operator<<( YAML::Emitter &out, const mikoto::core::float4 &v ) -> YAML::Emitter & {
        MKT_BEGIN_PROFILER();
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << v.w << YAML::EndSeq;
        return out;
    }

    static auto operator<<( YAML::Emitter &out, const mikoto::core::float3 &v ) -> YAML::Emitter & {
        MKT_BEGIN_PROFILER();
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
        return out;
    }

    // yaml-cpp writes doubles with max_digits10 ( 17 ) digits, so positions round-trip exactly.
    static auto operator<<( YAML::Emitter &out, const mikoto::core::double3 &v ) -> YAML::Emitter & {
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
        return out;
    }

    static auto operator<<( YAML::Emitter &emitter, const mikoto::core::float4x4 &matrix ) -> YAML::Emitter & {
        MKT_BEGIN_PROFILER();
        emitter << YAML::Flow << YAML::BeginSeq;

        emitter << matrix[0];
        emitter << matrix[1];
        emitter << matrix[2];
        emitter << matrix[3];

        emitter << YAML::EndSeq;
        return emitter;
    }

    static auto SerializeComponent( const TransformComponent &transform, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        const auto &position{ transform.GetTranslation() };
        const auto &rotation{ transform.GetRotation() };
        const auto &scale{ transform.GetScale() };
        const auto &uniformScale{ transform.HasUniformScale() };

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Position" << YAML::Value << position;
        emitter << YAML::Key << "Rotation" << YAML::Value << rotation;
        emitter << YAML::Key << "Scale" << YAML::Value << scale;
        emitter << YAML::Key << "Uniform Scale" << YAML::Value << uniformScale;

        // TRS alone cannot preserve a mirrored or sheared imported/gizmo basis.
        emitter << YAML::Key << "Local Transform" << YAML::Value << transform.GetTransform();

        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( const TagComponent &tag, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Name" << YAML::Value << tag.GetTag().c_str();
        emitter << YAML::Key << "Visibility" << YAML::Value << tag.IsActive();
        emitter << YAML::Key << "Static" << YAML::Value << tag.IsStatic();

        // Untagged actors on the default layer, most of them, write neither.
        if ( !tag.GetActorTag().empty() ) {
            emitter << YAML::Key << "Tag" << YAML::Value << tag.GetActorTag().c_str();
        }

        if ( tag.GetLayer() != kDefaultLayer ) {
            emitter << YAML::Key << "Layer" << YAML::Value << tag.GetLayer();
        }

        emitter << YAML::EndMap;
    }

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

    static auto SerializeComponent( const LightComponent &lightComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeLight( lightComponent );
    }

    static auto SerializeComponent( const VideoComponent &component, YAML::Emitter &emitter ) -> void {
        YAML::Node node{};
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

    static auto SerializeComponent( const TextureRenderComponent &component, YAML::Emitter &emitter, const World &scene ) -> void {
        YAML::Node node{};
        node["Resolution"] = core::as<core::u32>( component.GetResolution() );
        node["RenderRate"] = core::as<core::u32>( component.GetRenderRate() );
        node["RenderPath"] = core::as<core::u32>( component.GetRenderPath() );
        node["OutputMap"] = core::as<core::u32>( component.GetRenderOutput() );
        node["CameraEntityID"] = core::u64{};

        for ( const auto [entity, camera, tag]: scene.GetRegistry().view<CameraComponent, TagComponent>().each() ) {
            if ( camera.HasCamera() && ( component.GetCameraEntityID() ? tag.GetGuid() == component.GetCameraEntityID() : &camera.GetCamera() == component.GetCamera() ) ) {
                node["CameraEntityID"] = tag.GetGuid();
                break;
            }
        }

        emitter << node;
    }

    static auto SerializeComponent( const AudioSourceComponent &audioComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        auto node = SerializeAudioSettings( audioComponent.GetSettings() );
        node["Output"] = audioComponent.mOutputID;
        const auto clip = audioComponent.GetClip();
        node["ClipPath"] = clip && clip->GetFile() ? clip->GetFile()->GetPath().GetC_Str() : "";
        emitter << node;
    }

    static auto SerializeComponent( const CloudInteractionComponent &component, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap
                << YAML::Key << "Enabled" << YAML::Value << component.IsEnabled()
                << YAML::Key << "Shape" << YAML::Value << core::as<core::u32>( component.GetShape() )
                << YAML::Key << "Dimensions" << YAML::Value << component.GetDimensions()
                << YAML::Key << "Strength" << YAML::Value << component.GetStrength()
                << YAML::Key << "Feather" << YAML::Value << component.GetFeather() << YAML::EndMap;
    }

    template<typename T>
    static auto SerializeVolumeComponent( const T &component, YAML::Emitter &emitter, ActorMaterialFiles &materials ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Shape" << YAML::Value << core::as<core::u32>( component.GetShape() );
        emitter << YAML::Key << "Dimensions" << YAML::Value << component.GetDimensions();
        emitter << YAML::Key << "HorizonRadius" << YAML::Value << component.GetHorizonRadius();
        emitter << YAML::Key << "DensityMultiplier" << YAML::Value << component.GetDensityMultiplier();
        emitter << YAML::Key << "CastShadows" << YAML::Value << component.IsShadowCaster();
        emitter << YAML::Key << "ReceiveShadows" << YAML::Value << component.IsShadowReceiver();

        if ( const auto material{ component.GetMaterial() } ) {
            emitter << YAML::Key << "MaterialPath" << YAML::Value << materials.Save( material ).GetC_Str();
        }

        if constexpr ( std::is_same_v<T, CloudComponent> ) {
            emitter << YAML::Key << "BottomAltitude" << YAML::Value << component.GetBottomAltitude();
            emitter << YAML::Key << "LayerThickness" << YAML::Value << component.GetLayerThickness();
            emitter << YAML::Key << "WindDirection" << YAML::Value << YAML::Flow << YAML::BeginSeq
                    << component.GetWindDirection().x << component.GetWindDirection().y << YAML::EndSeq;
            emitter << YAML::Key << "WindSpeed" << YAML::Value << component.GetWindSpeed();

            if ( !component.GetPath().empty() ) {
                emitter << YAML::Key << "Path" << YAML::Value << YAML::BeginSeq;

                for ( const auto &point: component.GetPath() ) {
                    emitter << point;
                }

                emitter << YAML::EndSeq;
                emitter << YAML::Key << "PathWidth" << YAML::Value << component.GetPathWidth();
            }

            const auto &lightning{ component.GetLightning() };
            emitter << YAML::Key << "Lightning" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Enabled" << YAML::Value << lightning.mEnabled
                    << YAML::Key << "Automatic" << YAML::Value << lightning.mAutomatic
                    << YAML::Key << "Position" << YAML::Value << lightning.mPosition
                    << YAML::Key << "Color" << YAML::Value << lightning.mColor
                    << YAML::Key << "Intensity" << YAML::Value << lightning.mIntensity
                    << YAML::Key << "Radius" << YAML::Value << lightning.mRadius
                    << YAML::Key << "Interval" << YAML::Value << lightning.mInterval
                    << YAML::Key << "Duration" << YAML::Value << lightning.mDuration
                    << YAML::Key << "Seed" << YAML::Value << lightning.mSeed
                    << YAML::Key << "BoltsEnabled" << YAML::Value << lightning.mBoltsEnabled
                    << YAML::Key << "BoltLength" << YAML::Value << lightning.mBoltLength
                    << YAML::Key << "BoltWidth" << YAML::Value << lightning.mBoltWidth
                    << YAML::Key << "BoltBranches" << YAML::Value << lightning.mBoltBranches << YAML::EndMap;
        }
        emitter << YAML::EndMap;
    }

    template<typename T>
    static auto ReadVolumeComponent( const YAML::Node &node, ActorMaterialFiles &materials ) -> T {
        T result{};
        result.SetShape( core::as<decltype( result.GetShape() )>( node["Shape"].as<core::u32>( 0 ) ) );

        if ( node["Dimensions"] ) {
            result.SetDimensions( ReadPhysicsVector( node["Dimensions"] ) );
        }

        result.SetHorizonRadius( node["HorizonRadius"].as<float>( result.GetHorizonRadius() ) );
        result.SetDensityMultiplier( node["DensityMultiplier"].as<float>( 1 ) );
        result.SetCastShadows( node["CastShadows"].as<bool>( true ) );
        result.SetReceiveShadows( node["ReceiveShadows"].as<bool>( true ) );

        if ( node["MaterialPath"] ) {
            auto material{ materials.Load( node ) };
            if ( !dynamic_cast<material::VolumeMaterial *>( material.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cloud and fog components require a volume material." );
            }
            result.SetMaterial( material.As<material::VolumeMaterial>() );
        }

        if constexpr ( std::is_same_v<T, CloudComponent> ) {
            result.SetBottomAltitude( node["BottomAltitude"].as<float>( result.GetBottomAltitude() ) );
            result.SetLayerThickness( node["LayerThickness"].as<float>( result.GetLayerThickness() ) );
            result.SetWindSpeed( node["WindSpeed"].as<float>( result.GetWindSpeed() ) );

            if ( const auto path{ node["Path"] }; path && path.IsSequence() ) {
                eastl::vector<core::float3> points{};

                for ( const auto &point: path ) {
                    if ( points.size() < renderer::kMaxCloudPathPoints ) {
                        points.push_back( point.as<core::float3>() );
                    }
                }

                result.SetPath( points );
                result.SetPathWidth( node["PathWidth"].as<float>( result.GetPathWidth() ) );
            }

            if ( const auto light{ node["Lightning"] } ) {
                auto settings{ result.GetLightning() };
                settings.mEnabled = light["Enabled"].as<bool>( false );
                settings.mAutomatic = light["Automatic"].as<bool>( true );
                if ( light["Position"] ) {
                    settings.mPosition = light["Position"].as<core::float3>();
                }
                if ( light["Color"] ) {
                    settings.mColor = light["Color"].as<core::float3>();
                }
                settings.mIntensity = light["Intensity"].as<float>( settings.mIntensity );
                settings.mRadius = light["Radius"].as<float>( settings.mRadius );
                settings.mInterval = light["Interval"].as<float>( settings.mInterval );
                settings.mDuration = light["Duration"].as<float>( settings.mDuration );
                settings.mSeed = light["Seed"].as<core::u32>( settings.mSeed );
                settings.mBoltsEnabled = light["BoltsEnabled"].as<bool>( settings.mBoltsEnabled );
                settings.mBoltLength = light["BoltLength"].as<float>( settings.mBoltLength );
                settings.mBoltWidth = light["BoltWidth"].as<float>( settings.mBoltWidth );
                settings.mBoltBranches = light["BoltBranches"].as<core::u32>( settings.mBoltBranches );
                result.SetLightning( settings );
            }

            if ( const auto wind{ node["WindDirection"] } ) {
                if ( !wind.IsSequence() || wind.size() != 2 ) {
                    MKT_THROW_RUNTIME_ERROR( "Cloud wind direction needs two components." );
                }
                result.SetWindDirection( { wind[0].as<float>(), wind[1].as<float>() } );
            }
        }
        return result;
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

    static auto SerializeComponent( const AudioListenerComponent &listener, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << YAML::BeginMap << YAML::Key << "Enabled" << YAML::Value << listener.IsEnabled() << YAML::EndMap;
    }

    static auto ReadLandscapeColor( const YAML::Node &node, const char *key, core::float3 fallback ) -> core::float3 {
        const auto color{ node[key] };

        if ( !color ) {
            return fallback;
        }

        if ( !color.IsSequence() || color.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Terrain {} must contain three RGB values.", key ) );
        }

        return { color[0].as<float>(), color[1].as<float>(), color[2].as<float>() };
    }

    static auto SerializeComponent( const LandscapeComponent &landscape, YAML::Emitter &emitter, ActorMaterialFiles& materialFiles ) -> void {
        const auto world{ landscape.GetWorldDescription() };
        emitter << YAML::BeginMap;
        if ( const auto material{ landscape.GetMaterial() } ) {
            emitter << YAML::Key << "MaterialPath" << YAML::Value << materialFiles.Save( material ).GetC_Str();
        }
        emitter << YAML::Key << "Origin" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mOrigin.x << world.mOrigin.y << YAML::EndSeq;
        emitter << YAML::Key << "QuadsPerSection" << YAML::Value << world.mQuadsPerSection;
        emitter << YAML::Key << "SectionsPerComponent" << YAML::Value << world.mSectionsPerComponent;
        emitter << YAML::Key << "ComponentsX" << YAML::Value << world.mComponentsX;
        emitter << YAML::Key << "ComponentsY" << YAML::Value << world.mComponentsY;
        emitter << YAML::Key << "VertexSpacing" << YAML::Value << world.mVertexSpacing;
        emitter << YAML::Key << "HeightScale" << YAML::Value << world.mHeightScale;
        emitter << YAML::Key << "BaseElevation" << YAML::Value << world.mBaseElevation;
        emitter << YAML::Key << "LowColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mLowColor.x << world.mLowColor.y << world.mLowColor.z << YAML::EndSeq;
        emitter << YAML::Key << "MiddleColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mMiddleColor.x << world.mMiddleColor.y << world.mMiddleColor.z << YAML::EndSeq;
        emitter << YAML::Key << "HighColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mHighColor.x << world.mHighColor.y << world.mHighColor.z << YAML::EndSeq;
        emitter << YAML::Key << "EnableEditLayers" << YAML::Value << world.mEnableEditLayers;
        emitter << YAML::Key << "ShowGrid" << YAML::Value << landscape.IsGridVisible();
        emitter << YAML::Key << "ShowVertices" << YAML::Value << landscape.AreVerticesVisible();
        const auto &surface{ landscape.GetSurfaceSettings() };
        emitter << YAML::Key << "Surface" << YAML::Value << YAML::BeginMap;
        emitter << YAML::Key << "BlendWidth" << YAML::Value << surface.mBlendWidth;
        emitter << YAML::Key << "HeightBlendWidth" << YAML::Value << surface.mHeightBlendWidth;
        emitter << YAML::Key << "HeightBlend" << YAML::Value << surface.mHeightBlendEnabled;
        emitter << YAML::Key << "ElevationDebug" << YAML::Value << surface.mShowElevationColors;
        emitter << YAML::Key << "VirtualTexture" << YAML::Value << surface.mVirtualTexture;
        emitter << YAML::Key << "DecalLayers" << YAML::Value << ( surface.mDecalLayers & kDecalLayersAll );
        emitter << YAML::Key << "DecalChannels" << YAML::Value << ( surface.mDecalChannels & kDecalChannelAll );
        emitter << YAML::Key << "ElevationGradient" << YAML::Value << material::SerializeColorGradient( surface.mElevationGradient );
        const auto &grass{ surface.mGrass };
        emitter << YAML::Key << "Grass" << YAML::Value << YAML::BeginMap;
        emitter << YAML::Key << "Enabled" << YAML::Value << grass.mEnabled;
        emitter << YAML::Key << "UseCustomMesh" << YAML::Value << grass.mUseCustomMesh;
        emitter << YAML::Key << "ModelPath" << YAML::Value << grass.mMesh.GetPath().GetC_Str();
        emitter << YAML::Key << "MeshIndex" << YAML::Value << grass.mMeshIndex;
        emitter << YAML::Key << "MeshWeight" << YAML::Value << grass.mMeshWeight;
        emitter << YAML::Key << "MeshVariants" << YAML::Value << YAML::BeginSeq;
        for ( const auto &variant: grass.mMeshVariants ) {
            emitter << YAML::BeginMap
                    << YAML::Key << "ModelPath" << YAML::Value << variant.mMesh.GetPath().GetC_Str()
                    << YAML::Key << "MeshIndex" << YAML::Value << variant.mMeshIndex
                    << YAML::Key << "Weight" << YAML::Value << variant.mWeight
                    << YAML::Key << "HeightScale" << YAML::Value << variant.mHeightScale
                    << YAML::Key << "WidthScale" << YAML::Value << variant.mWidthScale << YAML::EndMap;
        }
        emitter << YAML::EndSeq;
        emitter << YAML::Key << "OcclusionEnabled" << YAML::Value << grass.mOcclusionEnabled;
        emitter << YAML::Key << "ClumpStrength" << YAML::Value << grass.mClumpStrength;
        emitter << YAML::Key << "HeightVariation" << YAML::Value << grass.mHeightVariation;
        emitter << YAML::Key << "FarLodDistance" << YAML::Value << grass.mFarLodDistance;
        emitter << YAML::Key << "MinDensity" << YAML::Value << grass.mMinDensity;
        emitter << YAML::Key << "WidthCompensation" << YAML::Value << grass.mWidthCompensation;
        emitter << YAML::Key << "WindFrequency" << YAML::Value << grass.mWindFrequency;
        emitter << YAML::Key << "WindFlutter" << YAML::Value << grass.mWindFlutter;
        emitter << YAML::Key << "WindDistance" << YAML::Value << grass.mWindDistance;
        emitter << YAML::Key << "Translucency" << YAML::Value << grass.mTranslucency;
        emitter << YAML::Key << "TranslucencyPower" << YAML::Value << grass.mTranslucencyPower;
        emitter << YAML::Key << "NormalRounding" << YAML::Value << grass.mNormalRounding;
        emitter << YAML::Key << "DryAmount" << YAML::Value << grass.mDryAmount;
        emitter << YAML::Key << "ColorVariation" << YAML::Value << grass.mColorVariation;
        emitter << YAML::Key << "Layer" << YAML::Value << grass.mLayer;
        emitter << YAML::Key << "Seed" << YAML::Value << grass.mSeed;
        emitter << YAML::Key << "Density" << YAML::Value << grass.mDensity;
        emitter << YAML::Key << "Height" << YAML::Value << grass.mHeight;
        emitter << YAML::Key << "Width" << YAML::Value << grass.mWidth;
        emitter << YAML::Key << "Bend" << YAML::Value << grass.mBend;
        emitter << YAML::Key << "ClumpSize" << YAML::Value << grass.mClumpSize;
        emitter << YAML::Key << "ViewDistance" << YAML::Value << grass.mViewDistance;
        emitter << YAML::Key << "LodDistance" << YAML::Value << grass.mLodDistance;
        emitter << YAML::Key << "MaxSlope" << YAML::Value << grass.mMaxSlope;
        emitter << YAML::Key << "MinElevation" << YAML::Value << grass.mMinElevation;
        emitter << YAML::Key << "MaxElevation" << YAML::Value << grass.mMaxElevation;
        emitter << YAML::Key << "WindSpeed" << YAML::Value << grass.mWindSpeed;
        emitter << YAML::Key << "WindStrength" << YAML::Value << grass.mWindStrength;
        emitter << YAML::Key << "AmbientOcclusion" << YAML::Value << grass.mAmbientOcclusion;
        emitter << YAML::Key << "SelfShadow" << YAML::Value << grass.mSelfShadow;
        emitter << YAML::Key << "CastShadows" << YAML::Value << grass.mCastShadows;
        emitter << YAML::Key << "ContactShadows" << YAML::Value << grass.mContactShadows;
        emitter << YAML::Key << "ShadowDensity" << YAML::Value << grass.mShadowDensity;
        emitter << YAML::Key << "Roughness" << YAML::Value << grass.mRoughness;
        emitter << YAML::Key << "WindDirection" << YAML::Value << YAML::Flow << YAML::BeginSeq << grass.mWindDirection.x << grass.mWindDirection.y << YAML::EndSeq;
        for ( const auto &[name, color]: { std::pair{ "RootColor", grass.mRootColor }, std::pair{ "MidColor", grass.mMidColor },
                  std::pair{ "TipColor", grass.mTipColor }, std::pair{ "DryColor", grass.mDryColor } } ) {
            emitter << YAML::Key << name << YAML::Value << YAML::Flow << YAML::BeginSeq << color.x << color.y << color.z << YAML::EndSeq;
        }
        emitter << YAML::EndMap;
        emitter << YAML::Key << "Layers" << YAML::Value << YAML::BeginSeq;
        for ( const auto &layer: surface.mLayers ) {
            emitter << YAML::BeginMap;
            emitter << YAML::Key << "Name" << YAML::Value << layer.mName.c_str();
            emitter << YAML::Key << "Tint" << YAML::Value << YAML::Flow << YAML::BeginSeq << layer.mTint.x << layer.mTint.y << layer.mTint.z << YAML::EndSeq;
            emitter << YAML::Key << "UVScale" << YAML::Value << YAML::Flow << YAML::BeginSeq << layer.mUVScale.x << layer.mUVScale.y << YAML::EndSeq;
            emitter << YAML::Key << "HeightRange" << YAML::Value << YAML::Flow << YAML::BeginSeq << layer.mHeightRange.x << layer.mHeightRange.y << YAML::EndSeq;
            emitter << YAML::Key << "Roughness" << YAML::Value << layer.mRoughness;
            emitter << YAML::Key << "NormalStrength" << YAML::Value << layer.mNormalStrength;
            emitter << YAML::Key << "SlopeInfluence" << YAML::Value << layer.mSlopeInfluence;
            // Nested TexturePath keys use the scene's existing relative-path walker.
            for ( const auto &[key, reference]: { std::pair{ "Albedo", layer.mAlbedo },
                      std::pair{ "Normal", layer.mNormal }, std::pair{ "Height", layer.mHeight } } ) {
                emitter << YAML::Key << key << YAML::Value << YAML::BeginMap
                        << YAML::Key << "TexturePath" << YAML::Value << reference.GetPath().GetAbsolute().c_str() << YAML::EndMap;
            }
            emitter << YAML::EndMap;
        }
        emitter << YAML::EndSeq << YAML::EndMap;
        if ( const auto edited{ landscape.GetSculptedHeightmap() } ) {
            eastl::vector<core::f32> heights{};
            heights.reserve( core::usize{ edited->mWidth } * edited->mHeight );
            for ( core::u32 y{}; y < edited->mHeight; ++y ) {
                for ( core::u32 x{}; x < edited->mWidth; ++x ) {
                    heights.push_back( edited->Sample( { float( x ) / ( edited->mWidth - 1 ), float( y ) / ( edited->mHeight - 1 ) } ) );
                }
            }
            emitter << YAML::Key << "SculptedHeightmap" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Width" << YAML::Value << edited->mWidth
                    << YAML::Key << "Height" << YAML::Value << edited->mHeight
                    << YAML::Key << "Pixels" << YAML::Value << YAML::Binary{ reinterpret_cast<const unsigned char *>( heights.data() ), heights.size() * sizeof( core::f32 ) } << YAML::EndMap;
        }
        if ( const auto painted{ landscape.GetPaintMap() } ) {
            emitter << YAML::Key << "PaintMap" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Width" << YAML::Value << painted->mWidth
                    << YAML::Key << "Height" << YAML::Value << painted->mHeight
                    << YAML::Key << "Weights" << YAML::Value << YAML::Binary{ reinterpret_cast<const unsigned char *>( painted->mWeights.data() ), painted->mWeights.size() * sizeof( core::float4 ) } << YAML::EndMap;
        }
        // TexturePath participates in the existing scene-relative asset path conversion.
        emitter << YAML::Key << "TexturePath" << YAML::Value << landscape.GetHeightmapReference().GetPath().GetAbsolute().c_str();

        if ( landscape.GetNoiseGeneration() ) {
            const auto noise{ landscape.GetNoiseSettings() };
            emitter << YAML::Key << "GeneratedNoise" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "Frequency" << YAML::Value << noise.mFBM.mFrequency;
            emitter << YAML::Key << "Amplitude" << YAML::Value << noise.mFBM.mAmplitude;
            emitter << YAML::Key << "Persistence" << YAML::Value << noise.mFBM.mPersistence;
            emitter << YAML::Key << "Lacunarity" << YAML::Value << noise.mFBM.mLacunarity;
            emitter << YAML::Key << "Octaves" << YAML::Value << noise.mFBM.mOctaves;
            emitter << YAML::Key << "PerlinFrequency" << YAML::Value << noise.mPerlinFrequency;
            emitter << YAML::Key << "PerlinAmplitude" << YAML::Value << noise.mPerlinAmplitude;
            emitter << YAML::Key << "PerlinBlend" << YAML::Value << noise.mPerlinBlend;
            emitter << YAML::Key << "Offset" << YAML::Value << YAML::Flow << YAML::BeginSeq << noise.mOffset.x << noise.mOffset.y << YAML::EndSeq;
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( const WaterRenderComponent &water, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        const auto size{ water.GetPlaneDimensions() }, resolution{ water.GetPlaneResolution() };
        const auto debugColor{ water.GetDebugPreviewColor() };
        const auto &appearance{ water.GetAppearance() };
        emitter << YAML::BeginMap
                << YAML::Key << "Shape" << YAML::Value << static_cast<core::u32>( water.GetShape() )
                << YAML::Key << "Dimensions" << YAML::Value << YAML::Flow << YAML::BeginSeq << size.x << size.y << YAML::EndSeq
                << YAML::Key << "Resolution" << YAML::Value << YAML::Flow << YAML::BeginSeq << resolution.x << resolution.y << YAML::EndSeq
                << YAML::Key << "ShowGrid" << YAML::Value << water.IsGridVisible()
                << YAML::Key << "ShowVertices" << YAML::Value << water.AreVerticesVisible()
                << YAML::Key << "DebugPreviewColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << debugColor.x << debugColor.y << debugColor.z << YAML::EndSeq
                << YAML::Key << "FoamTexture" << YAML::Value << YAML::BeginMap
                << YAML::Key << "TexturePath" << YAML::Value << water.GetFoamTexture().GetRef().GetPath().GetC_Str() << YAML::EndMap
                << YAML::Key << "DetailNormal" << YAML::Value << YAML::BeginMap
                << YAML::Key << "TexturePath" << YAML::Value << water.GetDetailNormalTexture().GetRef().GetPath().GetC_Str() << YAML::EndMap
                << YAML::Key << "FoamAmount" << YAML::Value << water.GetFoamAmount()
                << YAML::Key << "Appearance" << YAML::Value << YAML::BeginMap
                << YAML::Key << "InfiniteOcean" << YAML::Value << appearance.mInfiniteOcean
                << YAML::Key << "AdaptiveGeometry" << YAML::Value << appearance.mAdaptiveGeometry
                << YAML::Key << "QuadtreeGeometry" << YAML::Value << appearance.mQuadtreeGeometry
                << YAML::Key << "GeometryFocusRadius" << YAML::Value << appearance.mGeometryFocusRadius
                << YAML::Key << "DepthBasedRefraction" << YAML::Value << appearance.mDepthBasedRefractionEnabled
                << YAML::Key << "ScreenSpaceReflections" << YAML::Value << appearance.mScreenSpaceReflectionsEnabled
                << YAML::Key << "ScreenSpaceRefraction" << YAML::Value << appearance.mScreenSpaceRefractionEnabled
                << YAML::Key << "ScreenTraceDistance" << YAML::Value << appearance.mScreenTraceDistance
                << YAML::Key << "ScreenTraceThickness" << YAML::Value << appearance.mScreenTraceThickness
                << YAML::Key << "ShoreFoam" << YAML::Value << appearance.mShoreFoamEnabled
                << YAML::Key << "UnderwaterScattering" << YAML::Value << appearance.mUnderwaterScatteringEnabled
                << YAML::Key << "Caustics" << YAML::Value << appearance.mCausticsEnabled
                << YAML::Key << "ShoreFoamDepth" << YAML::Value << appearance.mShoreFoamDepth
                << YAML::Key << "ShoreFoamAmount" << YAML::Value << appearance.mShoreFoamAmount
                << YAML::Key << "FoamSpread" << YAML::Value << appearance.mFoamSpread
                << YAML::Key << "FoamWaveAdvection" << YAML::Value << appearance.mFoamWaveAdvection
                << YAML::Key << "Interactions" << YAML::Value << appearance.mInteractionsEnabled
                << YAML::Key << "RippleSpeed" << YAML::Value << appearance.mRippleSpeed
                << YAML::Key << "RippleDamping" << YAML::Value << appearance.mRippleDamping
                << YAML::Key << "DistantReflectionFiltering" << YAML::Value << appearance.mDistantReflectionFiltering
                << YAML::Key << "FoamTextureTiling" << YAML::Value << appearance.mFoamTextureTiling
                << YAML::Key << "FoamTextureStrength" << YAML::Value << appearance.mFoamTextureStrength
                << YAML::Key << "FoamTextureContrast" << YAML::Value << appearance.mFoamTextureContrast
                << YAML::Key << "DetailNormalTiling" << YAML::Value << appearance.mDetailNormalTiling
                << YAML::Key << "DetailNormalStrength" << YAML::Value << appearance.mDetailNormalStrength
                << YAML::Key << "TextureScrollX" << YAML::Value << appearance.mTextureScroll.x
                << YAML::Key << "TextureScrollY" << YAML::Value << appearance.mTextureScroll.y
                << YAML::Key << "FoamLifetime" << YAML::Value << appearance.mFoamLifetime
                << YAML::Key << "WaveDepth" << YAML::Value << appearance.mWaveDepth
                << YAML::Key << "ShoreWaveSpeed" << YAML::Value << appearance.mShoreWaveSpeed
                << YAML::Key << "Scattering" << YAML::Value << YAML::Flow << YAML::BeginSeq << appearance.mScattering.x << appearance.mScattering.y << appearance.mScattering.z << YAML::EndSeq
                << YAML::Key << "Anisotropy" << YAML::Value << appearance.mAnisotropy
                << YAML::Key << "MaximumDepth" << YAML::Value << appearance.mMaximumDepth
                << YAML::Key << "CausticsStrength" << YAML::Value << appearance.mCausticsStrength
                << YAML::Key << "CausticsScale" << YAML::Value << appearance.mCausticsScale
                << YAML::Key << "CausticsDepth" << YAML::Value << appearance.mCausticsDepth
                << YAML::EndMap
                << YAML::Key << "MaterialPath" << YAML::Value << materialFiles.Save( water.GetMaterial() ).GetC_Str() << YAML::EndMap;
    }

    static auto SerializeComponent( const WaterInteractorComponent &interaction, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap
            << YAML::Key << "Enabled" << YAML::Value << interaction.mEnabled
            << YAML::Key << "Radius" << YAML::Value << interaction.mRadius
            << YAML::Key << "Strength" << YAML::Value << interaction.mStrength
            << YAML::Key << "FoamAmount" << YAML::Value << interaction.mFoamAmount
            << YAML::Key << "Offset" << YAML::Value << YAML::Flow << YAML::BeginSeq
            << interaction.mOffset.x << interaction.mOffset.y << interaction.mOffset.z << YAML::EndSeq
            << YAML::EndMap;
    }

    static auto SerializeComponent( const WaterSimulationComponent &water, YAML::Emitter &emitter ) -> void {
        const auto &fft{ water.GetFftSettings() };

        emitter << YAML::BeginMap
                << YAML::Key << "Type" << YAML::Value << static_cast<core::u32>( water.GetType() )
                << YAML::Key << "TimeScale" << YAML::Value << water.GetTimeScale()
                << YAML::Key << "Steepness" << YAML::Value << water.GetSteepness()
                << YAML::Key << "FFT" << YAML::Value << YAML::BeginMap
                << YAML::Key << "PatchLength" << YAML::Value << fft.mPatchLength
                << YAML::Key << "WindSpeed" << YAML::Value << fft.mWindSpeed
                << YAML::Key << "WindDirection" << YAML::Value << fft.mWindDirection
                << YAML::Key << "Amplitude" << YAML::Value << fft.mAmplitude
                << YAML::Key << "Choppiness" << YAML::Value << fft.mChoppiness
                << YAML::Key << "Seed" << YAML::Value << fft.mSeed
                << YAML::Key << "Spectrum" << YAML::Value << static_cast<core::u32>( fft.mSpectrum )
                << YAML::Key << "CascadeCount" << YAML::Value << fft.mCascadeCount
                << YAML::Key << "WindFetch" << YAML::Value << fft.mWindFetch
                << YAML::Key << "PeakEnhancement" << YAML::Value << fft.mPeakEnhancement
                << YAML::Key << "DirectionalSpread" << YAML::Value << fft.mDirectionalSpread
                << YAML::Key << "WaterDepth" << YAML::Value << fft.mWaterDepth
                << YAML::Key << "SwellHeight" << YAML::Value << fft.mSwellHeight
                << YAML::Key << "SwellPeriod" << YAML::Value << fft.mSwellPeriod
                << YAML::Key << "SwellDirection" << YAML::Value << fft.mSwellDirection
                << YAML::Key << "UseWorldWind" << YAML::Value << fft.mUseWorldWind << YAML::EndMap
                << YAML::Key << "Waves" << YAML::Value << YAML::BeginSeq;

        for ( const auto &wave: water.GetWaves() ) {
            emitter << YAML::BeginMap
                    << YAML::Key << "Direction" << YAML::Value << YAML::Flow << YAML::BeginSeq << wave.mDirection.x << wave.mDirection.y << YAML::EndSeq
                    << YAML::Key << "Amplitude" << YAML::Value << wave.mAmplitude
                    << YAML::Key << "Wavelength" << YAML::Value << wave.mWavelength
                    << YAML::Key << "Speed" << YAML::Value << wave.mSpeed
                    << YAML::Key << "PhaseOffset" << YAML::Value << wave.mPhaseOffset << YAML::EndMap;
        }

        emitter << YAML::EndSeq << YAML::EndMap;
    }

    static auto SerializeComponent( const AudioMixerComponent &mixer, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap << YAML::Key << "Volume" << YAML::Value << mixer.GetVolume()
                << YAML::Key << "Muted" << YAML::Value << mixer.IsMuted() << YAML::EndMap;
    }

    static auto SerializeComponent( const AudioMixerGroupComponent &group, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap << YAML::Key << "Mixer" << YAML::Value << group.mMixerID
                << YAML::Key << "Output" << YAML::Value << group.mOutputID
                << YAML::Key << "Volume" << YAML::Value << group.mVolume
                << YAML::Key << "Muted" << YAML::Value << group.mMuted << YAML::EndMap;
    }

    static auto SerializeComponent( const VehicleComponent &vehicle, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "HalfTrack" << YAML::Value << vehicle.mHalfTrack;
        emitter << YAML::Key << "HalfWheelbase" << YAML::Value << vehicle.mHalfWheelbase;
        emitter << YAML::Key << "WheelRadius" << YAML::Value << vehicle.mWheelRadius;
        emitter << YAML::Key << "WheelWidth" << YAML::Value << vehicle.mWheelWidth;
        emitter << YAML::Key << "SuspensionMin" << YAML::Value << vehicle.mSuspensionMin;
        emitter << YAML::Key << "SuspensionMax" << YAML::Value << vehicle.mSuspensionMax;
        emitter << YAML::Key << "MaxSteerDegrees" << YAML::Value << vehicle.mMaxSteerDegrees;
        emitter << YAML::Key << "EngineTorque" << YAML::Value << vehicle.mEngineTorque;
        emitter << YAML::Key << "WheelAnchorHeight" << YAML::Value << vehicle.mWheelAnchorHeight;
        emitter << YAML::Key << "CenterOfMassOffsetY" << YAML::Value << vehicle.mCenterOfMassOffsetY;
        emitter << YAML::Key << "SuspensionFrequency" << YAML::Value << vehicle.mSuspensionFrequency;
        emitter << YAML::Key << "SuspensionDamping" << YAML::Value << vehicle.mSuspensionDamping;
        emitter << YAML::Key << "MaxPitchRollDegrees" << YAML::Value << vehicle.mMaxPitchRollDegrees;
        emitter << YAML::Key << "LongitudinalImpulseScale" << YAML::Value << vehicle.mLongitudinalImpulseScale;
        emitter << YAML::Key << "FourWheelDrive" << YAML::Value << vehicle.mFourWheelDrive;
        emitter << YAML::Key << "CylinderWheelCast" << YAML::Value << vehicle.mCylinderWheelCast;
        SerializeVehicleDetails( vehicle, emitter );
        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( const BridgeSegmentComponent &segment, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap << YAML::Key << "Index" << YAML::Value << segment.mIndex << YAML::EndMap;
    }

    static auto SerializeComponent( const VehicleWheelComponent &wheel, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap << YAML::Key << "Index" << YAML::Value << wheel.mIndex;
        emitter << YAML::Key << "FollowSpin" << YAML::Value << wheel.mFollowSpin;
        emitter << YAML::Key << "VisualCorrection" << YAML::Value << YAML::Flow << YAML::BeginSeq;

        for ( core::u32 column{}; column < 4; ++column ) {
            for ( core::u32 row{}; row < 4; ++row ) {
                emitter << wheel.mVisualCorrection[column][row];
            }
        }

        emitter << YAML::EndSeq << YAML::EndMap;
    }


    static auto SerializeComponent( const RigidBodyComponent &physicsComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeRigidBody( physicsComponent );
    }


    static auto SerializeComponent( const MeshColliderComponent &physicsComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( physicsComponent );
    }


    static auto SerializeComponent( const BoxColliderComponent &collider, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }


    static auto SerializeComponent( const SphereColliderComponent &collider, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }


    static auto SerializeComponent( const CapsuleColliderComponent &collider, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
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
            emitter << YAML::Key << "FixedAspect" << YAML::Value << cameraComponent.IsAspectRatioFixed();
            emitter << YAML::Key << "Viewport" << YAML::Value << mikoto::core::float3{ camera.GetViewPort().first, camera.GetViewPort().second, 0 };
            emitter << YAML::Key << "ClearFlags" << YAML::Value << static_cast<core::i32>( cameraComponent.GetClearFlags() );
            emitter << YAML::Key << "ClearColor" << YAML::Value << mikoto::core::float4{ cameraComponent.GetClearColor() };
            emitter << YAML::Key << "Gamma" << YAML::Value << cameraComponent.GetGamma();
            emitter << YAML::Key << "Exposure" << YAML::Value << cameraComponent.GetExposure();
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
            emitter << YAML::Key << "AutoExposure" << YAML::Value << SerializeAutoExposure( camera.GetAutoExposureSettings() );
        }

        emitter << YAML::EndMap;
    }


    static auto SerializeComponent( const CanvasComponent &component, YAML::Emitter &emitter ) -> void {
        emitter << SerializeCanvas( component.GetCanvas() );
    }


    static auto SerializeComponent( const TextComponent &textComponent, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << YAML::BeginMap;

        emitter << YAML::Key << "Contents" << YAML::Value << textComponent.GetContents().c_str();
        emitter << YAML::Key << "Color" << YAML::Value << textComponent.GetColor();
        emitter << YAML::Key << "OutlineWidth" << YAML::Value << textComponent.GetOutlineWidth();
        emitter << YAML::Key << "OutlineColor" << YAML::Value << textComponent.GetOutlineColor();
        emitter << YAML::Key << "BackgroundColor" << YAML::Value << textComponent.GetBackground();
        emitter << YAML::Key << "BackgroundPadding" << YAML::Value << textComponent.GetBackgroundPadding();

        if ( const auto material{ textComponent.GetMaterial() } ) {
            emitter << YAML::Key << "MaterialPath" << YAML::Value << materialFiles.Save( material ).GetC_Str();
        }

        emitter << YAML::Key << "IsWorldText" << YAML::Value << textComponent.IsWorldText();
        emitter << YAML::Key << "Size" << YAML::Value << textComponent.GetSize();
        emitter << YAML::Key << "Spacing" << YAML::Value << textComponent.GetSpacing();
        emitter << YAML::Key << "WorldSize" << YAML::Value << textComponent.GetSize( true );
        emitter << YAML::Key << "ScreenSize" << YAML::Value << textComponent.GetSize( false );
        emitter << YAML::Key << "WorldSpacing" << YAML::Value << textComponent.GetSpacing( true );
        emitter << YAML::Key << "ScreenSpacing" << YAML::Value << textComponent.GetSpacing( false );

        const auto &screen = textComponent.GetScreenPlacement();
        emitter << YAML::Key << "ScreenPosition" << YAML::Value << mikoto::core::float3{ screen.mPosition, 0 };
        emitter << YAML::Key << "ScreenScale" << YAML::Value << mikoto::core::float3{ screen.mScale, 1 };
        emitter << YAML::Key << "ScreenRotation" << YAML::Value << screen.mRotation;
        emitter << YAML::Key << "LineSpacing" << YAML::Value << textComponent.GetLineSpacing();
        emitter << YAML::Key << "Alignment" << YAML::Value << static_cast<int>( textComponent.GetAlignment() );
        emitter << YAML::Key << "Backend" << YAML::Value << static_cast<int>( textComponent.GetBackend() );

        if ( textComponent.HasFont() ) {
            emitter << YAML::Key << "FontPath" << YAML::Value << textComponent.GetFont()->GetPath().GetC_Str();
        }

        emitter << YAML::EndMap;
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

    static auto DecodeRigSettings( const nlohmann::json &data, Animator &animator, core::u32 rig, eastl::string &error ) -> bool {
        MKT_BEGIN_PROFILER();

        try {
            if ( !data.at( "aim" ).is_array() || !data.at( "two_bone" ).is_array() ||
                 data.at( "aim" ).size() > 32 || data.at( "two_bone" ).size() > 32 ) {
                MKT_THROW_RUNTIME_ERROR( "Unsupported animator settings." );
            }

            const auto model{ animator.GetModel() };

            if ( model.IsEmpty() || !model->HasArmature() ) {
                MKT_THROW_RUNTIME_ERROR( "Animator has no skeleton." );
            }

            const core::i32 count{ model->GetSkeleton( rig )->GetOzzSkeleton()->num_joints() };
            const auto joint{ [count]( const nlohmann::json &value ) -> core::i32 {
                if ( !value.is_number_integer() || value.get<core::f64>() < -1 || value.get<core::f64>() >= count ) {
                    MKT_THROW_RUNTIME_ERROR( "IK joint is outside the skeleton." );
                }

                return value.get<core::i32>();
            } };
            eastl::vector<AimIKConstraint> aims{};
            eastl::vector<TwoBoneIKConstraint> chains{};

            for ( const auto &value: data.at( "aim" ) ) {
                AimIKConstraint aim{};
                aim.mJoint = joint( value.at( "joint" ) );
                aim.mEnabled = value.at( "enabled" ).get<bool>();
                aim.mTarget = Vector( value.at( "target" ) );
                aim.mPole = Vector( value.at( "pole" ) );
                aim.mForward = Vector( value.at( "forward" ) );
                aim.mUp = Vector( value.at( "up" ) );
                aim.mOffset = Vector( value.at( "offset" ) );
                aim.mWeight = Scalar( value.at( "weight" ), 0, 1 );
                aim.mTwist = Scalar( value.at( "twist" ), -1000000, 1000000 );
                aims.push_back( aim );
            }

            for ( const auto &value: data.at( "two_bone" ) ) {
                TwoBoneIKConstraint chain{};
                chain.mStart = joint( value.at( "start" ) );
                chain.mMiddle = joint( value.at( "middle" ) );
                chain.mEnd = joint( value.at( "end" ) );
                chain.mEnabled = value.at( "enabled" ).get<bool>();
                chain.mTarget = Vector( value.at( "target" ) );
                chain.mPole = Vector( value.at( "pole" ) );
                chain.mMiddleAxis = Vector( value.at( "axis" ) );
                chain.mWeight = Scalar( value.at( "weight" ), 0, 1 );
                chain.mTwist = Scalar( value.at( "twist" ), -1000000, 1000000 );
                chain.mSoften = Scalar( value.at( "soften" ), 0, 1 );
                chains.push_back( chain );
            }
            // Publish only after every entry validates; a failed load leaves the
            // previous animator settings intact.
            animator.GetAimConstraints( rig ) = eastl::move( aims );
            animator.GetTwoBoneConstraints( rig ) = eastl::move( chains );
            error.clear();
            return true;
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return false;
        }
    }


    static auto EncodeRigSettings( const Animator &animator, core::u32 rig ) -> nlohmann::json {
        MKT_BEGIN_PROFILER();
        nlohmann::json data{ { "aim", nlohmann::json::array() }, { "two_bone", nlohmann::json::array() } };

        for ( const auto &aim: animator.GetAimConstraints( rig ) ) {
            data["aim"].push_back( { { "joint", aim.mJoint }, { "enabled", aim.mEnabled }, { "target", Vector( aim.mTarget ) }, { "pole", Vector( aim.mPole ) }, { "forward", Vector( aim.mForward ) }, { "up", Vector( aim.mUp ) }, { "offset", Vector( aim.mOffset ) }, { "weight", aim.mWeight }, { "twist", aim.mTwist } } );
        }

        for ( const auto &chain: animator.GetTwoBoneConstraints( rig ) ) {
            data["two_bone"].push_back( { { "start", chain.mStart }, { "middle", chain.mMiddle }, { "end", chain.mEnd }, { "enabled", chain.mEnabled }, { "target", Vector( chain.mTarget ) }, { "pole", Vector( chain.mPole ) }, { "axis", Vector( chain.mMiddleAxis ) }, { "weight", chain.mWeight }, { "twist", chain.mTwist }, { "soften", chain.mSoften } } );
        }

        return data;
    }


    static auto EncodeAnimatorSettings( const Animator &animator ) -> nlohmann::json {
        nlohmann::json data{ { "version", 2 }, { "blend", animator.GetTransitionDuration() }, { "rigs", nlohmann::json::array() } };
        const auto model{ animator.GetModel() };

        for ( core::u32 rig{}; model && rig < model->GetRigs().size(); ++rig ) {
            auto settings{ EncodeRigSettings( animator, rig ) };
            settings["name"] = model->GetRigs()[rig].mName.c_str();
            data["rigs"].push_back( eastl::move( settings ) );
        }

        return data;
    }


    static auto DecodeAnimatorSettings( const nlohmann::json &data, Animator &animator, eastl::string &error ) -> bool {
        try {
            // Parse into private pose state first. Invalid data for any rig must
            // not partially replace the settings on a live character.
            Animator pending{ animator.GetModel() };
            const auto model{ animator.GetModel() };

            if ( !model || !model->HasArmature() ) {
                MKT_THROW_RUNTIME_ERROR( "Animator has no skeleton." );
            }

            const core::u32 count{ static_cast<core::u32>( model->GetRigs().size() ) };
            pending.SetTransitionDuration( Scalar( data.at( "blend" ), 0, 30 ) );

            if ( data.at( "version" ) == 1 ) {
                if ( !DecodeRigSettings( data, pending, 0, error ) ) {
                    return false;
                }
                // Legacy projects only authored settings for their single rig.
                for ( core::u32 rig{ 1 }; rig < count; ++rig ) {
                    pending.GetAimConstraints( rig ) = animator.GetAimConstraints( rig );
                    pending.GetTwoBoneConstraints( rig ) = animator.GetTwoBoneConstraints( rig );
                }
            }
            else if ( data.at( "version" ) == 2 && data.at( "rigs" ).is_array() && data.at( "rigs" ).size() == count ) {
                for ( core::u32 rig{}; rig < count; ++rig ) {
                    const auto &settings{ data.at( "rigs" ).at( rig ) };

                    if ( settings.at( "name" ) != model->GetRigs()[rig].mName.c_str() ) {
                        MKT_THROW_RUNTIME_ERROR( "Animator settings refer to a different skeleton." );
                    }

                    if ( !DecodeRigSettings( settings, pending, rig, error ) ) {
                        return false;
                    }
                }
            }
            else {
                MKT_THROW_RUNTIME_ERROR( "Unsupported animator rig settings." );
            }

            animator.SetTransitionDuration( pending.GetTransitionDuration() );

            for ( core::u32 rig{}; rig < count; ++rig ) {
                animator.GetAimConstraints( rig ) = eastl::move( pending.GetAimConstraints( rig ) );
                animator.GetTwoBoneConstraints( rig ) = eastl::move( pending.GetTwoBoneConstraints( rig ) );
            }

            error.clear();
            return true;
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return false;
        }
    }

    static auto SerializeComponent( const AnimatorComponent &component, YAML::Emitter &emitter, const animation::AnimationWorld &animations ) -> void {
        MKT_BEGIN_PROFILER();
        YAML::Node node{};

        node["ID"] = component.GetAnimatorID();

        if ( const auto *animator{ animations.Find( component.GetAnimatorID() ) } ) {
            node["ModelPath"] = animator->GetModel()->GetPath().GetC_Str();

            if ( const auto *clip{ animator->GetCurrentAnimation() } ) {
                node["Clip"] = clip->GetName().c_str();
            }

            if ( !animator->GetAnimationReference().GetPath().IsEmpty() ) {
                node["AnimationPath"] = animator->GetAnimationReference().GetPath().GetC_Str();
            }
            node["Playing"] = animator->IsPlaying();
            node["ControllerPlaying"] = animator->GetControllerPlayback().IsPlaying();
            node["Controller"] = animator->GetController().EncodeController().dump();
            node["Settings"] = EncodeAnimatorSettings( *animator ).dump();
        }

        emitter << node;
    }

    static auto SerializeComponent( const SkinnedMeshRenderer &component, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        YAML::Node node;
        node["AnimatorID"] = component.GetAnimatorID();
        emitter << node;
    }

    // The names scene files give script languages.
    static constexpr const char *kLuaLanguageName{ "Lua" };
    static constexpr const char *kCSharpLanguageName{ "CSharp" };
    static constexpr const char *kNativeLanguageName{ "Cpp" };

    static auto GetLanguageName( scripting::ScriptLanguage language ) -> const char * {
        switch ( language ) {
            case scripting::ScriptLanguage::eNative: return kNativeLanguageName;
            case scripting::ScriptLanguage::eCSharp: return kCSharpLanguageName;
            default: return kLuaLanguageName;
        }
    }

    static auto ParseLanguageName( eastl::string_view name ) -> scripting::ScriptLanguage {
        if ( name == kLuaLanguageName ) {
            return scripting::ScriptLanguage::eLua;
        }

        if ( name == kCSharpLanguageName ) {
            return scripting::ScriptLanguage::eCSharp;
        }

        if ( name == kNativeLanguageName ) {
            return scripting::ScriptLanguage::eNative;
        }

        MKT_THROW_RUNTIME_ERROR( "Unknown scene script language." );
    }

    static auto SerializeComponent( const BehaviourComponent &component, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginSeq;

        for ( const auto &slot: component.GetSlots() ) {
            emitter << YAML::BeginMap;
            emitter << YAML::Key << "Id" << YAML::Value << slot.mId;
            emitter << YAML::Key << "Language" << YAML::Value << GetLanguageName( slot.mLanguage );
            // Relative to the project, so the project can move ( ProjectScripts ).
            emitter << YAML::Key << "Source" << YAML::Value << scripting::ProjectScripts::MakeRelative( slot.mSource ).c_str();
            emitter << YAML::Key << "Class" << YAML::Value << slot.mClassName.c_str();
            emitter << YAML::Key << "Enabled" << YAML::Value << slot.mEnabled;
            emitter << YAML::Key << "Fields" << YAML::Value << slot.mFields.c_str();
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndSeq;
    }

    // 2D. Sources use the TexturePath key, which ConvertSceneAssetPaths keeps
    // relative to the scene.
    static auto EmitFloats( YAML::Emitter &emitter, std::initializer_list<core::f32> values ) -> void {
        emitter << YAML::Flow << YAML::BeginSeq;

        for ( const auto value: values ) {
            emitter << value;
        }

        emitter << YAML::EndSeq;
    }

    static auto ReadFloat4( const YAML::Node &node, core::float4 fallback ) -> core::float4 {
        if ( !node || !node.IsSequence() || node.size() != 4 ) {
            return fallback;
        }

        return { node[0].as<core::f32>(), node[1].as<core::f32>(), node[2].as<core::f32>(), node[3].as<core::f32>() };
    }

    static auto SerializeComponent( const SpriteRendererComponent &sprite, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "TexturePath" << YAML::Value << sprite.mSource.GetC_Str();
        emitter << YAML::Key << "Frame" << YAML::Value << sprite.mFrame.c_str();
        emitter << YAML::Key << "Color" << YAML::Value;
        EmitFloats( emitter, { sprite.mColor.r, sprite.mColor.g, sprite.mColor.b, sprite.mColor.a } );
        emitter << YAML::Key << "PixelsPerUnit" << YAML::Value << sprite.mPixelsPerUnit;
        emitter << YAML::Key << "Pivot" << YAML::Value;
        EmitFloats( emitter, { sprite.mPivot.x, sprite.mPivot.y } );
        emitter << YAML::Key << "SortingOrder" << YAML::Value << sprite.mSortingOrder;
        emitter << YAML::Key << "FlipX" << YAML::Value << sprite.mFlipX;
        emitter << YAML::Key << "FlipY" << YAML::Value << sprite.mFlipY;
        emitter << YAML::Key << "DefaultAnimation" << YAML::Value << sprite.mDefaultAnimation.c_str();
        emitter << YAML::Key << "Animations" << YAML::Value << YAML::BeginSeq;

        for ( const auto &animation: sprite.mAnimations ) {
            emitter << YAML::BeginMap;
            emitter << YAML::Key << "Name" << YAML::Value << animation.mName.c_str();
            emitter << YAML::Key << "Frames" << YAML::Value << YAML::Flow << YAML::BeginSeq;

            for ( const auto &frame: animation.mFrames ) {
                emitter << frame.c_str();
            }

            emitter << YAML::EndSeq;
            emitter << YAML::Key << "FramesPerSecond" << YAML::Value << animation.mFramesPerSecond;
            emitter << YAML::Key << "Looping" << YAML::Value << animation.mLooping;
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndSeq << YAML::EndMap;
    }

    static auto DeserializeSprite( const YAML::Node &node ) -> SpriteRendererComponent {
        SpriteRendererComponent sprite{};
        sprite.mSource = filesystem::Path{ node["TexturePath"].as<std::string>( "" ).c_str() };
        sprite.mFrame = node["Frame"].as<std::string>( "" ).c_str();
        sprite.mColor = ReadFloat4( node["Color"], core::float4{ 1.0f } );
        sprite.mPixelsPerUnit = std::max( node["PixelsPerUnit"].as<core::f32>( sprite.mPixelsPerUnit ), 0.001f );

        if ( const auto pivot{ node["Pivot"] }; pivot && pivot.IsSequence() && pivot.size() == 2 ) {
            sprite.mPivot = { pivot[0].as<core::f32>(), pivot[1].as<core::f32>() };
        }

        sprite.mSortingOrder = node["SortingOrder"].as<core::i32>( 0 );
        sprite.mFlipX = node["FlipX"].as<bool>( false );
        sprite.mFlipY = node["FlipY"].as<bool>( false );
        sprite.mDefaultAnimation = node["DefaultAnimation"].as<std::string>( "" ).c_str();

        if ( const auto animations{ node["Animations"] }; animations && animations.IsSequence() ) {
            for ( const auto &entry: animations ) {
                SpriteAnimation animation{
                    .mName = entry["Name"].as<std::string>( "" ).c_str(),
                    .mFramesPerSecond = entry["FramesPerSecond"].as<core::f32>( 10.0f ),
                    .mLooping = entry["Looping"].as<bool>( true ),
                };

                for ( const auto &frame: entry["Frames"] ) {
                    animation.mFrames.push_back( frame.as<std::string>( "" ).c_str() );
                }

                sprite.mAnimations.push_back( eastl::move( animation ) );
            }
        }

        sprite.ResetAnimation();
        return sprite;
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

    static auto SerializeComponent( const UiDocumentComponent &document, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Path" << YAML::Value << document.mPath.c_str();
        emitter << YAML::Key << "Order" << YAML::Value << document.mOrder;
        emitter << YAML::Key << "Visible" << YAML::Value << document.mVisible;
        emitter << YAML::Key << "Space" << YAML::Value << static_cast<core::u32>( document.mSpace );
        emitter << YAML::Key << "WorldWidth" << YAML::Value << document.mWorldSize.x;
        emitter << YAML::Key << "WorldHeight" << YAML::Value << document.mWorldSize.y;
        emitter << YAML::Key << "ResolutionX" << YAML::Value << document.mResolution.x;
        emitter << YAML::Key << "ResolutionY" << YAML::Value << document.mResolution.y;
        emitter << YAML::Key << "Interactive" << YAML::Value << document.mInteractive;
        emitter << YAML::EndMap;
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

    static auto DeserializeUiDocument( const YAML::Node &node ) -> UiDocumentComponent {
        UiDocumentComponent document{};
        document.mPath = node["Path"].as<std::string>( "" ).c_str();
        document.mOrder = node["Order"].as<core::i32>( 0 );
        document.mVisible = node["Visible"].as<bool>( true );
        document.mSpace = node["Space"].as<core::u32>( 0 ) == static_cast<core::u32>( UiDocumentSpace::eWorld ) ? UiDocumentSpace::eWorld : UiDocumentSpace::eScreen;
        document.mWorldSize.x = node["WorldWidth"].as<core::f32>( kUiPanelDefaultSize.x );
        document.mWorldSize.y = node["WorldHeight"].as<core::f32>( kUiPanelDefaultSize.y );
        document.mResolution.x = eastl::clamp( node["ResolutionX"].as<core::u32>( kUiPanelDefaultResolution.x ), 1u, kUiPanelMaxResolution );
        document.mResolution.y = eastl::clamp( node["ResolutionY"].as<core::u32>( kUiPanelDefaultResolution.y ), 1u, kUiPanelMaxResolution );
        document.mInteractive = node["Interactive"].as<bool>( true );
        return document;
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

    static auto SerializeComponent( const TilemapComponent &tilemap, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "TexturePath" << YAML::Value << tilemap.mSource.GetC_Str();
        emitter << YAML::Key << "CellSize" << YAML::Value << tilemap.mCellSize;
        emitter << YAML::Key << "Color" << YAML::Value;
        EmitFloats( emitter, { tilemap.mColor.r, tilemap.mColor.g, tilemap.mColor.b, tilemap.mColor.a } );
        emitter << YAML::Key << "SortingOrder" << YAML::Value << tilemap.mSortingOrder;
        emitter << YAML::Key << "Legend" << YAML::Value << YAML::BeginSeq;

        for ( const auto &entry: tilemap.mLegend ) {
            emitter << YAML::Flow << YAML::BeginMap;
            emitter << YAML::Key << "Symbol" << YAML::Value << std::string( 1, entry.mSymbol );
            emitter << YAML::Key << "Frame" << YAML::Value << entry.mFrame.c_str();
            emitter << YAML::Key << "Solid" << YAML::Value << entry.mSolid;
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Rows" << YAML::Value << YAML::BeginSeq;

        // Quoted, so leading spaces survive.
        for ( const auto &row: tilemap.mRows ) {
            emitter << YAML::DoubleQuoted << row.c_str();
        }

        emitter << YAML::EndSeq << YAML::EndMap;
    }

    static auto DeserializeTilemap( const YAML::Node &node ) -> TilemapComponent {
        TilemapComponent tilemap{};
        tilemap.mSource = filesystem::Path{ node["TexturePath"].as<std::string>( "" ).c_str() };
        tilemap.mCellSize = std::max( node["CellSize"].as<core::f32>( 1.0f ), 0.001f );
        tilemap.mColor = ReadFloat4( node["Color"], core::float4{ 1.0f } );
        tilemap.mSortingOrder = node["SortingOrder"].as<core::i32>( 0 );

        if ( const auto legend{ node["Legend"] }; legend && legend.IsSequence() ) {
            for ( const auto &entry: legend ) {
                const auto symbol{ entry["Symbol"].as<std::string>( "" ) };

                if ( !symbol.empty() ) {
                    tilemap.mLegend.push_back( { .mSymbol = symbol.front(), .mFrame = entry["Frame"].as<std::string>( "" ).c_str(), .mSolid = entry["Solid"].as<bool>( true ) } );
                }
            }
        }

        if ( const auto rows{ node["Rows"] }; rows && rows.IsSequence() ) {
            for ( const auto &row: rows ) {
                tilemap.mRows.push_back( row.as<std::string>( "" ).c_str() );
            }
        }

        return tilemap;
    }

    static auto DeserializeBehaviours( const YAML::Node &node ) -> BehaviourComponent {
        if ( !node.IsSequence() ) {
            MKT_THROW_RUNTIME_ERROR( "Behaviours must be a sequence." );
        }

        BehaviourComponent component{};

        for ( const auto &entry: node ) {
            component.Restore( BehaviourSlot{
                .mId = entry["Id"].as<core::u64>( 0 ),
                .mLanguage = ParseLanguageName( entry["Language"].as<std::string>( kCSharpLanguageName ).c_str() ),
                .mSource = filesystem::Path{ entry["Source"].as<std::string>( "" ).c_str() },
                .mClassName = entry["Class"].as<std::string>( "" ).c_str(),
                .mFields = entry["Fields"].as<std::string>( "{}" ).c_str(),
                .mEnabled = entry["Enabled"].as<bool>( true ),
            } );
        }

        return component;
    }

    // Older scenes held one ScriptComponent per actor; it loads as a behaviour.
    // Its C# and C++ sources become the project's C# project and C++ scripts folder, as a slot
    // names them now; its saved properties are the behaviour's fields.
    static auto ConvertScriptComponent( const YAML::Node &script ) -> BehaviourSlot {
        static constexpr const char *kCSharpProject{ "Assets/Scripts/CSharp/Mikoto.Scripts.csproj" };
        static constexpr const char *kNativeScripts{ "Assets/Scripts/Cpp" };

        const auto language{ ParseLanguageName( script["Language"].as<std::string>( kLuaLanguageName ).c_str() ) };
        const filesystem::Path path{ script["ScriptPath"].as<std::string>( "" ).c_str() };

        return BehaviourSlot{
            .mLanguage = language,
            .mSource = language == scripting::ScriptLanguage::eLua ? path : filesystem::Path{ language == scripting::ScriptLanguage::eCSharp ? kCSharpProject : kNativeScripts },
            .mClassName = language == scripting::ScriptLanguage::eLua ? eastl::string{} : eastl::string{ script["ClassName"].as<std::string>( "" ).c_str() },
            .mFields = script["Properties"].as<std::string>( "{}" ).c_str(),
        };
    }

    static auto SerializeComponent( const KeyframeAnimationComponent &component, YAML::Emitter &emitter ) -> void {
        emitter << component.mClip.EncodeKeyframeClip();
    }

    static auto SerializeNode( YAML::Emitter &emitter, const Actor *root, const World &scene,
        ActorMaterialIDs &materialIDs, YAML::Node &materials, ActorMaterialFiles &materialFiles ) -> void {
        MKT_BEGIN_PROFILER();

        if ( root == nullptr ) {
            return;
        }

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Type" << YAML::Value << static_cast<int>( root->GetType() );

        // Document references are remapped to fresh runtime GUIDs on load.
        emitter << YAML::Key << "ID" << YAML::Value << root->GetComponent<TagComponent>().GetGuid();

        if ( root->HasComponent<GroupComponent>() ) {
            emitter << YAML::Key << "GroupComponent" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "Members" << YAML::Value << YAML::BeginSeq;

            for ( const auto member: root->GetComponent<GroupComponent>().GetChildren() ) {
                emitter << member;
            }

            emitter << YAML::EndSeq << YAML::EndMap;
        }

        if ( root->HasComponent<GroomComponent>() ) {
            emitter << YAML::Key << "GroomComponent" << YAML::Value;
            root->GetComponent<GroomComponent>().Serialize( emitter );
        }

        if ( root->HasComponent<StreamingComponent>() ) {
            emitter << YAML::Key << "StreamingComponent" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "Policy" << YAML::Value << static_cast<core::i32>( root->GetComponent<StreamingComponent>().GetPolicy() );
            emitter << YAML::EndMap;
        }

        if ( root->HasComponent<PrefabInstanceComponent>() ) {
            const auto &prefab{ root->GetComponent<PrefabInstanceComponent>() };
            emitter << YAML::Key << "PrefabInstanceComponent" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "PrefabPath" << YAML::Value << prefab.GetSourcePath().GetC_Str();
            emitter << YAML::Key << "Name" << YAML::Value << prefab.GetPrefabName().data();
            emitter << YAML::EndMap;
        }

        // Tag and Transform components are always present
        emitter << YAML::Key << "TagComponent" << YAML::Value;
        SerializeComponent( root->GetComponent<TagComponent>(), emitter );

        emitter << YAML::Key << "TransformComponent" << YAML::Value;
        const auto *preview{
            root->HasComponent<KeyframeAnimationComponent>()
                ? &root->GetComponent<KeyframeAnimationComponent>()
                : nullptr
        };

        if ( preview && preview->IsPreviewing() ) {
            // Saving/Play snapshots must retain the authored pose, not whichever
            // frame happened to be under the sequencer's preview playhead.
            auto transform{ root->GetComponent<TransformComponent>() };
            transform.SetTransform( preview->GetRestTransform() );
            SerializeComponent( transform, emitter );
        }
        else {
            SerializeComponent( root->GetComponent<TransformComponent>(), emitter );
        }

        if ( const auto pending{ scene.GetModelCreationProgress( root->GetComponent<TagComponent>().GetGuid() ) } ) {
            // Keep the existing file key so saved pending imports remain compatible.
            emitter << YAML::Key << "StreamedModelComponent" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "ModelPath" << YAML::Value << pending->mReference.GetPath().GetC_Str();
            emitter << YAML::Key << "NextMesh" << YAML::Value << pending->mNextMesh;
            emitter << YAML::EndMap;
        }

        MKT_SERIALIZE_COMPONENT_IF_PRESENT( MeshComponent, "MeshComponent" );

        if ( root->HasComponent<MaterialComponent>() ) {
            const auto source{ root->GetComponent<MaterialComponent>().GetMaterial() };

            if ( const auto *physical{ dynamic_cast<const material::SurfaceMaterial *>( source.GetPtr() ) } ) {
                const auto [slot, added]{ materialIDs.try_emplace( physical, static_cast<core::u32>( materialIDs.size() ) ) };

                if ( added ) {
                    YAML::Node reference{};
                    reference["MaterialPath"] = materialFiles.Save( source ).GetC_Str();
                    materials.push_back( reference );
                }

                emitter << YAML::Key << "MaterialComponent" << YAML::Value << YAML::BeginMap;
                emitter << YAML::Key << "Reference" << YAML::Value << slot->second;
                emitter << YAML::EndMap;
            }
        }

        if ( root->HasComponent<SkyLightComponent>() ) {
            emitter << YAML::Key << "SkyLightComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<SkyLightComponent>(), emitter, materialFiles );
        }

        if ( root->HasComponent<SkyboxMaterialComponent>() ) {
            emitter << YAML::Key << "SkyboxMaterialComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<SkyboxMaterialComponent>(), emitter, materialFiles );
        }

        if ( root->HasComponent<PostProcessMaterialComponent>() ) {
            emitter << YAML::Key << "PostProcessMaterialComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<PostProcessMaterialComponent>(), emitter, materialFiles );
        }

        if ( root->HasComponent<PostProcessVolumeComponent>() ) {
            emitter << YAML::Key << "PostProcessVolumeComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<PostProcessVolumeComponent>(), emitter, materialFiles );
        }

        if ( root->HasComponent<AnimatorComponent>() ) {
            emitter << YAML::Key << "AnimatorComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<AnimatorComponent>(), emitter, scene.GetAnimation() );
        }
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( KeyframeAnimationComponent, "KeyframeAnimationComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( SkinnedMeshRenderer, "SkinnedMeshRenderer" );

        if ( root->HasComponent<LightComponent>() ) {
            auto light{ root->GetComponent<LightComponent>() };

            if ( preview && preview->IsPreviewing() ) {
                preview->RestoreLightProperties( light );
            }

            emitter << YAML::Key << "LightComponent" << YAML::Value;
            SerializeComponent( light, emitter );
        }

        MKT_SERIALIZE_COMPONENT_IF_PRESENT( AudioSourceComponent, "AudioSourceComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( VideoComponent, "VideoComponent" );

        if ( root->HasComponent<TextureRenderComponent>() ) {
            emitter << YAML::Key << "TextureRenderComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<TextureRenderComponent>(), emitter, scene );
        }

        MKT_SERIALIZE_COMPONENT_IF_PRESENT( AudioMixerComponent, "AudioMixerComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( AudioMixerGroupComponent, "AudioMixerGroupComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( AudioListenerComponent, "AudioListenerComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( particles::ParticleSimulatorComponent, "ParticleSimulatorComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( CloudInteractionComponent, "CloudInteractionComponent" );

        if ( root->HasComponent<CloudComponent>() ) {
            emitter << YAML::Key << "CloudComponent" << YAML::Value;
            SerializeVolumeComponent( root->GetComponent<CloudComponent>(), emitter, materialFiles );
        }
        if ( root->HasComponent<FogComponent>() ) {
            emitter << YAML::Key << "FogComponent" << YAML::Value;
            SerializeVolumeComponent( root->GetComponent<FogComponent>(), emitter, materialFiles );
        }

        if ( root->HasComponent<WaterRenderComponent>() ) {
            emitter << YAML::Key << "WaterRenderComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<WaterRenderComponent>(), emitter, materialFiles );
        }

        MKT_SERIALIZE_COMPONENT_IF_PRESENT( WaterSimulationComponent, "WaterSimulationComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( WaterInteractorComponent, "WaterInteractorComponent" );
        if ( root->HasComponent<LandscapeComponent>() ) {
            emitter << YAML::Key << "LandscapeComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<LandscapeComponent>(), emitter, materialFiles );
        }
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( CameraComponent, "CameraComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( BehaviourComponent, "Behaviours" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( SpriteRendererComponent, "SpriteRendererComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( TilemapComponent, "TilemapComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( DecalComponent, "DecalComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( ReflectionProbeComponent, "ReflectionProbeComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( SpringArmComponent, "SpringArmComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( CameraShakeSourceComponent, "CameraShakeSourceComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( UiDocumentComponent, "UiDocumentComponent" );

        if ( root->HasComponent<TextComponent>() ) {
            emitter << YAML::Key << "TextComponent" << YAML::Value;
            SerializeComponent( root->GetComponent<TextComponent>(), emitter, materialFiles );
        }

        MKT_SERIALIZE_COMPONENT_IF_PRESENT( CanvasComponent, "CanvasComponent" );

        MKT_SERIALIZE_COMPONENT_IF_PRESENT( VehicleComponent, "VehicleComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( VehicleWheelComponent, "VehicleWheelComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( BridgeSegmentComponent, "BridgeSegmentComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( RigidBodyComponent, "RigidBodyComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( BoxColliderComponent, "BoxColliderComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( SphereColliderComponent, "SphereColliderComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( CapsuleColliderComponent, "CapsuleColliderComponent" );
        MKT_SERIALIZE_COMPONENT_IF_PRESENT( MeshColliderComponent, "MeshColliderComponent" );

        SerializePhysicsComponents( *root, emitter );

        // I do not serialize the relationship component the hierarchy is stored explicitly by the nesting of the nodes in the YAML file.
        // So if an entity has children they will be nested under it in the YAML file and if it does not have children it will just be a leaf node.
        // Entity Unique ID is a runtime property that is established when it is created.
        emitter << YAML::Key << "Children" << YAML::Value << YAML::BeginSeq;

        for ( const auto &childID: root->GetComponent<RelationComponent>().GetChildren() ) {
            SerializeNode( emitter, scene.FindByID( childID ), scene, materialIDs, materials, materialFiles );
        }

        emitter << YAML::EndSeq;
        emitter << YAML::EndMap;
    }

    static auto GetAuthoredWorldTransform( const World &world, const Actor &actor ) -> core::float4x4 {
        core::float4x4 transform{ 1.0f };
        const Actor *current{ &actor };

        while ( current ) {
            const auto *preview{ current->HasComponent<KeyframeAnimationComponent>()
                ? &current->GetComponent<KeyframeAnimationComponent>() : nullptr };
            const auto local{ preview && preview->IsPreviewing() ? preview->GetRestTransform()
                : current->GetComponent<TransformComponent>().GetTransform() };
            transform = local * transform;
            const auto parent{ current->GetComponent<RelationComponent>().GetParent() };
            current = parent ? world.FindByID( *parent ) : nullptr;
        }

        return transform;
    }

    auto World::CaptureHierarchy( const Actor &root ) const -> ActorArchive {
        const auto rootID{ root.GetComponent<TagComponent>().GetGuid() };

        if ( FindByID( rootID ) != &root ) {
            MKT_THROW_INVALID_ARGUMENT( "Prefab root belongs to another world." );
        }

        // Like PackedScene/Flax's serialized object cache, keep records rather than
        // a second live simulation: https://docs.godotengine.org/en/stable/classes/class_packedscene.html
        // https://github.com/FlaxEngine/FlaxEngine/blob/master/Source/Engine/Level/Prefabs/Prefab.cpp
        ankerl::unordered_dense::set<core::u64> included{};
        eastl::vector<const Actor *> actors{ &root };

        for ( core::usize index{}; index < actors.size(); ++index ) {
            const auto *actor{ actors[index] };
            const auto id{ actor->GetComponent<TagComponent>().GetGuid() };

            if ( !included.insert( id ).second ) {
                continue;
            }

            if ( actor != &root && actor->HasComponent<PrefabInstanceComponent>() ) {
                MKT_THROW_RUNTIME_ERROR( "Unpack nested prefab instances before capturing this hierarchy." );
            }

            for ( const auto child: actor->GetComponent<RelationComponent>().GetChildren() ) {
                actors.push_back( FindByID( child ) );
            }

            if ( actor->HasComponent<GroupComponent>() ) {
                for ( const auto child: actor->GetComponent<GroupComponent>().GetChildren() ) {
                    actors.push_back( FindByID( child ) );
                }
            }
        }

        ActorArchive archive{};
        ActorMaterialFiles materialFiles{ archive.mMaterials };
        ActorMaterialIDs materialIDs{};
        YAML::Node materials{ YAML::NodeType::Sequence };
        YAML::Emitter emitter{};
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Version" << YAML::Value << kSceneDocumentVersion;
        emitter << YAML::Key << "Scene" << YAML::Value << root.GetComponent<TagComponent>().GetTag().c_str();
        emitter << YAML::Key << "PrefabRoot" << YAML::Value << rootID;
        emitter << YAML::Key << "Objects" << YAML::Value << YAML::BeginSeq;

        for ( const auto id: included ) {
            const auto *actor{ FindByID( id ) };
            const auto parent{ actor->GetComponent<RelationComponent>().GetParent().value_or( 0 ) };

            if ( actor == &root || !included.contains( parent ) ) {
                // Group members can be transform roots. Their logical ownership
                // remains in GroupComponent rather than inventing transform parents.
                SerializeNode( emitter, actor, *this, materialIDs, materials, materialFiles );
            }
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Materials" << YAML::Value << materials;
        emitter << YAML::EndMap;
        archive.mDocument = YAML::Load( emitter.c_str() );

        const auto stripRootLink = [&]( auto &&self, YAML::Node node ) -> void {
            if ( node["ID"].as<core::u64>() == rootID ) {
                node.remove( "PrefabInstanceComponent" );
            }

            for ( auto child: node["Children"] ) {
                self( self, child );
            }
        };

        for ( auto actor: archive.mDocument["Objects"] ) {
            stripRootLink( stripRootLink, actor );
        }

        // A group can own actors whose transform parents are elsewhere. A prefab
        // needs one physical root so placement and later runtime movement affect
        // the complete instance. Keep nested folders as organizational groups.
        YAML::Node rootNode{};
        eastl::vector<YAML::Node> detachedRoots{};

        for ( auto actor: archive.mDocument["Objects"] ) {
            if ( actor["ID"].as<core::u64>() == rootID ) {
                rootNode.reset( actor );
            }
            else {
                detachedRoots.push_back( actor );
            }
        }

        if ( root.HasComponent<GroupComponent>() ) {
            rootNode.remove( "GroupComponent" );
            rootNode["Type"] = core::as<core::i32>( ActorType::eEmpty );
        }

        if ( !detachedRoots.empty() ) {
            const auto rootWorld{ GetAuthoredWorldTransform( *this, root ) };

            if ( glm::determinant( rootWorld ) == 0.0f ) {
                MKT_THROW_INVALID_ARGUMENT( "A prefab containing detached group members needs an invertible root transform." );
            }

            const auto inverseRoot{ glm::inverse( rootWorld ) };

            for ( auto actor: detachedRoots ) {
                const auto *source{ FindByID( actor["ID"].as<core::u64>() ) };
                auto transform{ source->GetComponent<TransformComponent>() };
                transform.SetTransform( inverseRoot * GetAuthoredWorldTransform( *this, *source ) );
                YAML::Emitter local{};
                SerializeComponent( transform, local );
                actor["TransformComponent"] = YAML::Load( local.c_str() );
                rootNode["Children"].push_back( actor );
            }
        }

        YAML::Node objects{ YAML::NodeType::Sequence };
        objects.push_back( rootNode );
        archive.mDocument["Objects"] = objects;
        archive.RebuildMetadata();
        return archive;
    }

    auto World::CaptureCell( eastl::span<const core::u64> roots ) const -> ActorArchive {
        MKT_BEGIN_PROFILER();

        // The scene format, restricted to these hierarchies: LoadActorDocument reads it back.
        ActorArchive cell{};
        ActorMaterialFiles materialFiles{ cell.mMaterials };
        ActorMaterialIDs materialIDs{};
        YAML::Node materials{ YAML::NodeType::Sequence };
        YAML::Emitter emitter{};

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Version" << YAML::Value << kSceneDocumentVersion;
        emitter << YAML::Key << "Scene" << YAML::Value << GetName().data();
        emitter << YAML::Key << "Objects" << YAML::Value << YAML::BeginSeq;

        for ( const auto id: roots ) {
            SerializeNode( emitter, FindByID( id ), *this, materialIDs, materials, materialFiles );
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Materials" << YAML::Value << materials;
        emitter << YAML::EndMap;

        cell.mDocument = YAML::Load( emitter.c_str() );
        cell.mActorCount = roots.size();
        return cell;
    }

    auto World::LoadCell( const ActorArchive &cell ) -> eastl::vector<core::u64> {
        MKT_BEGIN_PROFILER();

        eastl::vector<core::u64> roots{};
        ( void )LoadActorDocument( cell.mDocument, cell.mSourcePath, &cell.mMaterials, ActorDocumentMode::eCell, nullptr, {}, &roots );
        return roots;
    }

    auto World::ReadSceneDocument( const filesystem::Path &path ) -> YAML::Node {
        MKT_BEGIN_PROFILER();

        if ( path.IsEmpty() || !std::filesystem::is_regular_file( path.GetPathTyped<std::filesystem::path>() ) ) {
            MKT_THROW_RUNTIME_ERROR( std::string{ "Scene file " } + path.GetC_Str() + " does not exist." );
        }

        // As Deserialize reads it, whole: a scene added at runtime has no cooked cells.
        constexpr core::usize kMaximumWorldBytes{ 1024ull * 1024 * 1024 };
        const auto file{ filesystem::FileHandle::New( path ) };
        auto document{ YAML::Load( file->GetDecodedContents( kMaximumWorldBytes ).c_str() ) };

        if ( document["RelativeAssetPaths"].as<bool>( false ) ) {
            ConvertSceneAssetPaths( document, path, false );
        }

        return document;
    }

    auto World::AddScene( const YAML::Node &document, const filesystem::Path &path, bool applySettings ) -> eastl::vector<core::u64> {
        MKT_BEGIN_PROFILER();

        if ( !document.IsMap() || !document["Objects"].IsSequence() ) {
            MKT_THROW_RUNTIME_ERROR( std::string{ path.GetC_Str() } + " is not a scene file." );
        }

        // Saved ids are kept, so references inside the scene hold; two scenes loaded together
        // must not share one ( the editor gives every actor a random 64-bit id ).
        const auto clash = [&]( auto &&self, const YAML::Node &objects ) -> core::u64 {
            for ( const auto &object: objects ) {
                if ( const auto id{ object["ID"].as<core::u64>( 0 ) }; id != 0 && FindByID( id ) ) {
                    return id;
                }

                if ( const auto children{ object["Children"] }; children && children.IsSequence() ) {
                    if ( const auto id{ self( self, children ) } ) {
                        return id;
                    }
                }
            }

            return 0;
        };

        if ( const auto id{ clash( clash, document["Objects"] ) } ) {
            MKT_THROW_RUNTIME_ERROR( std::string{ path.GetC_Str() } + " has actor " + std::to_string( id ) + ", which a loaded scene already has: two scenes loaded together need different actor ids." );
        }

        eastl::vector<core::u64> roots{};
        ( void )LoadActorDocument( document, path, nullptr, ActorDocumentMode::eCell, nullptr, {}, &roots );

        if ( applySettings ) {
            // As LoadActorDocument applies them when it replaces the scene, without the Clear,
            // which would end every behaviour session.
            const core::i32 environment{ document["EnvironmentLightingSource"].as<core::i32>( 0 ) };
            const core::i32 toneMapping{ document["ToneMapping"].as<core::i32>( 0 ) };

            if ( environment >= 0 && environment <= static_cast<core::i32>( EnvironmentLightingSource::eAtmosphere ) ) {
                SetEnvironmentLightingSource( core::as<EnvironmentLightingSource>( environment ) );
            }

            if ( toneMapping >= 0 && toneMapping < static_cast<core::i32>( renderer::ToneMapper::eCount ) ) {
                SetToneMapping( core::as<renderer::ToneMapper>( toneMapping ) );
            }

            SetAtmosphereSettings( DeserializeAtmosphere( document["Atmosphere"] ) );
            SetPartitionSettings( WorldPartitionSettings::Deserialize( document["WorldPartition"] ) );
            SetPhysicsSettings( DeserializePhysicsSettings( document["Physics"] ) );
            SetGameRules( DeserializeGameRules( document ) );
            SetName( document["Scene"].as<std::string>( "" ).c_str() );
        }

        return roots;
    }

    auto World::SetGameRules( const SceneGameRules &rules ) -> void {
        mGameRules = rules;
    }

    auto World::GetGameRules() const -> const SceneGameRules & {
        return mGameRules;
    }

    auto World::SetPartitionSettings( const WorldPartitionSettings &settings ) -> void {
        mPartitionSettings = settings;
        mPartitionSettings.Sanitize();
    }

    auto World::GetPartitionSettings() const -> const WorldPartitionSettings & {
        return mPartitionSettings;
    }

    auto World::GetPartition() -> WorldPartition & {
        return mPartition;
    }

    auto World::GetPartition() const -> const WorldPartition & {
        return mPartition;
    }

    auto World::SetCookedCellsEnabled( const bool enabled ) -> void {
        sCookedCellsEnabled.store( enabled, std::memory_order_relaxed );
    }

    auto World::GetCookedCells() const -> const eastl::optional<CookedCells> & {
        return mCookedCells;
    }

    auto World::InstantiateHierarchy( const ActorArchive &archive, Actor *parent,
        const eastl::optional<core::float4x4> &rootTransform ) -> Actor * {
        if ( parent && FindByID( parent->GetComponent<TagComponent>().GetGuid() ) != parent ) {
            MKT_THROW_INVALID_ARGUMENT( "Prefab parent belongs to another world." );
        }

        // Validate mutable archive data at the public boundary before touching the world.
        auto checked{ archive };
        checked.RebuildMetadata();
        auto document{ YAML::Clone( archive.mDocument ) };
        document["PrefabRoot"] = checked.mRootActorID;
        return LoadActorDocument( document, archive.mSourcePath, &archive.mMaterials, ActorDocumentMode::ePrefab, parent, rootTransform );
    }

    auto ActorArchive::GetStorageDocument( const filesystem::Path &filename ) const -> YAML::Node {
        auto document{ YAML::Clone( mDocument ) };
        ActorMaterialFiles materials{ filename, true };
        const auto resolve = [&]( auto &&self, YAML::Node node ) -> void {
            if ( node.IsMap() ) {
                for ( const auto &entry: node ) {
                    const auto key{ entry.first.as<std::string>() };

                    if ( key == "MaterialPath" ) {
                        const auto text{ entry.second.as<std::string>() };

                        if ( text.starts_with( "@material:" ) ) {
                            const auto index{ std::stoull( text.substr( 10 ) ) };

                            if ( index >= mMaterials.size() ) {
                                MKT_THROW_RUNTIME_ERROR( "Missing retained prefab material." );
                            }

                            node[key] = materials.Save( mMaterials[index] ).GetC_Str();
                        }
                    }
                    else {
                        self( self, entry.second );
                    }
                }
            }
            else if ( node.IsSequence() ) {
                for ( auto entry: node ) {
                    self( self, entry );
                }
            }
        };

        resolve( resolve, document );
        World::ConvertSceneAssetPaths( document, filename, true );
        document["RelativeAssetPaths"] = true;
        return document;
    }

    static auto OnSkyboxMaterialAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();
        auto &sbComponent{ reg.get<SkyboxMaterialComponent>( e ) };
        sbComponent.SetMaterial( asset::AssetRegistryService::Get()->CreateMaterial( material::SkyboxMaterialDescription{} ) );
    }

    static auto OnMeshRendererAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !reg.any_of<MaterialComponent>( e ) ) {
            reg.emplace<MaterialComponent>( e );
        }

        MaterialComponent &materialComponent{ reg.get<MaterialComponent>( e ) };

        if ( materialComponent.HasMaterial() ) {
            return;
        }

        MeshComponent &meshComponent{ reg.get<MeshComponent>( e ) };

        if ( const asset::MeshNode *meshNode{ meshComponent.GetMesh() } ) {
            // Material is internal as it comes from the mesh itself
            // these kind of materials do not need to be serialized
            materialComponent.SetIsInternal( true );
            materialComponent.SetMaterial( asset::AssetRegistryService::Get()->CreateMaterial( meshNode->GetProperties() ) );
        }
        else {
            materialComponent.SetIsInternal( false );
            materialComponent.SetMaterial( asset::AssetRegistryService::Get()->CreateMaterial( material::SurfaceMaterialDescription{} ) );
        }
    }

    static auto OnAudioListenerAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();
        auto &transformComponent{ reg.get<TransformComponent>( e ) };
        auto &listenerComponent{ reg.get<AudioListenerComponent>( e ) };
        listenerComponent.SetListener( audio::AudioService::Get()->CreateListener( transformComponent.GetTranslation() ) );
    }

    static auto OnAudioListenerRemoved( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();
        audio::AudioService::Get()->ReleaseListener( reg.get<AudioListenerComponent>( e ).GetListenerPtr() );
    }

    auto World::OnAnimatorRemoved( entt::registry &reg, entt::entity entity ) -> void {
        MKT_BEGIN_PROFILER();
        // The owning component controls the animator lifetime, including scene
        // unload and failed Play deserialization, not only the Stop button.
        mAnimation.Destroy( reg.get<AnimatorComponent>( entity ).GetAnimatorID() );
    }

    auto World::ConvertSceneAssetPaths( YAML::Node node, const filesystem::Path &sceneFile, bool relative ) -> void {
        MKT_BEGIN_PROFILER();
        const auto directory{ std::filesystem::absolute( sceneFile.GetPathTyped<std::filesystem::path>() ).parent_path() };

        // Paths are relative to the scene file, never the process working directory.
        // Moving a whole project therefore preserves its asset references.
        core::usize visited{};
        const auto visit = [&]( auto &&self, YAML::Node value, core::u32 depth ) -> void {
            // A saved 80^3 instancing demo contains over a million YAML values.
            // Keep the nesting guard while allowing the complete stress scene.
            if ( depth > 256 || ++visited > 16000000 ) {
                MKT_THROW_RUNTIME_ERROR( "Scene document is too deeply nested or too large." );
            }

            if ( value.IsSequence() ) {
                for ( auto child: value ) {
                    self( self, child, depth + 1 );
                }
            }
            else if ( value.IsMap() ) {
                for ( auto entry: value ) {
                    const auto key{ entry.first.as<std::string>() };
                    const eastl::string_view name{ key.c_str() };

                    if ( name == "MaterialPath" || name == "ModelPath" || name == "AnimationPath" ||
                         name == "FontPath" || name == "ClipPath" || name == "ScriptPath" ||
                         name == "TexturePath" || name == "SkeletonPath" || name == "HeightmapPath" || name == "PrefabPath" || name == "GroomPath" ||
                         name == "DecalPath" || name == "BaseColorPath" || name == "NormalPath" || name == "OrmPath" || name == "EmissionPath" ||
                         name == "SheetPath" || name == "DecalMaterialPath" || name == "VideoMaterialPath" ) {
                        const auto text{ entry.second.as<std::string>( "" ) };

                        if ( text.empty() || text.starts_with( "@material:" ) ) {
                            continue;
                        }

                        auto path{ std::filesystem::u8path( text ) };

                        if ( relative ) {
                            path = std::filesystem::absolute( path ).lexically_normal();
                            const auto local{ path.lexically_relative( directory ) };

                            if ( !local.empty() ) {
                                path = local;
                            }
                        }
                        else if ( path.is_relative() ) {
                            path = ( directory / path ).lexically_normal();
                        }

                        const auto utf8{ path.generic_u8string() };
                        value[key] = std::string{ reinterpret_cast<const char *>( utf8.data() ), utf8.size() };
                    }
                    else {
                        self( self, entry.second, depth + 1 );
                    }
                }
            }
        };

        visit( visit, node, 0 );
    }

    auto World::SetCompressionEnabled( bool enabled ) -> void {
        mCompressionEnabled = enabled;
    }

    auto World::IsCompressionEnabled() const -> bool {
        return mCompressionEnabled;
    }

    auto World::GetSavePath( const filesystem::Path &filename ) const -> filesystem::Path {
        if ( filename.IsEmpty() ) {
            MKT_THROW_INVALID_ARGUMENT( "Cannot save a scene to an empty path." );
        }

        auto native{ filename.GetPathTyped<std::filesystem::path>() };

        if ( filename.GetNormalizedExtension() == "zst" ) {
            native.replace_extension();
        }

        native.replace_extension( ".mktscn" );

        if ( mCompressionEnabled ) {
            native += ".zst";
        }

        return filesystem::Path{ native };
    }

    auto World::Serialize( const filesystem::Path &filename ) const -> void {
        MKT_BEGIN_PROFILER();
        Serialize( filesystem::FileService::Get()->CreateNewFile( GetSavePath( filename ) ) );
    }

    auto World::SerializeText( const filesystem::Path &filename, bool copyMaterials ) const -> eastl::string {
        MKT_BEGIN_PROFILER();
        YAML::Emitter emitter{};
        ActorMaterialIDs materialIDs{};
        ActorMaterialFiles materialFiles{ filename, copyMaterials };
        YAML::Node materials{ YAML::NodeType::Sequence };

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Version" << YAML::Value << kSceneDocumentVersion;

        emitter << YAML::Key << "Scene" << YAML::Value << GetName().data();
        emitter << YAML::Key << "EnvironmentLightingSource" << YAML::Value << static_cast<core::i32>( mEnvironmentLightingSource );
        emitter << YAML::Key << "Atmosphere" << YAML::Value;
        SerializeAtmosphere( emitter, mAtmosphereSettings );
        emitter << YAML::Key << "ToneMapping" << YAML::Value << static_cast<core::i32>( mToneMapping );
        emitter << YAML::Key << "WorldPartition" << YAML::Value;
        mPartitionSettings.Serialize( emitter );
        emitter << YAML::Key << "Physics" << YAML::Value;
        SerializePhysicsSettings( emitter, mPhysicsSettings );
        SerializeGameClass( emitter, "GameMode", mGameRules.mGameMode );
        SerializeGameClass( emitter, "GameState", mGameRules.mGameState );
        emitter << YAML::Key << "Objects" << YAML::Value << YAML::BeginSeq;

        for ( const auto &root: mRootEntities ) {
            SerializeNode( emitter, root, *this, materialIDs, materials, materialFiles );
        }

        emitter << YAML::EndSeq;
        emitter << YAML::Key << "Materials" << YAML::Value << materials;
        emitter << YAML::EndMap;

        auto document{ YAML::Load( emitter.c_str() ) };
        ConvertSceneAssetPaths( document, filename, true );
        document["RelativeAssetPaths"] = true;
        YAML::Emitter output;
        output << document;
        return eastl::string{ output.c_str() };
    }

    auto World::Serialize( filesystem::FileHandle file ) const -> void {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "No scene file selected." );
        }

        const auto target{ GetSavePath( file->GetPath() ) };

        if ( target != file->GetPath() ) {
            Serialize( target );
            return;
        }

        file->Write( SerializeText( target ), mCompressionEnabled ? filesystem::FileCompression::eZstd : filesystem::FileCompression::eNone );
    }

    auto World::Deserialize( filesystem::FileHandle file ) -> void {
        MKT_BEGIN_PROFILER();

        if ( file.IsEmpty() ) {
            return;
        }

        constexpr core::usize kMaximumWorldBytes{ 1024ull * 1024 * 1024 };
        auto data{ YAML::Load( file->GetDecodedContents( kMaximumWorldBytes ).c_str() ) };

        // With a current cook, the streamed hierarchies stay in their cell files until a
        // streaming source comes near ( WorldPartition::Build, Update ).
        mCookedCells.reset();

        if ( sCookedCellsEnabled.load( std::memory_order_relaxed ) && WorldPartitionSettings::Deserialize( data["WorldPartition"] ).mEnabled ) {
            if ( auto cooked{ WorldPartition::ReadCooked( file->GetPath(), WorldPartition::GetSignature( data ) ) } ) {
                ankerl::unordered_dense::set<core::u64> streamed{};

                for ( const auto &cell: cooked->mCells ) {
                    streamed.insert( cell.mRoots.begin(), cell.mRoots.end() );
                }

                YAML::Node kept{ YAML::NodeType::Sequence };

                for ( const auto &record: data["Objects"] ) {
                    if ( !streamed.contains( record["ID"].as<core::u64>( 0 ) ) ) {
                        kept.push_back( record );
                    }
                }

                data["Objects"] = kept;
                mCookedCells = eastl::move( cooked );
            }
        }

        if ( data["RelativeAssetPaths"].as<bool>( false ) ) {
            ConvertSceneAssetPaths( data, file->GetPath(), false );
        }

        ( void )LoadActorDocument( data, file->GetPath(), nullptr, ActorDocumentMode::eReplace );
        SetCompressionEnabled( file->GetCompression() == filesystem::FileCompression::eZstd );
    }

    auto World::LoadActorDocument( const YAML::Node &data, const filesystem::Path &sourcePath,
        const eastl::vector<material::MaterialHandle> *retainedMaterials, ActorDocumentMode mode,
        Actor *parent, const eastl::optional<core::float4x4> &rootTransform, eastl::vector<core::u64> *createdRoots ) -> Actor * {
        MKT_BEGIN_PROFILER();

        // Prefabs and cells join the live scene; only a replace clears it.
        const bool append{ mode != ActorDocumentMode::eReplace };

        // A scene or cell keeps its saved entity IDs, so a Play snapshot or a reload resolves
        // the same actors ( editor selection, cell references ). A prefab can be placed many
        // times, so its actors take fresh IDs. Files older than version 5 store no IDs.
        const bool keepFileIDs{ mode != ActorDocumentMode::ePrefab };

        // A cell keeps references to actors loaded outside it ( always-loaded actors, other
        // cells ); anything else outside the document is gone, as for prefabs.
        const auto external = [&]( core::u64 id ) -> core::u64 {
            return mode == ActorDocumentMode::eCell && id != 0 && FindByID( id ) ? id : 0;
        };

        if ( mLoadingActorArchive ) {
            MKT_THROW_RUNTIME_ERROR( "Actor archives cannot be instantiated recursively during reconstruction." );
        }

        eastl::vector<core::u64> createdActors{};
        eastl::vector<core::u64> registeredAnimators{};
        auto &scene{ *this };
        struct Record {
            YAML::Node mPhysicsNode{};
            core::u64 mFileID{};
            eastl::vector<core::u64> mGroupMembers{};
            core::i32 mParent{ -1 };
            ActorType mType{ ActorType::eEmpty };
            eastl::string mName;
            eastl::string mActorTag{};
            core::u32 mLayer{ kDefaultLayer };
            bool mActive{ true };
            bool mStatic{};
            TransformComponent mTransform{};
            asset::ModelHandle mModel{};
            core::i32 mMeshIndex{};
            filesystem::Path mStreamingModelPath{};
            core::usize mNextStreamedMesh{};

            eastl::optional<TextComponent> mText{};
            eastl::optional<CanvasComponent> mCanvas{};
            eastl::optional<LightComponent> mLight{};
            eastl::optional<SkyLightComponent> mSkyLight{};
            eastl::optional<BoxColliderComponent> mBox{};
            eastl::optional<AudioSourceComponent> mAudio{};
            eastl::optional<VideoComponent> mVideo{};
            eastl::optional<TextureRenderComponent> mTextureRender{};
            core::u64 mTextureRenderCameraEntityID{};
            eastl::optional<AudioMixerComponent> mAudioMixer{};
            eastl::optional<AudioMixerGroupComponent> mAudioGroup{};
            eastl::optional<MeshColliderComponent> mMesh{};
            eastl::optional<VehicleComponent> mVehicle{};
            eastl::optional<VehicleWheelComponent> mVehicleWheel{};
            eastl::optional<BridgeSegmentComponent> mBridgeSegment{};
            eastl::optional<RigidBodyComponent> mRigidBody{};
            eastl::optional<SphereColliderComponent> mSphere{};
            eastl::optional<AudioListenerComponent> mListener{};
            particles::ParticleSimulationMode mParticleSimulationMode{ particles::ParticleSimulationMode::eCpu };
            particles::ParticleEffectHandle mParticleEffect{};
            eastl::vector<particles::ParticleParameterOverride> mParticleParameters{};
            core::u64 mParticleMeshSource{};
            eastl::optional<CloudComponent> mCloud{};
            eastl::optional<CloudInteractionComponent> mCloudInteraction{};
            eastl::optional<FogComponent> mFog{};
            eastl::optional<WaterRenderComponent> mWaterRender{};
            eastl::optional<WaterSimulationComponent> mWaterSimulation{};
            eastl::optional<WaterInteractorComponent> mWaterInteractor{};
            eastl::optional<LandscapeComponent> mLandscape{};
            eastl::optional<CapsuleColliderComponent> mCapsule{};
            eastl::optional<DepthOfFieldSettings> mCameraDepthOfField{};
            eastl::optional<VignetteSettings> mCameraVignette{};
            FilmGrainSettings mCameraFilmGrain{};
            AutoExposureSettings mCameraAutoExposure{ kCameraAutoExposure };
            eastl::optional<PostProcessVolumeSettings> mPostProcessVolume{};
            material::MaterialHandle mVolumeMaterial{};
            core::u64 mVolumeSceneMaterialID{};

            eastl::optional<BehaviourComponent> mBehaviours{};
            eastl::optional<SpriteRendererComponent> mSprite{};
            eastl::optional<TilemapComponent> mTilemap{};
            eastl::optional<DecalComponent> mDecal{};
            eastl::optional<ReflectionProbeComponent> mReflectionProbe{};
            eastl::optional<SpringArmComponent> mSpringArm{};
            eastl::optional<CameraShakeSourceComponent> mCameraShakeSource{};
            eastl::optional<UiDocumentComponent> mUiDocument{};
            core::u32 mDecalLayers{ MeshComponent::kDecalLayersAutomatic };
            MeshComponent::DecalMeshMode mDecalMeshMode{ MeshComponent::DecalMeshMode::eNone };
            core::u32 mDecalMeshChannels{ kDecalChannelAll };

            YAML::Node mCameraNode{};
            material::MaterialHandle mMaterial{};
            material::MaterialHandle mPostProcessMaterial{};
            core::u64 mPostProcessCameraEntityID{};
            YAML::Node mAnimatorNode{};

            asset::ModelHandle mAnimatorModel{};
            material::MaterialHandle mSkybox{};

            core::u64 mSkinAnimatorID{};
            eastl::optional<animation::AnimationController> mController{};
            eastl::optional<animation::KeyframeClip> mKeyframeClip{};
        };

        try {
            if ( !data.IsMap() || !data["Scene"] || !data["Objects"].IsSequence() ) {
                MKT_THROW_RUNTIME_ERROR( "Scene requires Scene and Objects fields." );
            }

            const int version{ data["Version"].as<int>( 1 ) };

            if ( version < 1 || version > 5 ) {
                MKT_THROW_RUNTIME_ERROR( "Unsupported scene version." );
            }

            ActorMaterialFiles materialFiles{ sourcePath };
            materialFiles.SetRetainedMaterials( retainedMaterials );
            materialFiles.SetSharedMaterialAssets( append );
            eastl::vector<material::MaterialHandle> materials{};

            if ( version >= 2 ) {
                const auto table{ data["Materials"] };

                if ( !table.IsSequence() ) {
                    MKT_THROW_RUNTIME_ERROR( "Scene requires a material table." );
                }

                materials.reserve( table.size() );

                for ( const auto &entry: table ) {
                    if ( !entry.IsMap() ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid scene material definition." );
                    }

                    auto source{ version >= 3
                                     ? materialFiles.Load( entry )
                                     : materialFiles.ImportLegacy( entry, "SurfaceMaterial" ) };

                    if ( !dynamic_cast<material::SurfaceMaterial *>( source.GetPtr() ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Mesh component requires a surface material." );
                    }

                    materials.push_back( source );
                }
            }

            const auto name = data["Scene"].as<std::string>();
            const core::i32 environmentSource{
                data["EnvironmentLightingSource"] ? data["EnvironmentLightingSource"].as<core::i32>() : 0
            };
            const auto atmosphereSettings{ DeserializeAtmosphere( data["Atmosphere"] ) };
            // Older scene files keep the established ACES default. Validate
            // before Clear(), so malformed settings cannot discard this scene.
            const core::i32 toneMapping{ data["ToneMapping"] ? data["ToneMapping"].as<core::i32>() : 0 };

            if ( toneMapping < 0 || toneMapping >= static_cast<core::i32>( renderer::ToneMapper::eCount ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid scene tone-mapping operator" );
            }

            if ( environmentSource < 0 || environmentSource > static_cast<core::i32>(
                                                                  EnvironmentLightingSource::eAtmosphere ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid environment lighting source." );
            }

            eastl::vector<Record> records{};
            auto parse = [&]( auto &&self, const YAML::Node &object, int parent, int depth ) -> void {
                if ( depth == 129 || records.size() == 100000 ) {
                    MKT_CORE_LOGGER_WARN( "Scene hierarchy is too large." );
                }

                Record record{
                    .mParent = parent
                };
                record.mPhysicsNode = object;

                if ( version >= 5 ) {
                    record.mFileID = object["ID"].as<core::u64>();

                    if ( record.mFileID == 0 ) {
                        MKT_THROW_RUNTIME_ERROR( "Entity ID must be nonzero." );
                    }
                }

                const auto tag{ object["TagComponent"] };
                record.mName = tag["Name"].as<std::string>().c_str();

                if ( tag["Visibility"] ) {
                    record.mActive = tag["Visibility"].as<bool>();
                }

                record.mStatic = tag["Static"].as<bool>( false );
                record.mActorTag = tag["Tag"].as<std::string>( "" ).c_str();
                record.mLayer = tag["Layer"].as<core::u32>( kDefaultLayer );

                if ( object["Type"] ) {
                    // Preserve the numeric IDs used by existing scene files.
                    const auto type{ object["Type"].as<int>() };

                    if ( type < 0 || type >= static_cast<int>( ActorType::eCount ) ) {
                        MKT_THROW_RUNTIME_ERROR(
                            string::Format( "Invalid entity type {} for '{}'.", type, record.mName ) );
                    }

                    record.mType = core::as<ActorType>( type );
                }

                if ( const auto group{ object["GroupComponent"] } ) {
                    if ( record.mType != ActorType::eGrouping || !group["Members"].IsSequence() || version < 5 ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid group component." );
                    }

                    for ( const auto &member: group["Members"] ) {
                        record.mGroupMembers.push_back( member.as<core::u64>() );
                    }
                }

                if ( const auto transform = object["TransformComponent"] ) {
                    if ( const auto matrix{ transform["Local Transform"] } ) {
                        const auto local{ matrix.as<core::float4x4>() };

                        if ( local[0][3] != 0.0f || local[1][3] != 0.0f || local[2][3] != 0.0f || local[3][3] != 1.0f ) {
                            MKT_THROW_RUNTIME_ERROR( "Local transforms must be affine." );
                        }

                        record.mTransform.SetTransform( local );

                        // The matrix holds a float translation; the position keeps the double one.
                        if ( const auto position{ transform["Position"] } ) {
                            record.mTransform.SetTranslation( position.as<core::double3>() );
                        }
                    }
                    else {
                        // Legacy files store editable fields only. Do not guess their
                        // units or use the possibly stale world-transform cache.
                        record.mTransform.SetTranslation( ReadPhysicsVector( transform["Position"] ) );
                        record.mTransform.SetRotation( ReadPhysicsVector( transform["Rotation"] ) );
                        record.mTransform.SetScale( ReadPhysicsVector( transform["Scale"] ) );
                    }

                    if ( transform["Uniform Scale"] ) {
                        record.mTransform.SetUniformSale( transform["Uniform Scale"].as<bool>() );
                    }
                }

                if ( const auto pending{ object["StreamedModelComponent"] } ) {
                    record.mStreamingModelPath = filesystem::Path{ pending["ModelPath"].as<std::string>().c_str() };
                    record.mNextStreamedMesh = pending["NextMesh"].as<core::usize>( 0 );
                }

                if ( const auto mesh = object["MeshComponent"] ) {
                    const auto path = mesh["ModelPath"].as<std::string>();
                    record.mMeshIndex = mesh["MeshIndex"].as<int>();
                    record.mDecalLayers = mesh["DecalLayers"].as<core::u32>( MeshComponent::kDecalLayersAutomatic );
                    // DecalMesh: true was the blended mesh decal before the modes.
                    const auto legacyMode{ mesh["DecalMesh"].as<bool>( false ) ? MeshComponent::DecalMeshMode::eBlended : MeshComponent::DecalMeshMode::eNone };
                    const auto mode{ mesh["DecalMeshMode"].as<core::u32>( static_cast<core::u32>( legacyMode ) ) };
                    record.mDecalMeshMode = static_cast<MeshComponent::DecalMeshMode>( std::min( mode, static_cast<core::u32>( MeshComponent::DecalMeshMode::eBuffer ) ) );
                    record.mDecalMeshChannels = mesh["DecalMeshChannels"].as<core::u32>( kDecalChannelAll );

                    if ( !path.empty() ) {
                        record.mModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{
                            path.c_str() } ).Get();

                        if ( record.mModel.IsEmpty() || record.mMeshIndex < 0 || static_cast<core::usize>( record.mMeshIndex ) >= record.mModel->GetMeshNodeCount() ) {
                            MKT_THROW_RUNTIME_ERROR( "Scene mesh could not be loaded." );
                        }
                    }
                }

                // A missing key on a const YAML node is an invalid handle.
                // Assigning that handle throws; entities without optional
                // material/animator components must retain the empty defaults.
                if ( const auto materialNode{ object["MaterialComponent"] } ) {
                    if ( version >= 2 ) {
                        const auto reference{ materialNode["Reference"].as<core::u32>() };

                        if ( reference >= materials.size() ) {
                            MKT_THROW_RUNTIME_ERROR( "Scene references a missing material." );
                        }

                        record.mMaterial = materials[reference];
                    }
                    else if ( materialNode.size() ) {
                        // Legacy inline materials are independent: matching
                        // values alone do not establish shared authoring intent.
                        record.mMaterial = materialFiles.ImportLegacy( materialNode, "SurfaceMaterial" );
                    }
                }

                if ( const auto interaction{ object["CloudInteractionComponent"] } ) {
                    auto &result{ record.mCloudInteraction.emplace() };
                    result.SetEnabled( interaction["Enabled"].as<bool>( true ) );
                    result.SetShape( core::as<renderer::CloudInteractionShape>( interaction["Shape"].as<core::u32>( 0 ) ) );
                    if ( interaction["Dimensions"] ) {
                        result.SetDimensions( interaction["Dimensions"].as<core::float3>() );
                    }
                    result.SetStrength( interaction["Strength"].as<float>( 1 ) );
                    result.SetFeather( interaction["Feather"].as<float>( .2f ) );
                }
                if ( const auto cloud{ object["CloudComponent"] } ) {
                    record.mCloud = ReadVolumeComponent<CloudComponent>( cloud, materialFiles );
                }
                if ( const auto fog{ object["FogComponent"] } ) {
                    record.mFog = ReadVolumeComponent<FogComponent>( fog, materialFiles );
                }

                if ( const auto postProcess{ object["PostProcessMaterialComponent"] } ) {
                    record.mPostProcessMaterial = materialFiles.Load( postProcess );
                    record.mPostProcessCameraEntityID = postProcess["CameraEntityID"].as<core::u64>( 0 );

                    if ( !dynamic_cast<material::PostProcessMaterial *>( record.mPostProcessMaterial.GetPtr() ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Post-process component requires a post-process material." );
                    }
                }

                if ( const auto volume{ object["PostProcessVolumeComponent"] } ) {
                    record.mPostProcessVolume = DeserializePostProcessVolume( volume );
                    record.mVolumeSceneMaterialID = volume["SceneMaterialEntityID"].as<core::u64>( 0 );
                    if ( volume["MaterialPath"] ) {
                        record.mVolumeMaterial = materialFiles.Load( volume );
                        if ( !dynamic_cast<material::PostProcessMaterial *>( record.mVolumeMaterial.GetPtr() ) ) {
                            MKT_THROW_RUNTIME_ERROR( "Post-process volumes require a post-process material." );
                        }
                    }
                }

                if ( const auto properties{ object["SkyLightComponent"] } ) {
                    auto &sky{ record.mSkyLight.emplace() };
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
                }

                if ( const auto skybox{ object["SkyboxMaterialComponent"] }; skybox && skybox.size() ) {
                    if ( version >= 3 ) {
                        record.mSkybox = materialFiles.Load( skybox );
                    }
                    else {
                        auto properties{ YAML::Clone( skybox ) };
                        properties["SkyboxType"] = skybox["Type"].as<core::i32>( 1 );
                        record.mSkybox = materialFiles.ImportLegacy( properties, "SkyboxMaterial" );
                    }

                    if ( !dynamic_cast<material::SkyboxMaterial *>( record.mSkybox.GetPtr() ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Skybox component requires a skybox material." );
                    }
                }

                if ( const auto animatorNode{ object["AnimatorComponent"] } ) {
                    record.mAnimatorNode = animatorNode;
                }

                if ( const auto node{ record.mAnimatorNode }; node && node["ModelPath"] ) {
                    record.mAnimatorModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{
                        node["ModelPath"].as<std::string>().c_str() } ).Get();

                    if ( record.mAnimatorModel.IsEmpty() ) {
                        MKT_THROW_RUNTIME_ERROR( "Animator model could not be loaded." );
                    }

                    if ( node["Controller"] ) {
                        eastl::string error;
                        auto &controller{ record.mController.emplace() };

                        if ( !controller.DecodeController( nlohmann::json::parse( node["Controller"].as<std::string>() ), error ) ) {
                            MKT_THROW_RUNTIME_ERROR( error.c_str() );
                        }
                    }
                }

                if ( const auto node{ object["SkinnedMeshRenderer"] } ) {
                    record.mSkinAnimatorID = node["AnimatorID"].as<core::u64>();
                }

                if ( const auto cameraNode{ object["CameraComponent"] } ) {
                    record.mCameraNode = cameraNode;
                    const core::f32 nearPlane{ cameraNode["Near"].as<core::f32>( 0.1f ) };
                    const core::f32 farPlane{ cameraNode["Far"].as<core::f32>( 1000 ) };

                    const bool orthographic{ cameraNode["Projection"].as<core::i32>( 1 ) == 0 };

                    if ( nearPlane < 0 || ( !orthographic && nearPlane == 0 ) || farPlane <= nearPlane ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid camera depth range." );
                    }

                    auto &settings{ record.mCameraDepthOfField.emplace() };

                    if ( const auto grain{ cameraNode["FilmGrain"] } ) {
                        record.mCameraFilmGrain = material::DeserializeFilmGrain( grain );
                    }

                    // A camera saved before auto exposure was the default meters as new cameras do.
                    record.mCameraAutoExposure = cameraNode["AutoExposure"] ? DeserializeAutoExposure( cameraNode["AutoExposure"] ) : kCameraAutoExposure;

                    if ( const auto depthOfField{ cameraNode["DepthOfField"] } ) {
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
                    }

                    auto &vignetteSettings{ record.mCameraVignette.emplace() };

                    if ( const auto vignette{ cameraNode["Vignette"] } ) {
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
                            vignetteSettings.mColor = ReadPhysicsVector( color );
                        }

                        vignetteSettings.mAspectCorrect = vignette["AspectCorrect"].as<bool>( vignetteSettings.mAspectCorrect );
                    }
                }

                if ( const auto node = object["VehicleComponent"] ) {
                    VehicleComponent vehicle{};
                    vehicle.mHalfTrack = node["HalfTrack"].as<core::f32>( vehicle.mHalfTrack );
                    vehicle.mHalfWheelbase = node["HalfWheelbase"].as<core::f32>( vehicle.mHalfWheelbase );
                    vehicle.mWheelRadius = node["WheelRadius"].as<core::f32>( vehicle.mWheelRadius );
                    vehicle.mWheelWidth = node["WheelWidth"].as<core::f32>( vehicle.mWheelWidth );
                    vehicle.mSuspensionMin = node["SuspensionMin"].as<core::f32>( vehicle.mSuspensionMin );
                    vehicle.mSuspensionMax = node["SuspensionMax"].as<core::f32>( vehicle.mSuspensionMax );
                    vehicle.mMaxSteerDegrees = node["MaxSteerDegrees"].as<core::f32>( vehicle.mMaxSteerDegrees );
                    vehicle.mEngineTorque = node["EngineTorque"].as<core::f32>( vehicle.mEngineTorque );
                    vehicle.mWheelAnchorHeight = node["WheelAnchorHeight"].as<core::f32>( vehicle.mWheelAnchorHeight );
                    vehicle.mCenterOfMassOffsetY = node["CenterOfMassOffsetY"].as<core::f32>(
                        vehicle.mCenterOfMassOffsetY );
                    vehicle.mSuspensionFrequency = node["SuspensionFrequency"].as<core::f32>(
                        vehicle.mSuspensionFrequency );
                    vehicle.mSuspensionDamping = node["SuspensionDamping"].as<core::f32>( vehicle.mSuspensionDamping );
                    vehicle.mMaxPitchRollDegrees = node["MaxPitchRollDegrees"].as<core::f32>(
                        vehicle.mMaxPitchRollDegrees );
                    vehicle.mLongitudinalImpulseScale = node["LongitudinalImpulseScale"].as<core::f32>(
                        vehicle.mLongitudinalImpulseScale );
                    vehicle.mFourWheelDrive = node["FourWheelDrive"].as<bool>( vehicle.mFourWheelDrive );
                    vehicle.mCylinderWheelCast = node["CylinderWheelCast"].as<bool>( vehicle.mCylinderWheelCast );
                    DeserializeVehicleDetails( vehicle, node );

                    if ( !vehicle.IsValid() ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid vehicle settings." );
                    }

                    record.mVehicle = vehicle;
                }

                if ( const auto node = object["BridgeSegmentComponent"] ) {
                    record.mBridgeSegment = BridgeSegmentComponent{ node["Index"].as<core::u32>() };
                }

                if ( const auto node = object["VehicleWheelComponent"] ) {
                    VehicleWheelComponent wheel{};
                    wheel.mIndex = node["Index"].as<core::u32>();
                    wheel.mFollowSpin = node["FollowSpin"].as<bool>( true );
                    const auto matrix{ node["VisualCorrection"] };

                    if ( !matrix.IsSequence() || matrix.size() != 16 ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid vehicle wheel binding." );
                    }

                    for ( core::u32 column{}; column < 4; ++column ) {
                        for ( core::u32 row{}; row < 4; ++row ) {
                            const core::f32 value{ matrix[column * 4 + row].as<core::f32>() };
                            wheel.mVisualCorrection[column][row] = value;
                        }
                    }

                    record.mVehicleWheel = wheel;
                }

                if ( const auto node = object["RigidBodyComponent"] ) {
                    record.mRigidBody = DeserializeRigidBody( node );
                }

                if ( const auto node = object["BoxColliderComponent"] ) {
                    record.mBox = DeserializeCollider<BoxColliderComponent>( node );
                }

                if ( const auto node = object["SphereColliderComponent"] ) {
                    record.mSphere = DeserializeCollider<SphereColliderComponent>( node );
                }

                if ( const auto node = object["CapsuleColliderComponent"] ) {
                    record.mCapsule = DeserializeCollider<CapsuleColliderComponent>( node );
                }

                if ( const auto node = object["MeshColliderComponent"] ) {
                    record.mMesh = DeserializeCollider<MeshColliderComponent>( node );
                }

                if ( int( record.mBox.has_value() ) + int( record.mSphere.has_value() ) + int( record.mCapsule.has_value() ) +
                         int( record.mMesh.has_value() ) >
                     1 ) {
                    MKT_THROW_RUNTIME_ERROR( "Each entity can have only one collider." );
                }

                if ( const auto text = object["TextComponent"] ) {
                    record.mText.emplace( text["Contents"].as<std::string>().c_str(), text["Size"].as<float>(),
                        text["Spacing"].as<float>(), text["IsWorldText"].as<bool>() );

                    if ( text["WorldSize"] ) {
                        record.mText->SetSize( text["WorldSize"].as<float>(), true );
                    }

                    if ( text["ScreenSize"] ) {
                        record.mText->SetSize( text["ScreenSize"].as<float>(), false );
                    }

                    if ( text["WorldSpacing"] ) {
                        record.mText->SetSpacing( text["WorldSpacing"].as<float>(), true );
                    }

                    if ( text["ScreenSpacing"] ) {
                        record.mText->SetSpacing( text["ScreenSpacing"].as<float>(), false );
                    }

                    auto &screenPlacement = record.mText->GetScreenPlacement();

                    if ( text["ScreenPosition"] ) {
                        screenPlacement.mPosition = mikoto::core::float2{ ReadPhysicsVector( text["ScreenPosition"] ) };

                        if ( text["ScreenScale"] ) {
                            screenPlacement.mScale = mikoto::core::float2{ ReadPhysicsVector( text["ScreenScale"] ) };
                        }

                        if ( text["ScreenRotation"] ) {
                            screenPlacement.mRotation = ReadPhysicsScalar( text["ScreenRotation"], -FLT_MAX, FLT_MAX );
                        }
                    }
                    else if ( !record.mText->IsWorldText() ) {
                        // Older screen text used the entity's accumulated transform.
                        // Migrate its 2D placement once; world Z no longer clips it.
                        auto model = record.mTransform.GetTransform();

                        for ( int ancestor = parent; ancestor >= 0; ancestor = records[ancestor].mParent ) {
                            model = records[ancestor].mTransform.GetTransform() * model;
                        }

                        text::SetScreenTextModel( screenPlacement, model );
                    }

                    if ( text["Color"] ) {
                        record.mText->SetColor( text["Color"].as<mikoto::core::float4>() );
                    }

                    if ( text["MaterialPath"] || text["Material"] ) {
                        auto loaded{ text["MaterialPath"] ? materialFiles.Load( text ) : materialFiles.ImportLegacy( text["Material"], "TextMaterial" ) };

                        if ( !dynamic_cast<material::TextMaterial *>( loaded.GetPtr() ) ) {
                            MKT_THROW_RUNTIME_ERROR( "Text component requires a text material." );
                        }

                        record.mText->SetMaterial( loaded.As<material::TextMaterial>() );
                    }

                    // Older scenes retain the default disabled outline.
                    if ( text["OutlineWidth"] ) {
                        record.mText->SetOutlineWidth( text["OutlineWidth"].as<float>() );
                    }

                    if ( text["OutlineColor"] ) {
                        record.mText->SetOutlineColor( text["OutlineColor"].as<mikoto::core::float4>() );
                    }

                    if ( text["BackgroundColor"] ) {
                        record.mText->SetBackground( text["BackgroundColor"].as<mikoto::core::float4>() );
                    }

                    if ( text["BackgroundPadding"] ) {
                        record.mText->SetBackgroundPadding( text["BackgroundPadding"].as<float>() );
                    }

                    if ( text["LineSpacing"] ) {
                        record.mText->SetLineSpacing( text["LineSpacing"].as<float>() );
                    }

                    if ( text["Alignment"] ) {
                        const int alignment = text["Alignment"].as<int>();

                        if ( alignment < 0 || alignment > 2 ) {
                            MKT_THROW_RUNTIME_ERROR( "Invalid text alignment." );
                        }

                        record.mText->SetAlignment( static_cast<TextAlignment>( alignment ) );
                    }

                    if ( text["FontPath"] ) {
                        const auto path = text["FontPath"].as<std::string>();

                        if ( !path.empty() ) {
                            record.mText->SetFont(
                                asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ path.c_str() } ).GetResource() );
                        }
                    }

                    if ( text["Backend"] ) {
                        const int backend = text["Backend"].as<int>();

                        if ( backend < 0 || backend > 1 ) {
                            MKT_THROW_RUNTIME_ERROR( "Invalid text backend." );
                        }

                        record.mText->SetBackend( static_cast<TextBackend>( backend ) );
                    }
                }

                if ( const auto light = object["LightComponent"] ) {
                    record.mLight = DeserializeLight( light );
                }

                if ( const auto canvas = object["CanvasComponent"] ) {
                    record.mCanvas.emplace();
                    record.mCanvas->GetCanvas() = DeserializeCanvas( canvas );
                }

                if ( const auto video{ object["VideoComponent"] } ) {
                    auto &component{ record.mVideo.emplace() };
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
                }

                if ( const auto capture{ object["TextureRenderComponent"] } ) {
                    const auto resolution{ capture["Resolution"].as<core::u32>( core::as<core::u32>( rhi::RenderResolution::e1080P ) ) };
                    const auto rate{ capture["RenderRate"].as<core::u32>( 0 ) };
                    const auto path{ capture["RenderPath"].as<core::u32>( 0 ) };
                    const auto output{ capture["OutputMap"].as<core::u32>( 0 ) };

                    if ( resolution > core::as<core::u32>( rhi::RenderResolution::e3120P ) ||
                         rate > core::as<core::u32>( TextureRenderRate::e120FPS ) ||
                         path > core::as<core::u32>( TextureRenderPath::ePathTracing ) ||
                         output > core::as<core::u32>( TextureRenderOutput::eEmissive ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid texture render settings." );
                    }

                    auto &component{ record.mTextureRender.emplace() };
                    component.SetResolution( core::as<rhi::RenderResolution>( resolution ) );
                    component.SetRenderRate( core::as<TextureRenderRate>( rate ) );
                    component.SetRenderPath( core::as<TextureRenderPath>( path ) );
                    component.SetRenderOutput( core::as<TextureRenderOutput>( output ) );
                    record.mTextureRenderCameraEntityID = capture["CameraEntityID"].as<core::u64>( 0 );
                }

                if ( const auto audio = object["AudioSourceComponent"] ) {
                    const auto settings = DeserializeAudioSettings( audio );
                    const auto path = audio["ClipPath"] ? audio["ClipPath"].as<std::string>() : std::string{};
                    record.mAudio.emplace( filesystem::Path{ path.c_str() } );
                    record.mAudio->SetSettings( settings );
                    record.mAudio->mOutputID = audio["Output"].as<core::u64>( 0 );
                }

                if ( const auto mixer{ object["AudioMixerComponent"] } ) {
                    auto &component{ record.mAudioMixer.emplace() };
                    component.SetVolume( audio::AudioValue( mixer["Volume"].as<float>( 1 ), 0, 20 ) );
                    component.SetMute( mixer["Muted"].as<bool>( false ) );
                }

                if ( const auto group{ object["AudioMixerGroupComponent"] } ) {
                    auto &component{ record.mAudioGroup.emplace() };
                    component.mMixerID = group["Mixer"].as<core::u64>( 0 );
                    component.mOutputID = group["Output"].as<core::u64>( 0 );
                    component.mVolume = audio::AudioValue( group["Volume"].as<float>( 1 ), 0, 20 );
                    component.mMuted = group["Muted"].as<bool>( false );
                }

                if ( const auto listener = object["AudioListenerComponent"] ) {
                    record.mListener.emplace();

                    if ( listener["Enabled"] ) {
                        record.mListener->SetEnabled( listener["Enabled"].as<bool>() );
                    }
                }

                if ( const auto effect{ object["ParticleSimulatorComponent"] } ) {
                    record.mParticleEffect = particles::ParticleEffect::Deserialize( effect["Effect"] );
                    record.mParticleMeshSource = effect["MeshSource"].as<core::u64>( 0 );

                    if ( const auto parameters{ effect["Parameters"] }; parameters && parameters.IsMap() ) {
                        for ( const auto &entry: parameters ) {
                            const auto &value{ entry.second };

                            if ( value.IsSequence() && value.size() == 4 ) {
                                record.mParticleParameters.push_back( { .mName = entry.first.as<std::string>().c_str(),
                                    .mValue = { value[0].as<float>(), value[1].as<float>(), value[2].as<float>(), value[3].as<float>() } } );
                            }
                        }
                    }

                    const auto mode{ effect["SimulationMode"].as<core::u32>( 0 ) };
                    record.mParticleSimulationMode = mode == static_cast<core::u32>( particles::ParticleSimulationMode::eGpu )
                        ? particles::ParticleSimulationMode::eGpu : particles::ParticleSimulationMode::eCpu;
                }

                if ( const auto node{ object["LandscapeComponent"] } ) {
                    renderer::WorldDescription world{};

                    if ( const auto origin{ node["Origin"] } ) {
                        world.mOrigin = { origin[0].as<float>(), origin[1].as<float>() };
                    }

                    world.mQuadsPerSection = node["QuadsPerSection"].as<core::u32>( world.mQuadsPerSection );
                    world.mSectionsPerComponent = node["SectionsPerComponent"].as<core::u32>( world.mSectionsPerComponent );
                    world.mComponentsX = node["ComponentsX"].as<core::u32>( world.mComponentsX );
                    world.mComponentsY = node["ComponentsY"].as<core::u32>( world.mComponentsY );
                    world.mVertexSpacing = node["VertexSpacing"].as<float>( world.mVertexSpacing );
                    world.mHeightScale = node["HeightScale"].as<float>( world.mHeightScale );
                    world.mBaseElevation = node["BaseElevation"].as<float>( world.mBaseElevation );
                    world.mLowColor = ReadLandscapeColor( node, "LowColor", world.mLowColor );
                    world.mMiddleColor = ReadLandscapeColor( node, "MiddleColor", world.mMiddleColor );
                    world.mHighColor = ReadLandscapeColor( node, "HighColor", world.mHighColor );
                    world.mEnableEditLayers = node["EnableEditLayers"].as<bool>( false );

                    if ( !renderer::IsTerrainDescriptionValid( world ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid terrain dimensions or grid exceeds 4,194,304 vertices." );
                    }

                    auto &landscape{ record.mLandscape.emplace() };
                    if ( node["MaterialPath"] ) {
                        landscape.SetMaterial( materialFiles.Load( node ).As<material::TerrainMaterial>() );
                    }
                    landscape.SetComponentCount( 1, 1 );
                    landscape.SetTerrainSection( world.mQuadsPerSection );
                    landscape.SetSectionsPerComponent( world.mSectionsPerComponent );
                    landscape.SetComponentCount( world.mComponentsX, world.mComponentsY );
                    landscape.SetOrigin( world.mOrigin );
                    landscape.SetVertexSpacing( world.mVertexSpacing );
                    landscape.SetHeightScale( world.mHeightScale );
                    landscape.SetBaseElevation( world.mBaseElevation );
                    landscape.SetLowColor( world.mLowColor );
                    landscape.SetMiddleColor( world.mMiddleColor );
                    landscape.SetHighColor( world.mHighColor );
                    landscape.SetEnableEditLayers( world.mEnableEditLayers );
                    landscape.SetShowGrid( node["ShowGrid"].as<bool>( false ) );
                    landscape.SetShowVertices( node["ShowVertices"].as<bool>( false ) );

                    if ( const auto generated{ node["GeneratedNoise"] } ) {
                        renderer::TerrainNoiseSettings noise{};
                        noise.mFBM.mFrequency = generated["Frequency"].as<float>( noise.mFBM.mFrequency );
                        noise.mFBM.mAmplitude = generated["Amplitude"].as<float>( noise.mFBM.mAmplitude );
                        noise.mFBM.mPersistence = generated["Persistence"].as<float>( noise.mFBM.mPersistence );
                        noise.mFBM.mLacunarity = generated["Lacunarity"].as<float>( noise.mFBM.mLacunarity );
                        noise.mFBM.mOctaves = generated["Octaves"].as<core::u32>( noise.mFBM.mOctaves );
                        noise.mPerlinFrequency = generated["PerlinFrequency"].as<float>( noise.mPerlinFrequency );
                        noise.mPerlinAmplitude = generated["PerlinAmplitude"].as<float>( noise.mPerlinAmplitude );
                        noise.mPerlinBlend = generated["PerlinBlend"].as<float>( noise.mPerlinBlend );

                        if ( const auto offset{ generated["Offset"] }; offset && offset.IsSequence() && offset.size() == 2 ) {
                            noise.mOffset = { offset[0].as<float>(), offset[1].as<float>() };
                        }

                        if ( !noise.IsValid() ) {
                            MKT_THROW_RUNTIME_ERROR( "Invalid terrain noise parameters." );
                        }

                        landscape.SetGeneratedNoise( noise );
                    }
                    else if ( const auto path{ node["TexturePath"].as<std::string>( "" ) }; !path.empty() ) {
                        // Keep an unavailable source editable instead of preventing scene loading.
                        landscape.SetHeightmap( asset::AssetRef<asset::Texture>{ filesystem::Path{ path.c_str() } } );
                    }
                    if ( const auto source{ node["Surface"] }; source && source.IsMap() ) {
                        auto surface{ landscape.GetSurfaceSettings() };
                        surface.mBlendWidth = glm::clamp( source["BlendWidth"].as<float>( .1f ), .001f, 1.0f );
                        surface.mHeightBlendWidth = glm::clamp( source["HeightBlendWidth"].as<float>( .2f ), .001f, 1.0f );
                        surface.mHeightBlendEnabled = source["HeightBlend"].as<bool>( true );
                        surface.mShowElevationColors = source["ElevationDebug"].as<bool>( false );
                        surface.mVirtualTexture = source["VirtualTexture"].as<bool>( false );
                        surface.mDecalLayers = source["DecalLayers"].as<core::u32>( kDecalLayersAll ) & kDecalLayersAll;
                        surface.mDecalChannels = source["DecalChannels"].as<core::u32>( kDecalChannelAll ) & kDecalChannelAll;
                        if ( source["ElevationGradient"] ) {
                            surface.mElevationGradient = material::DeserializeColorGradient( source["ElevationGradient"] );
                        }
                        if ( const auto layers{ source["Layers"] }; layers && layers.IsSequence() ) {
                            for ( core::u32 index{}; index < glm::min<core::u32>( core::as<core::u32>( layers.size() ), renderer::kTerrainSurfaceLayerCount ); ++index ) {
                                const auto layer{ layers[index] };
                                auto &target{ surface.mLayers[index] };
                                target.mName = layer["Name"].as<std::string>( target.mName.c_str() ).c_str();
                                target.mTint = ReadLandscapeColor( layer, "Tint", target.mTint );
                                if ( const auto scale{ layer["UVScale"] }; scale && scale.IsSequence() && scale.size() == 2 ) {
                                    target.mUVScale = glm::clamp( core::float2{ scale[0].as<float>(), scale[1].as<float>() }, core::float2{ .00001f }, core::float2{ 100 } );
                                }
                                if ( const auto range{ layer["HeightRange"] }; range && range.IsSequence() && range.size() == 2 ) {
                                    target.mHeightRange = { range[0].as<float>(), range[1].as<float>() };
                                }
                                target.mRoughness = glm::clamp( layer["Roughness"].as<float>( .8f ), .04f, 1.0f );
                                target.mNormalStrength = glm::clamp( layer["NormalStrength"].as<float>( 1 ), 0.0f, 4.0f );
                                target.mSlopeInfluence = glm::clamp( layer["SlopeInfluence"].as<float>( 0 ), 0.0f, 1.0f );
                                const auto texture{ [&]( core::cstr key ) {
                                    const auto value{ layer[key] };
                                    return asset::AssetRef<asset::Texture>{ filesystem::Path{ value ? value["TexturePath"].as<std::string>( "" ).c_str() : "" } };
                                } };
                                target.mAlbedo = texture( "Albedo" );
                                target.mNormal = texture( "Normal" );
                                target.mHeight = texture( "Height" );
                            }
                        }
                        if ( const auto value{ source["Grass"] }; value && value.IsMap() ) {
                            auto &grass{ surface.mGrass };
                            grass.mEnabled = value["Enabled"].as<bool>( false );
                            grass.mLayer = glm::min( value["Layer"].as<core::u32>( 1 ), renderer::kTerrainSurfaceLayerCount - 1 );
                            grass.mSeed = value["Seed"].as<core::u32>( 721 );
                            grass.mDensity = glm::clamp( value["Density"].as<float>( grass.mDensity ), .1f, 100.0f );
                            grass.mHeight = glm::clamp( value["Height"].as<float>( grass.mHeight ), .05f, 4.0f );
                            grass.mWidth = glm::clamp( value["Width"].as<float>( grass.mWidth ), .002f, .3f );
                            grass.mBend = glm::clamp( value["Bend"].as<float>( grass.mBend ), 0.0f, 1.5f );
                            grass.mClumpSize = glm::clamp( value["ClumpSize"].as<float>( grass.mClumpSize ), .2f, 20.0f );
                            grass.mViewDistance = glm::clamp( value["ViewDistance"].as<float>( grass.mViewDistance ), 5.0f, renderer::kMaxGrassViewDistance );
                            grass.mLodDistance = glm::clamp( value["LodDistance"].as<float>( grass.mLodDistance ), 1.0f, grass.mViewDistance );
                            grass.mMaxSlope = glm::clamp( value["MaxSlope"].as<float>( grass.mMaxSlope ), 0.0f, 80.0f );
                            grass.mMinElevation = glm::clamp( value["MinElevation"].as<float>( grass.mMinElevation ), -10000.0f, 10000.0f );
                            grass.mMaxElevation = glm::clamp( value["MaxElevation"].as<float>( grass.mMaxElevation ), -10000.0f, 10000.0f );
                            grass.mWindSpeed = glm::clamp( value["WindSpeed"].as<float>( grass.mWindSpeed ), 0.0f, 30.0f );
                            grass.mWindStrength = glm::clamp( value["WindStrength"].as<float>( grass.mWindStrength ), 0.0f, 1.5f );
                            grass.mAmbientOcclusion = glm::clamp( value["AmbientOcclusion"].as<float>( grass.mAmbientOcclusion ), 0.0f, 1.0f );
                            grass.mSelfShadow = glm::clamp( value["SelfShadow"].as<float>( grass.mSelfShadow ), 0.0f, 1.0f );
                            grass.mCastShadows = value["CastShadows"].as<bool>( grass.mCastShadows );
                            grass.mContactShadows = value["ContactShadows"].as<bool>( grass.mContactShadows );
                            grass.mShadowDensity = glm::clamp( value["ShadowDensity"].as<float>( grass.mShadowDensity ), 0.0f, 2.0f );
                            grass.mRoughness = glm::clamp( value["Roughness"].as<float>( grass.mRoughness ), .25f, 1.0f );
                            if ( const auto direction{ value["WindDirection"] }; direction && direction.IsSequence() && direction.size() == 2 ) {
                                grass.mWindDirection = { direction[0].as<float>(), direction[1].as<float>() };
                            }
                            grass.mRootColor = ReadLandscapeColor( value, "RootColor", grass.mRootColor );
                            grass.mTipColor = ReadLandscapeColor( value, "TipColor", grass.mTipColor );
                            grass.mUseCustomMesh = value["UseCustomMesh"].as<bool>( false );
                            grass.mMesh = asset::AssetRef<asset::Model>{ filesystem::Path{ value["ModelPath"].as<std::string>( "" ).c_str() } };
                            grass.mMeshIndex = value["MeshIndex"].as<core::u32>( 0 );
                            grass.mMeshWeight = glm::clamp( value["MeshWeight"].as<float>( 1 ), 0.0f, 10.0f );
                            if ( const auto variants{ value["MeshVariants"] }; variants && variants.IsSequence() ) {
                                for ( core::usize i{}; i < glm::min<core::usize>( variants.size(), 7 ); ++i ) {
                                    const auto variant{ variants[i] };
                                    if ( variant.IsMap() ) {
                                        grass.mMeshVariants.push_back( { asset::AssetRef<asset::Model>{ filesystem::Path{ variant["ModelPath"].as<std::string>( "" ).c_str() } },
                                            variant["MeshIndex"].as<core::u32>( 0 ),
                                            glm::clamp( variant["Weight"].as<float>( 1 ), 0.0f, 10.0f ),
                                            glm::clamp( variant["HeightScale"].as<float>( 1 ), .1f, 4.0f ),
                                            glm::clamp( variant["WidthScale"].as<float>( 1 ), .1f, 4.0f ) } );
                                    }
                                }
                            }
                            grass.mOcclusionEnabled = value["OcclusionEnabled"].as<bool>( true );
                            grass.mMidColor = ReadLandscapeColor( value, "MidColor", grass.mMidColor );
                            grass.mDryColor = ReadLandscapeColor( value, "DryColor", grass.mDryColor );
                            grass.mClumpStrength = glm::clamp( value["ClumpStrength"].as<float>( grass.mClumpStrength ), 0.0f, 4.0f );
                            grass.mHeightVariation = glm::clamp( value["HeightVariation"].as<float>( grass.mHeightVariation ), 0.0f, 1.0f );
                            grass.mFarLodDistance = glm::clamp( value["FarLodDistance"].as<float>( grass.mFarLodDistance ), grass.mLodDistance, grass.mViewDistance );
                            grass.mMinDensity = glm::clamp( value["MinDensity"].as<float>( grass.mMinDensity ), .01f, 1.0f );
                            grass.mWidthCompensation = glm::clamp( value["WidthCompensation"].as<float>( grass.mWidthCompensation ), 0.0f, 1.0f );
                            grass.mWindFrequency = glm::clamp( value["WindFrequency"].as<float>( grass.mWindFrequency ), .001f, 1.0f );
                            grass.mWindFlutter = glm::clamp( value["WindFlutter"].as<float>( grass.mWindFlutter ), 0.0f, 1.0f );
                            grass.mWindDistance = glm::clamp( value["WindDistance"].as<float>( grass.mWindDistance ), 1.0f, renderer::kMaxGrassViewDistance );
                            grass.mTranslucency = glm::clamp( value["Translucency"].as<float>( grass.mTranslucency ), 0.0f, 1.0f );
                            grass.mTranslucencyPower = glm::clamp( value["TranslucencyPower"].as<float>( grass.mTranslucencyPower ), 1.0f, 8.0f );
                            grass.mNormalRounding = glm::clamp( value["NormalRounding"].as<float>( grass.mNormalRounding ), 0.0f, .5f );
                            grass.mDryAmount = glm::clamp( value["DryAmount"].as<float>( grass.mDryAmount ), 0.0f, 1.0f );
                            grass.mColorVariation = glm::clamp( value["ColorVariation"].as<float>( grass.mColorVariation ), 0.0f, 1.0f );
                        }
                        landscape.SetSurfaceSettings( surface );
                    }
                    const auto readPixels{ [&]( const YAML::Node &source, core::cstr key, core::usize stride ) {
                        const auto width{ source["Width"].as<core::u32>( 0 ) };
                        const auto height{ source["Height"].as<core::u32>( 0 ) };
                        if ( width < 2 || height < 2 || width > 2049 || height > 2049 ) {
                            MKT_THROW_RUNTIME_ERROR( "Invalid terrain edit map dimensions." );
                        }
                        auto bytes{ source[key].as<YAML::Binary>() };
                        if ( bytes.size() != core::usize{ width } * height * stride ) {
                            MKT_THROW_RUNTIME_ERROR( "Incomplete terrain edit map." );
                        }
                        return bytes;
                    } };
                    if ( const auto edited{ node["SculptedHeightmap"] } ) {
                        const auto bytes{ readPixels( edited, "Pixels", sizeof( core::f32 ) ) };
                        eastl::vector<core::f32> heights( bytes.size() / sizeof( core::f32 ) );
                        std::memcpy( heights.data(), bytes.data(), bytes.size() );
                        landscape.SetSculptedHeightmap( asset::CreateHeightmap( edited["Width"].as<core::u32>(), edited["Height"].as<core::u32>(), heights ) );
                    }
                    if ( const auto painted{ node["PaintMap"] } ) {
                        const auto bytes{ readPixels( painted, "Weights", sizeof( core::float4 ) ) };
                        auto map{ eastl::make_shared<renderer::TerrainPaintMap>() };
                        map->mWidth = painted["Width"].as<core::u32>();
                        map->mHeight = painted["Height"].as<core::u32>();
                        map->mWeights.resize( bytes.size() / sizeof( core::float4 ) );
                        std::memcpy( map->mWeights.data(), bytes.data(), bytes.size() );
                        for ( auto &weight: map->mWeights ) {
                            weight = glm::max( weight, core::float4{ 0 } );
                            const float total{ glm::dot( weight, core::float4{ 1 } ) };
                            weight = total > 1e-6f ? weight / total : core::float4{ 1, 0, 0, 0 };
                        }
                        landscape.SetPaintMap( map );
                    }
                }

                if ( const auto node{ object["WaterRenderComponent"] } ) {
                    auto &water{ record.mWaterRender.emplace() };
                    const auto shape{ node["Shape"].as<core::u32>( 0 ) };

                    if ( shape > static_cast<core::u32>( WaterShape::eCustom ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid water shape." );
                    }

                    water.SetShape( static_cast<WaterShape>( shape ) );

                    if ( const auto size{ node["Dimensions"] } ) {
                        water.SetPlaneDimensions( { size[0].as<float>(), size[1].as<float>() } );
                    }

                    if ( const auto resolution{ node["Resolution"] } ) {
                        water.SetPlaneResolution( { resolution[0].as<float>(), resolution[1].as<float>() } );
                    }

                    water.SetShowGrid( node["ShowGrid"].as<bool>( true ) );
                    water.SetShowVertices( node["ShowVertices"].as<bool>( true ) );
                    water.SetDebugPreviewColor( node["DebugPreviewColor"].as<core::float3>( water.GetDebugPreviewColor() ) );
                    // Existing scenes retain their original foam-free appearance.
                    water.SetFoamAmount( node["FoamAmount"].as<float>( 0.0f ) );

                    if ( const auto image{ node["FoamTexture"] } ) {
                        water.SetFoamTexture( asset::AssetRef<asset::Texture>{ filesystem::Path{ image["TexturePath"].as<std::string>( "" ).c_str() } } );
                    }
                    if ( const auto image{ node["DetailNormal"] } ) {
                        water.SetDetailNormalTexture( asset::AssetRef<asset::Texture>{ filesystem::Path{ image["TexturePath"].as<std::string>( "" ).c_str() } } );
                    }
                    auto appearance{ water.GetAppearance() };

                    // Older scenes retain their authored thickness and foam-free coast.
                    if ( const auto properties{ node["Appearance"] } ) {
                        appearance.mInfiniteOcean = properties["InfiniteOcean"].as<bool>( false );
                        appearance.mAdaptiveGeometry = properties["AdaptiveGeometry"].as<bool>( appearance.mAdaptiveGeometry );
                        appearance.mQuadtreeGeometry = properties["QuadtreeGeometry"].as<bool>( appearance.mQuadtreeGeometry );
                        appearance.mGeometryFocusRadius = properties["GeometryFocusRadius"].as<core::f32>( appearance.mGeometryFocusRadius );
                        appearance.mDepthBasedRefractionEnabled = properties["DepthBasedRefraction"].as<bool>( appearance.mDepthBasedRefractionEnabled );
                        appearance.mScreenSpaceReflectionsEnabled = properties["ScreenSpaceReflections"].as<bool>( appearance.mScreenSpaceReflectionsEnabled );
                        appearance.mScreenSpaceRefractionEnabled = properties["ScreenSpaceRefraction"].as<bool>( appearance.mScreenSpaceRefractionEnabled );
                        appearance.mScreenTraceDistance = properties["ScreenTraceDistance"].as<core::f32>( appearance.mScreenTraceDistance );
                        appearance.mScreenTraceThickness = properties["ScreenTraceThickness"].as<core::f32>( appearance.mScreenTraceThickness );
                        appearance.mShoreFoamEnabled = properties["ShoreFoam"].as<bool>( appearance.mShoreFoamEnabled );
                        appearance.mUnderwaterScatteringEnabled = properties["UnderwaterScattering"].as<bool>( appearance.mUnderwaterScatteringEnabled );
                        appearance.mCausticsEnabled = properties["Caustics"].as<bool>( appearance.mCausticsEnabled );
                        appearance.mShoreFoamDepth = properties["ShoreFoamDepth"].as<core::f32>( appearance.mShoreFoamDepth );
                        appearance.mShoreFoamAmount = properties["ShoreFoamAmount"].as<core::f32>( appearance.mShoreFoamAmount );
                        appearance.mFoamSpread = properties["FoamSpread"].as<core::f32>( appearance.mFoamSpread );
                        appearance.mFoamWaveAdvection = properties["FoamWaveAdvection"].as<core::f32>( appearance.mFoamWaveAdvection );
                        appearance.mInteractionsEnabled = properties["Interactions"].as<bool>( appearance.mInteractionsEnabled );
                        appearance.mRippleSpeed = properties["RippleSpeed"].as<core::f32>( appearance.mRippleSpeed );
                        appearance.mRippleDamping = properties["RippleDamping"].as<core::f32>( appearance.mRippleDamping );
                        appearance.mDistantReflectionFiltering = properties["DistantReflectionFiltering"].as<bool>( appearance.mDistantReflectionFiltering );
                        appearance.mFoamTextureTiling = properties["FoamTextureTiling"].as<core::f32>( appearance.mFoamTextureTiling );
                        appearance.mFoamTextureStrength = properties["FoamTextureStrength"].as<core::f32>( appearance.mFoamTextureStrength );
                        appearance.mFoamTextureContrast = properties["FoamTextureContrast"].as<core::f32>( appearance.mFoamTextureContrast );
                        appearance.mDetailNormalTiling = properties["DetailNormalTiling"].as<core::f32>( appearance.mDetailNormalTiling );
                        appearance.mDetailNormalStrength = properties["DetailNormalStrength"].as<core::f32>( appearance.mDetailNormalStrength );
                        appearance.mTextureScroll.x = properties["TextureScrollX"].as<float>( appearance.mTextureScroll.x );
                        appearance.mTextureScroll.y = properties["TextureScrollY"].as<float>( appearance.mTextureScroll.y );
                        appearance.mFoamLifetime = properties["FoamLifetime"].as<core::f32>( appearance.mFoamLifetime );
                        appearance.mWaveDepth = properties["WaveDepth"].as<core::f32>( appearance.mWaveDepth );
                        appearance.mShoreWaveSpeed = properties["ShoreWaveSpeed"].as<core::f32>( appearance.mShoreWaveSpeed );
                        appearance.mScattering = properties["Scattering"].as<core::float3>( appearance.mScattering );
                        appearance.mAnisotropy = properties["Anisotropy"].as<core::f32>( appearance.mAnisotropy );
                        appearance.mMaximumDepth = properties["MaximumDepth"].as<core::f32>( appearance.mMaximumDepth );
                        appearance.mCausticsStrength = properties["CausticsStrength"].as<core::f32>( appearance.mCausticsStrength );
                        appearance.mCausticsScale = properties["CausticsScale"].as<core::f32>( appearance.mCausticsScale );
                        appearance.mCausticsDepth = properties["CausticsDepth"].as<core::f32>( appearance.mCausticsDepth );
                    }
                    else {
                        appearance.mDepthBasedRefractionEnabled = false;
                        appearance.mShoreFoamEnabled = false;
                        appearance.mUnderwaterScatteringEnabled = false;
                        appearance.mCausticsEnabled = false;
                    }

                    water.SetAppearance( appearance );

                    if ( node["MaterialPath"] ) {
                        water.SetMaterial( materialFiles.Load( node ) );
                    }
                }

                if ( const auto node{ object["WaterInteractorComponent"] } ) {
                    auto &interaction{ record.mWaterInteractor.emplace() };
                    interaction.mEnabled = node["Enabled"].as<bool>( true );
                    interaction.mRadius = node["Radius"].as<float>( .75f );
                    interaction.mStrength = node["Strength"].as<float>( 1.0f );
                    interaction.mFoamAmount = node["FoamAmount"].as<float>( .65f );
                    if ( const auto offset{ node["Offset"] }; offset && offset.IsSequence() && offset.size() == 3 ) {
                        interaction.mOffset = { offset[0].as<float>(), offset[1].as<float>(), offset[2].as<float>() };
                    }
                }

                if ( const auto node{ object["WaterSimulationComponent"] } ) {
                    auto &water{ record.mWaterSimulation.emplace() };
                    const auto type{ node["Type"].as<core::u32>( core::as<core::u32>( water.GetType() ) ) };

                    if ( type > static_cast<core::u32>( WaterSimulationType::eFastFourierTransform ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid water simulation type." );
                    }

                    water.SetType( static_cast<WaterSimulationType>( type ) );
                    water.SetTimeScale( node["TimeScale"].as<float>( 1.f ) );
                    water.SetSteepness( node["Steepness"].as<float>( 0.5f ) );

                    // Legacy FFT scenes keep their Phillips wind convention and
                    // no added swell; new presets use JONSWAP. Missing cascade
                    // controls adopt the new three-band default.
                    if ( const auto fft{ node["FFT"] } ) {
                        const auto &defaults{ water.GetFftSettings() };
                        water.SetFftSettings( WaterSimulationComponent::FftSettings{
                            .mPatchLength = fft["PatchLength"].as<core::f32>( defaults.mPatchLength ),
                            .mWindSpeed = fft["WindSpeed"].as<core::f32>( defaults.mWindSpeed ),
                            .mWindDirection = fft["WindDirection"].as<core::f32>( defaults.mWindDirection ),
                            .mAmplitude = fft["Amplitude"].as<core::f32>( defaults.mAmplitude ),
                            .mChoppiness = fft["Choppiness"].as<core::f32>( defaults.mChoppiness ),
                            .mSeed = fft["Seed"].as<core::u32>( defaults.mSeed ),
                            .mSpectrum = static_cast<WaterSpectrumType>( fft["Spectrum"].as<core::u32>( static_cast<core::u32>( WaterSpectrumType::ePhillips ) ) ),
                            .mCascadeCount = fft["CascadeCount"].as<core::u32>( defaults.mCascadeCount ),
                            .mWindFetch = fft["WindFetch"].as<core::f32>( defaults.mWindFetch ),
                            .mPeakEnhancement = fft["PeakEnhancement"].as<core::f32>( defaults.mPeakEnhancement ),
                            .mDirectionalSpread = fft["DirectionalSpread"].as<core::f32>( defaults.mDirectionalSpread ),
                            .mWaterDepth = fft["WaterDepth"].as<core::f32>( defaults.mWaterDepth ),
                            .mSwellHeight = fft["SwellHeight"].as<core::f32>( 0.0f ),
                            .mSwellPeriod = fft["SwellPeriod"].as<core::f32>( defaults.mSwellPeriod ),
                            .mSwellDirection = fft["SwellDirection"].as<core::f32>( defaults.mSwellDirection ),
                            .mUseWorldWind = fft["UseWorldWind"].as<bool>( false ) } );
                    }

                    if ( const auto waves{ node["Waves"] } ) {
                        if ( !waves.IsSequence() ) {
                            MKT_THROW_RUNTIME_ERROR( "Water waves must be a sequence." );
                        }

                        water.ClearWaves();

                        for ( const auto &value: waves ) {
                            WaterSimulationComponent::WaterWave wave{};

                            if ( const auto direction{ value["Direction"] } ) {
                                wave.mDirection = { direction[0].as<float>(), direction[1].as<float>() };
                            }

                            wave.mAmplitude = value["Amplitude"].as<float>( wave.mAmplitude );
                            wave.mWavelength = value["Wavelength"].as<float>( wave.mWavelength );
                            wave.mSpeed = value["Speed"].as<float>( wave.mSpeed );
                            wave.mPhaseOffset = value["PhaseOffset"].as<float>( wave.mPhaseOffset );
                            water.AddWave( wave );
                        }
                    }
                }

                if ( const auto keys{ object["KeyframeAnimationComponent"] } ) {
                    record.mKeyframeClip.emplace().DecodeKeyframeClip( keys );
                }

                if ( const auto behaviours{ object["Behaviours"] } ) {
                    record.mBehaviours = DeserializeBehaviours( behaviours );
                }

                if ( const auto sprite{ object["SpriteRendererComponent"] } ) {
                    record.mSprite = DeserializeSprite( sprite );
                }

                if ( const auto tilemap{ object["TilemapComponent"] } ) {
                    record.mTilemap = DeserializeTilemap( tilemap );
                }

                if ( const auto decal{ object["DecalComponent"] } ) {
                    record.mDecal = DeserializeDecal( decal );
                }

                if ( const auto probe{ object["ReflectionProbeComponent"] } ) {
                    record.mReflectionProbe = DeserializeReflectionProbe( probe );
                }

                if ( const auto arm{ object["SpringArmComponent"] } ) {
                    record.mSpringArm = DeserializeSpringArm( arm );
                }

                if ( const auto shake{ object["CameraShakeSourceComponent"] } ) {
                    record.mCameraShakeSource = DeserializeCameraShakeSource( shake );
                }

                if ( const auto ui{ object["UiDocumentComponent"] } ) {
                    record.mUiDocument = DeserializeUiDocument( ui );
                }

                if ( const auto script{ object["ScriptComponent"] } ) {
                    if ( !record.mBehaviours ) {
                        record.mBehaviours.emplace();
                    }

                    ( void )record.mBehaviours->Add( ConvertScriptComponent( script ) );
                }

                const int index = static_cast<int>( records.size() );
                records.push_back( eastl::move( record ) );

                if ( const auto children = object["Children"] ) {
                    if ( !children.IsSequence() ) {
                        MKT_THROW_RUNTIME_ERROR( "Children must be a sequence." );
                    }

                    for ( const auto &child: children ) {
                        self( self, child, index, depth + 1 );
                    }
                }
            };

            for ( const auto &object: data["Objects"] ) {
                parse( parse, object, -1, 0 );
            }

            // Finish parsing and asset validation before changing the live scene.
            ankerl::unordered_dense::map<core::u64, core::usize> fileEntities;
            eastl::vector<core::i32> groupParents( records.size(), -1 );

            for ( core::usize index{}; index < records.size(); ++index ) {
                const auto &record{ records[index] };

                if ( version >= 5 && !fileEntities.emplace( record.mFileID, index ).second ) {
                    MKT_THROW_RUNTIME_ERROR( "Duplicate scene entity ID." );
                }

                if ( record.mParent >= 0 && records[record.mParent].mType == ActorType::eGrouping ) {
                    MKT_THROW_RUNTIME_ERROR( "Groups cannot be transform parents; use group membership." );
                }
            }

            for ( core::usize index{}; index < records.size(); ++index ) {
                for ( const auto member: records[index].mGroupMembers ) {
                    const auto found{ fileEntities.find( member ) };

                    if ( found == fileEntities.end() || found->second == index || groupParents[found->second] != -1 ) {
                        MKT_THROW_RUNTIME_ERROR( "Missing, duplicate or self-referencing group member." );
                    }

                    groupParents[found->second] = core::as<core::i32>( index );
                }
            }
            // Validate the combined dependency graph before Clear(), including
            // cycles hidden by organizational membership in the outliner.
            eastl::vector<eastl::vector<core::usize>> dependents( records.size() );
            eastl::vector<core::u32> dependencies( records.size(), 0 );
            eastl::vector<core::usize> ready;

            for ( core::usize index{}; index < records.size(); ++index ) {
                for ( const auto parent: { records[index].mParent, groupParents[index] } ) {
                    if ( parent >= 0 ) {
                        dependents[parent].push_back( index );
                        ++dependencies[index];
                    }
                }

                if ( dependencies[index] == 0 ) {
                    ready.push_back( index );
                }
            }

            core::usize visited{};

            while ( !ready.empty() ) {
                const auto index{ ready.back() };
                ready.pop_back();
                ++visited;

                for ( const auto child: dependents[index] ) {
                    if ( --dependencies[child] == 0 ) {
                        ready.push_back( child );
                    }
                }
            }

            if ( visited != records.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Cyclic group hierarchy." );
            }

            if ( !append ) {
                scene.SetState( WorldState::eIdle );
                scene.Clear();
                scene.SetEnvironmentLightingSource( core::as<EnvironmentLightingSource>( environmentSource ) );
                scene.SetAtmosphereSettings( atmosphereSettings );
                scene.SetToneMapping( core::as<renderer::ToneMapper>( toneMapping ) );
                scene.SetPartitionSettings( WorldPartitionSettings::Deserialize( data["WorldPartition"] ) );
                scene.SetPhysicsSettings( DeserializePhysicsSettings( data["Physics"] ) );
                scene.SetGameRules( DeserializeGameRules( data ) );
                scene.SetName( name.c_str() );
            }

            // Scripts must not execute while siblings and cross-references are incomplete.
            // The script system loads them on the next world update after reconstruction.
            mLoadingActorArchive = true;
            createdActors.reserve( records.size() );
            registeredAnimators.reserve( records.size() );
            bool hasMainCamera{};

            if ( append ) {
                for ( const auto handle: mRegistry.view<CameraComponent>() ) {
                    hasMainCamera |= mRegistry.get<CameraComponent>( handle ).IsMainCamera();
                }
            }

            eastl::vector<Actor *> entities{};
            entities.reserve( records.size() );
            ankerl::unordered_dense::map<core::u64, core::u64> animatorIDs{};

            // Runtime animator IDs are process-local. Rebuild them once per model
            // instance and reconnect every skinned child to the new owner.
            for ( const auto &record: records ) {
                if ( !record.mAnimatorModel.IsEmpty() ) {
                    const core::u64 savedID{ record.mAnimatorNode["ID"].as<core::u64>() };

                    if ( savedID == 0 || animatorIDs.contains( savedID ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Scene contains an invalid or duplicate animator ID." );
                    }

                    const core::u64 id{ mAnimation.Create( record.mAnimatorModel ) };
                    registeredAnimators.push_back( id );
                    animatorIDs.emplace( savedID, id );

                    auto *animator{ mAnimation.Find( id ) };

                    if ( !animator ) {
                        MKT_THROW_RUNTIME_ERROR( "Unable to register the scene animator" );
                    }

                    if ( record.mController ) {
                        animator->GetController() = *record.mController;
                    }

                    if ( record.mAnimatorNode["Settings"] ) {
                        eastl::string error{};
                        const auto settings{ nlohmann::json::parse( record.mAnimatorNode["Settings"].as<std::string>() ) };

                        // Scenes with unreadable settings kept loading before; report instead of failing.
                        if ( !DecodeAnimatorSettings( settings, *animator, error ) ) {
                            MKT_CORE_LOGGER_ERROR( "Animator settings ignored: {}", error.c_str() );
                        }
                    }

                    if ( record.mAnimatorNode["AnimationPath"] ) {
                        const filesystem::Path path{ record.mAnimatorNode["AnimationPath"].as<std::string>().c_str() };
                        auto clip{ asset::AssetRegistryService::Get()->LoadNow<asset::Animation>( path ).Get() };
                        animator->SetAnimation( clip, asset::AssetRef<asset::Animation>{ path } );
                        if ( !clip || animator->GetCurrentAnimation() != clip->GetResource() ) {
                            MKT_THROW_RUNTIME_ERROR( "Saved animation uses an incompatible skeleton." );
                        }
                        animator->StopCurrentAnimation();
                    }
                    else if ( record.mAnimatorNode["Clip"] ) {
                        animator->SetCurrentAnimation( record.mAnimatorNode["Clip"].as<std::string>().c_str() );
                    }

                    if ( record.mAnimatorNode["ControllerPlaying"].as<bool>( false ) ) {
                        ( void )animator->PlayController();
                    }
                    else if ( record.mAnimatorNode["Playing"].as<bool>( false ) ) {
                        animator->PlayCurrentAnimation();
                    }
                }
            }

            for ( const auto &record: records ) {
                ActorCreateInfo info;
                info.mName = record.mName;
                info.mEntityType = record.mType;
                info.mRoot = record.mParent < 0 ? nullptr : entities.at( record.mParent );
                info.mGuid = keepFileIDs ? record.mFileID : 0;
                auto *entity = scene.CreateActorDefault( info );

                entities.push_back( entity );
                createdActors.push_back( entity->GetComponent<TagComponent>().GetGuid() );

                if ( const auto groom{ record.mPhysicsNode["GroomComponent"] } ) {
                    entity->AddComponent<GroomComponent>().Deserialize( groom );
                }

                if ( const auto streaming{ record.mPhysicsNode["StreamingComponent"] } ) {
                    const auto policy{ streaming["Policy"].as<core::i32>( 0 ) };

                    if ( policy < 0 || policy >= static_cast<core::i32>( StreamingPolicy::eCount ) ) {
                        MKT_THROW_RUNTIME_ERROR( "Invalid streaming policy." );
                    }

                    entity->AddComponent<StreamingComponent>( static_cast<StreamingPolicy>( policy ) );
                }

                if ( const auto prefab{ record.mPhysicsNode["PrefabInstanceComponent"] } ) {
                    entity->AddComponent<PrefabInstanceComponent>(
                        filesystem::Path{ prefab["PrefabPath"].as<std::string>( "" ).c_str() },
                        prefab["Name"].as<std::string>( "Prefab" ).c_str() );
                }

                if ( !record.mStreamingModelPath.IsEmpty() ) {
                    ResumeModelCreation( entity->GetComponent<TagComponent>().GetGuid(),
                        asset::AssetRef<asset::Model>{ record.mStreamingModelPath }, record.mNextStreamedMesh );
                }

                if ( !record.mAnimatorModel.IsEmpty() ) {
                    entity->AddComponent<AnimatorComponent>( animatorIDs.at( record.mAnimatorNode["ID"].as<core::u64>() ) );
                }

                if ( record.mSkinAnimatorID ) {
                    const auto found{ animatorIDs.find( record.mSkinAnimatorID ) };

                    if ( found == animatorIDs.end() ) {
                        MKT_THROW_RUNTIME_ERROR( "Skin references a missing animator." );
                    }

                    entity->AddComponent<SkinnedMeshRenderer>( found->second );
                }

                if ( record.mMaterial ) {
                    entity->AddComponent<MaterialComponent>( record.mMaterial );
                }

                if ( !record.mModel.IsEmpty() ) {
                    scene.SetupMeshComponent( entity, record.mModel, record.mMeshIndex );
                    auto &meshComponent{ entity->GetComponent<MeshComponent>() };
                    meshComponent.SetDecalLayers( record.mDecalLayers );
                    meshComponent.SetDecalMeshMode( record.mDecalMeshMode );
                    meshComponent.SetDecalMeshChannels( record.mDecalMeshChannels );
                }

                if ( record.mSkyLight ) {
                    entity->AddComponent<SkyLightComponent>( *record.mSkyLight );
                }

                if ( record.mSkybox ) {
                    entity->AddComponent<SkyboxMaterialComponent>().SetMaterial( record.mSkybox );
                }

                if ( record.mPostProcessMaterial ) {
                    entity->AddComponent<PostProcessMaterialComponent>( record.mPostProcessMaterial )
                        .SetCameraEntityID( record.mPostProcessCameraEntityID );
                }

                if ( record.mPostProcessVolume ) {
                    auto &volume{ entity->AddComponent<PostProcessVolumeComponent>( record.mVolumeMaterial ) };
                    volume.SetSettings( *record.mPostProcessVolume );
                    volume.SetSceneMaterialEntityID( record.mVolumeSceneMaterialID );
                }

                entity->GetComponent<TransformComponent>() = record.mTransform;
                entity->GetComponent<TagComponent>().SetActive( record.mActive );
                entity->GetComponent<TagComponent>().SetStatic( record.mStatic );
                entity->GetComponent<TagComponent>().SetActorTag( record.mActorTag );
                entity->GetComponent<TagComponent>().SetLayer( record.mLayer );

                if ( record.mCameraDepthOfField ) {
                    auto &cameraComponent{ entity->AddComponent<CameraComponent>() };
                    auto &camera{ cameraComponent.GetCamera() };
                    const auto &node{ record.mCameraNode };
                    camera.SetProjectionType( node["Projection"].as<core::i32>( 1 ) == 0
                                                  ? ProjectionType::eOrthographic
                                                  : ProjectionType::ePerspective );
                    camera.SetClipPlanes( node["Near"].as<core::f32>( 0.1f ), node["Far"].as<core::f32>( 1000 ) );
                    camera.SetFieldOfView( node["Fov"].as<core::f32>( 45 ) );
                    camera.SetOrthographicHeight( node["OrthographicHeight"].as<core::f32>( 20 ) );

                    if ( node["Viewport"] ) {
                        const auto viewport{ ReadPhysicsVector( node["Viewport"] ) };

                        if ( viewport.x > 0 && viewport.y > 0 ) {
                            camera.SetViewportSize( viewport.x, viewport.y );
                        }
                    }

                    const bool mainCamera{ node["Main"].as<bool>( true ) && ( !append || !hasMainCamera ) };
                    cameraComponent.SetMainCamera( mainCamera );
                    hasMainCamera |= mainCamera;
                    cameraComponent.SetFixedAspectRatio( node["FixedAspect"].as<bool>( false ) );
                    cameraComponent.SetGamma( node["Gamma"].as<core::f32>( 2.0f ) );
                    cameraComponent.SetExposure( node["Exposure"].as<core::f32>( 2.0f ) );
                    cameraComponent.SetSkyboxBlur( node["SkyboxBlur"].as<core::f32>( 0.3f ) );
                    cameraComponent.SetClearFlags( static_cast<CameraClearFlags>( node["ClearFlags"].as<core::i32>( 0 ) ) );

                    if ( const auto color{ node["ClearColor"] }; color && color.IsSequence() && color.size() == 4 ) {
                        cameraComponent.SetClearColor( mikoto::core::float4{
                            color[0].as<core::f32>(), color[1].as<core::f32>(), color[2].as<core::f32>(),
                            color[3].as<core::f32>() } );
                    }

                    camera.SetDepthOfFieldSettings( *record.mCameraDepthOfField );
                    camera.SetFilmGrainSettings( record.mCameraFilmGrain );
                    camera.SetAutoExposureSettings( record.mCameraAutoExposure );

                    if ( record.mCameraVignette ) {
                        camera.SetVignetteSettings( *record.mCameraVignette );
                    }
                }

                if ( record.mBehaviours ) {
                    entity->AddComponent<BehaviourComponent>( eastl::move( *record.mBehaviours ) );
                }

                if ( record.mSprite ) {
                    entity->AddComponent<SpriteRendererComponent>( eastl::move( *record.mSprite ) );
                }

                if ( record.mTilemap ) {
                    entity->AddComponent<TilemapComponent>( eastl::move( *record.mTilemap ) );
                }

                if ( record.mDecal ) {
                    entity->AddComponent<DecalComponent>( eastl::move( *record.mDecal ) );
                }

                if ( record.mReflectionProbe ) {
                    entity->AddComponent<ReflectionProbeComponent>( *record.mReflectionProbe );
                }

                if ( record.mSpringArm ) {
                    entity->AddComponent<SpringArmComponent>( *record.mSpringArm );
                }

                if ( record.mCameraShakeSource ) {
                    entity->AddComponent<CameraShakeSourceComponent>( *record.mCameraShakeSource );
                }

                if ( record.mUiDocument ) {
                    entity->AddComponent<UiDocumentComponent>( *record.mUiDocument );
                }

                if ( record.mText ) {
                    entity->AddComponent<TextComponent>( *record.mText );
                }

                if ( record.mCanvas ) {
                    entity->AddComponent<CanvasComponent>( *record.mCanvas );
                }

                if ( record.mAudio ) {
                    entity->AddComponent<AudioSourceComponent>( eastl::move( *record.mAudio ) );
                }

                if ( record.mVideo ) {
                    entity->AddComponent<VideoComponent>( *record.mVideo );
                }

                if ( record.mTextureRender ) {
                    entity->AddComponent<TextureRenderComponent>( eastl::move( *record.mTextureRender ) );
                }

                if ( record.mAudioMixer ) {
                    entity->AddComponent<AudioMixerComponent>( eastl::move( *record.mAudioMixer ) );
                }

                if ( record.mAudioGroup ) {
                    entity->AddComponent<AudioMixerGroupComponent>( *record.mAudioGroup );
                }

                if ( record.mListener ) {
                    entity->AddComponent<AudioListenerComponent>( *record.mListener );
                }

                if ( record.mWaterRender ) {
                    entity->AddComponent<WaterRenderComponent>( *record.mWaterRender );
                }

                if ( record.mWaterInteractor ) {
                    entity->AddComponent<WaterInteractorComponent>( *record.mWaterInteractor );
                }

                if ( record.mWaterSimulation ) {
                    entity->AddComponent<WaterSimulationComponent>( *record.mWaterSimulation );
                }

                if ( record.mLandscape ) {
                    entity->AddComponent<LandscapeComponent>( *record.mLandscape );
                }

                if ( record.mParticleEffect ) {
                    auto &simulator{ entity->AddComponent<particles::ParticleSimulatorComponent>() };
                    simulator.SetSimulationMode( record.mParticleSimulationMode );
                    simulator.SetOverrides( record.mParticleParameters );
                    simulator.SetMeshSource( record.mParticleMeshSource );
                    simulator.SetEffect( record.mParticleEffect );
                }

                if ( record.mCloudInteraction ) {
                    entity->AddComponent<CloudInteractionComponent>( *record.mCloudInteraction );
                }
                if ( record.mCloud ) {
                    entity->AddComponent<CloudComponent>( *record.mCloud );
                }
                if ( record.mFog ) {
                    entity->AddComponent<FogComponent>( *record.mFog );
                }

                if ( record.mLight ) {
                    entity->AddComponent<LightComponent>( *record.mLight );
                }

                if ( record.mKeyframeClip ) {
                    entity->AddComponent<KeyframeAnimationComponent>().mClip = eastl::move( *record.mKeyframeClip );
                }

                if ( record.mBox ) {
                    entity->AddComponent<BoxColliderComponent>( *record.mBox );
                }

                if ( record.mSphere ) {
                    entity->AddComponent<SphereColliderComponent>( *record.mSphere );
                }

                if ( record.mCapsule ) {
                    entity->AddComponent<CapsuleColliderComponent>( *record.mCapsule );
                }

                if ( record.mMesh ) {
                    entity->AddComponent<MeshColliderComponent>( *record.mMesh );
                }

                if ( record.mVehicle ) {
                    entity->AddComponent<VehicleComponent>( *record.mVehicle );
                }

                if ( record.mVehicleWheel ) {
                    entity->AddComponent<VehicleWheelComponent>( *record.mVehicleWheel );
                }

                if ( record.mBridgeSegment ) {
                    entity->AddComponent<BridgeSegmentComponent>( *record.mBridgeSegment );
                }

                if ( record.mRigidBody ) {
                    entity->AddComponent<RigidBodyComponent>( *record.mRigidBody );

                    if ( !record.mBox && !record.mSphere && !record.mCapsule && !record.mMesh ) {
                        entity->RemoveComponent<BoxColliderComponent>();
                    }
                }

                DeserializePhysicsComponents( *entity, record.mPhysicsNode );
            }

            // References may point forward in the document, so reconnect only after allocation.
            for ( core::usize index{}; index < entities.size(); ++index ) {
                auto *entity{ entities[index] };

                if ( entity->HasComponent<TextureRenderComponent>() ) {
                    const auto found{ fileEntities.find( records[index].mTextureRenderCameraEntityID ) };

                    if ( found != fileEntities.end() && entities[found->second]->HasComponent<CameraComponent>() ) {
                        const auto &camera{ entities[found->second]->GetComponent<CameraComponent>() };
                        entity->GetComponent<TextureRenderComponent>().SetCamera( camera.HasCamera() ? &camera.GetCamera() : nullptr,
                            entities[found->second]->GetComponent<TagComponent>().GetGuid() );
                    }
                }

                if ( entity->HasComponent<PostProcessMaterialComponent>() ) {
                    auto &component{ entity->GetComponent<PostProcessMaterialComponent>() };
                    const auto found{ fileEntities.find( component.GetCameraEntityID() ) };
                    // A removed preset camera disables grain rather than invalidating the scene.
                    component.SetCameraEntityID( found == fileEntities.end() ? external( component.GetCameraEntityID() )
                                                                             : entities[found->second]->GetComponent<TagComponent>().GetGuid() );
                }

                if ( entity->HasComponent<CameraComponent>() && entity->GetComponent<CameraComponent>().HasCamera() ) {
                    auto &camera{ entity->GetComponent<CameraComponent>().GetCamera() };
                    auto exposure{ camera.GetAutoExposureSettings() };
                    const auto found{ fileEntities.find( exposure.mVolumeEntityID ) };
                    exposure.mVolumeEntityID = found == fileEntities.end() ? external( exposure.mVolumeEntityID )
                        : entities[found->second]->GetComponent<TagComponent>().GetGuid();
                    camera.SetAutoExposureSettings( exposure );
                }

                if ( entity->HasComponent<PostProcessVolumeComponent>() ) {
                    auto &volume{ entity->GetComponent<PostProcessVolumeComponent>() };
                    const auto original{ volume.GetSceneMaterialEntityID() };
                    const auto found{ fileEntities.find( original ) };
                    // A missing reference stays inert; zero explicitly means the owned material.
                    volume.SetSceneMaterialEntityID( original == 0 ? 0 : found == fileEntities.end()
                        ? std::numeric_limits<core::u64>::max() : entities[found->second]->GetComponent<TagComponent>().GetGuid() );
                }

                if ( entity->HasComponent<LightComponent>() ) {
                    auto &area{ entity->GetComponent<LightComponent>().Get<renderer::AreaLight>() };
                    const auto found{ fileEntities.find( area.GetEmissionSourceEntityID() ) };
                    area.SetEmissionSourceEntityID( found == fileEntities.end() ? external( area.GetEmissionSourceEntityID() )
                                                                                 : entities[found->second]->GetComponent<TagComponent>().GetGuid() );
                }

                const auto remapAudio = [&]( core::u64 id ) -> core::u64 {
                    const auto found{ fileEntities.find( id ) };
                    return found == fileEntities.end() ? external( id ) : entities[found->second]->GetComponent<TagComponent>().GetGuid();
                };

                if ( entity->HasComponent<AudioSourceComponent>() ) {
                    auto &audio{ entity->GetComponent<AudioSourceComponent>() };
                    audio.mOutputID = remapAudio( audio.mOutputID );
                }

                if ( entity->HasComponent<AudioMixerGroupComponent>() ) {
                    auto &group{ entity->GetComponent<AudioMixerGroupComponent>() };
                    group.mMixerID = remapAudio( group.mMixerID );
                    group.mOutputID = remapAudio( group.mOutputID );
                }

                RemapPhysicsEntities( *entity, [&]( core::u64 id ) -> core::u64 {
                    if ( id == 0 ) {
                        return 0;
                    }

                    const auto found{ fileEntities.find( id ) };

                    if ( found == fileEntities.end() ) {
                        if ( const auto loaded{ external( id ) } ) {
                            return loaded;
                        }

                        MKT_THROW_RUNTIME_ERROR( "Physics component references a missing entity." );
                    }

                    return entities[found->second]->GetComponent<TagComponent>().GetGuid();
                } );
            }

            for ( core::usize index{}; index < records.size(); ++index ) {
                if ( groupParents[index] >= 0 ) {
                    const auto entityID{ entities[index]->GetComponent<TagComponent>().GetGuid() };
                    const auto groupID{ entities[groupParents[index]]->GetComponent<TagComponent>().GetGuid() };
                    scene.SetActorGroup( entityID, groupID );
                    if ( scene.GetActorGroup( entityID ) != groupID ) {
                        MKT_THROW_RUNTIME_ERROR( "Cannot restore group membership." );
                    }
                }
            }

            Actor *root{ entities.empty() ? nullptr : entities.front() };

            if ( createdRoots ) {
                for ( core::usize index{}; index < records.size(); ++index ) {
                    if ( records[index].mParent < 0 ) {
                        createdRoots->push_back( entities[index]->GetComponent<TagComponent>().GetGuid() );
                    }
                }
            }

            if ( mode == ActorDocumentMode::ePrefab ) {
                const auto rootIndex{ fileEntities.at( data["PrefabRoot"].as<core::u64>() ) };
                root = entities[rootIndex];
                const auto rootID{ root->GetComponent<TagComponent>().GetGuid() };

                if ( parent && !ReparentActor( rootID, parent->GetComponent<TagComponent>().GetGuid() ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cannot parent the prefab instance." );
                }

                if ( rootTransform ) {
                    root->GetComponent<TransformComponent>().SetTransform( *rootTransform );
                }

                root->AddComponent<PrefabInstanceComponent>( sourcePath, name.c_str() );
            }

            scene.UpdateWorldTransformations();

            // A scene that changed engine gets its new world on the next update, which
            // synchronizes then; the old one must not take ( and warn about ) these actors.
            if ( scene.mPhysics && scene.mPhysics->Serves( scene.GetPhysicsSettings() ) ) {
                scene.mPhysics->Synchronize();
            }

            mLoadingActorArchive = false;
            return root;
        } catch ( const std::exception &error ) {
            // Only actors created by this import are removed, including logical group members.
            // Reverse order keeps component teardown independent of archive parent ordering.
            for ( auto it{ createdActors.rbegin() }; it != createdActors.rend(); ++it ) {
                ( void )DestroyActorSingle( *it );
            }

            for ( const auto id: registeredAnimators ) {
                mAnimation.Destroy( id );
            }

            mLoadingActorArchive = false;
            MKT_CORE_LOGGER_ERROR( "Cannot load actor archive '{}': {}", sourcePath.GetC_Str(), error.what() );
            throw;
        }
    }

    auto World::Deserialize( const filesystem::Path &filename ) -> void {
        MKT_BEGIN_PROFILER();

        if ( filename.IsEmpty() || !std::filesystem::is_regular_file( filename.GetPathTyped<std::filesystem::path>() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Scene file does not exist." );
        }

        Deserialize( filesystem::FileHandle::New( filename ) );
    }

    // https://skypjack.github.io/entt/index.html


    auto World::UpdateWorldTransforms( eastl::span<const core::usize> parents,
        eastl::span<const TransformPose> localPoses,
        eastl::span<TransformPose> worldPoses,
        eastl::span<core::u8> dirty ) -> core::usize {
        assert( parents.size() == localPoses.size() );
        assert( parents.size() == worldPoses.size() );
        assert( parents.size() == dirty.size() );

        core::usize updated{};

        for ( core::usize index{}; index < parents.size(); ++index ) {
            const auto parent{ parents[index] };
            assert( parent == kNoTransformParent || parent < index );
            const bool parentChanged{ parent != kNoTransformParent && dirty[parent] != 0 };
            dirty[index] = dirty[index] != 0 || parentChanged;

            if ( !dirty[index] ) {
                continue;
            }

            worldPoses[index] = parent == kNoTransformParent ? localPoses[index] : worldPoses[parent].Compose( localPoses[index] );

            ++updated;
        }

        return updated;
    }

    World::World( const eastl::string_view name, bool compressOnSave )
        : mName{ name },
          mCompressionEnabled{ compressOnSave },
          mHierarchySignal{ eastl::make_shared<HierarchySignal>() } {
        mRegistry.on_construct<TransformComponent>().connect<&World::OnTransformStorageChanged>( this );
        mRegistry.on_destroy<TransformComponent>().connect<&World::OnTransformStorageChanged>( this );

        // Renderer views compare the shared cache's revision. Observe structural
        // changes once instead of revalidating every cached entity in every view.
        const auto observeGeometry = [this]<typename Component>() {
            mRegistry.on_construct<Component>().template connect<&World::OnGeometryMembershipChanged>( this );
            mRegistry.on_destroy<Component>().template connect<&World::OnGeometryMembershipChanged>( this );
            if constexpr ( std::is_same_v<Component, MeshComponent> || std::is_same_v<Component, MaterialComponent> ||
                           std::is_same_v<Component, TagComponent> ) {
                mRegistry.on_update<Component>().template connect<&World::OnGeometryMembershipChanged>( this );
            }
            else {
                // Replacing runtime deformation/pose data preserves membership.
                // Physics may publish it every frame through emplace_or_replace.
                mRegistry.on_update<Component>().template connect<&World::OnGeometryDataChanged>( this );
            }
        };
        observeGeometry.template operator()<TagComponent>();
        observeGeometry.template operator()<TransformComponent>();
        observeGeometry.template operator()<MeshComponent>();
        observeGeometry.template operator()<MaterialComponent>();
        observeGeometry.template operator()<HighlightComponent>();
        observeGeometry.template operator()<SkinnedMeshRenderer>();
        observeGeometry.template operator()<DeformedMeshComponent>();
        observeGeometry.template operator()<VideoComponent>();
        observeGeometry.template operator()<TextureRenderComponent>();

        MKT_BEGIN_PROFILER();

        // Renderer
        mRegistry.on_construct<MeshComponent>().connect<&OnMeshRendererAdded>();


        mRegistry.on_construct<SkyboxMaterialComponent>().connect<&OnSkyboxMaterialAdded>();

        // Animation
        mRegistry.on_destroy<AnimatorComponent>().connect<&World::OnAnimatorRemoved>( this );

        // Audio
        mRegistry.on_construct<AudioListenerComponent>().connect<&OnAudioListenerAdded>();
        mRegistry.on_destroy<AudioListenerComponent>().connect<&OnAudioListenerRemoved>();

        // Physics
        mRegistry.on_construct<RigidBodyComponent>().connect<&World::OnRigidBodyAdded>( this );
        mRegistry.on_construct<MeshColliderComponent>().connect<&World::OnColliderAdded<MeshColliderComponent>>( this );
        mRegistry.on_construct<BoxColliderComponent>().connect<&World::OnColliderAdded<BoxColliderComponent>>( this );
        mRegistry.on_construct<SphereColliderComponent>().connect<&World::OnColliderAdded<SphereColliderComponent>>( this );
        mRegistry.on_construct<CapsuleColliderComponent>().connect<&World::OnColliderAdded<CapsuleColliderComponent>>( this );

        ForEachExtendedPhysicsComponent( [&]<typename T>( const char * ) {
            if constexpr ( requires { T::GetColliderType(); } ) {
                mRegistry.on_construct<T>().template connect<&World::OnColliderAdded<T>>( this );
                mRegistry.on_destroy<T>().template connect<&World::OnColliderRemoved>( this );
            }
        } );
        mRegistry.on_destroy<RigidBodyComponent>().connect<&World::OnRigidBodyRemoved>( this );
        mRegistry.on_destroy<MeshColliderComponent>().connect<&World::OnColliderRemoved>( this );
        mRegistry.on_destroy<BoxColliderComponent>().connect<&World::OnColliderRemoved>( this );
        mRegistry.on_destroy<SphereColliderComponent>().connect<&World::OnColliderRemoved>( this );
        mRegistry.on_destroy<CapsuleColliderComponent>().connect<&World::OnColliderRemoved>( this );

        // Systems connect their observers after the world's own; the physics system
        // creates this world's simulation before any entity exists.
        // Phase order also orders state notifications, independent of which service
        // happened to register first; registration order holds within a phase.
        auto systems{ WorldSystemRegistry::CreateSystems() };

        for ( core::u32 phase{}; phase < static_cast<core::u32>( WorldPhase::eCount ); ++phase ) {
            for ( auto &system: systems ) {
                if ( system && static_cast<core::u32>( system->GetPhase() ) == phase ) {
                    mSystems.push_back( eastl::move( system ) );
                }
            }
        }

        for ( auto &system: mSystems ) {
            system->Attach( *this );
        }
    }

    auto World::OnRigidBodyAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !HasCollider( reg, e ) ) {
            reg.emplace_or_replace<BoxColliderComponent>( e );
        }

        const TagComponent &tag{ reg.get<TagComponent>( e ) };
        Actor *entity{ FindByID( tag.GetGuid() ) };
        if ( mPhysics ) {
            mPhysics->AddRigidBody( entity );
        }

        ++mStatistics.mRigidBodyCount;
    }

    template<typename Collider>
    auto World::OnColliderAdded( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();
        // One authoritative collider per entity. Replacing it is explicit and deterministic.
        ForEachColliderComponent( [&]<typename T>() {
            if constexpr ( !std::is_same_v<Collider, T> ) {
                reg.remove<T>( e );
            }
        } );

        ++mStatistics.mColliderCount;
    }

    auto World::OnRigidBodyRemoved( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPhysics ) {
            mPhysics->RemoveEntityBody( e );
        }

        if ( mStatistics.mRigidBodyCount > 0 ) {
            --mStatistics.mRigidBodyCount;
        }
        // On the next synchronization the remaining collider becomes a static body.
    }

    auto World::OnColliderRemoved( entt::registry &reg, entt::entity e ) -> void {
        MKT_BEGIN_PROFILER();

        if ( mPhysics ) {
            mPhysics->RemoveEntityBody( e );
        }

        if ( mStatistics.mColliderCount > 0 ) {
            --mStatistics.mColliderCount;
        }
    }

    auto World::GetWorldStats() const -> const WorldStatistics & {
        MKT_BEGIN_PROFILER();
        return mStatistics;
    }


    auto World::SetName( const eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();
        mName = name;
    }


    auto World::GetName() const -> eastl::string_view {
        MKT_BEGIN_PROFILER();
        return mName;
    }

    auto World::GetActors() const -> const ankerl::unordered_dense::map<core::u64, eastl::unique_ptr<Actor>> & {
        MKT_BEGIN_PROFILER();
        return mEntities;
    }

    auto World::Clear() -> void {
        MKT_BEGIN_PROFILER();

        for ( auto &system: mSystems ) {
            system->OnClear( *this );
        }

        if ( mPhysics ) {
            mPhysics->ClearBodies();
        }

        mRegistry.clear();

        mEntities.clear();
        mRootEntities.clear();

        // Discard cached transforms and geometry together with their entity identities.
        mTransformEntities.clear();
        mTransformParents.clear();
        mLocalPoses.clear();
        mWorldPoses.clear();
        mTransformDirty.clear();
        // Old views retain their state/resources; the next view of this cleared
        // world gets a fresh state rather than reusing the previous actor slots.
        mRenderState.Reset();
        mGeometryCache.reset();
        mImportedMaterials.clear();
        mWaterSurfaces.Clear();

        mHighlightedEntities.clear();
        mNextHighlightedEntities.clear();
        mHighlightPending.clear();
        mHighlightRoot = 0;
        mHighlightRoots.clear();

        NotifyHierarchyChanged( true );
        mStatistics = {};
        ++mCommandGeneration;

        if ( !mProcessingEntityCommands ) {
            mPendingEntityCommands.clear();
        }

        std::lock_guard lock{ mCommandQueueMutex };
        mEntityCommands.clear();
    }

    World::~World() {
        MKT_BEGIN_PROFILER();
        Clear();

        for ( auto &system: mSystems ) {
            system->Detach( *this );
        }

        mSystems.clear();
    }


    auto World::SetPhysics( physics::PhysicsSceneBridge *physics ) -> void {
        mPhysics = physics;
    }

    auto World::SetPhysicsSettings( const physics::PhysicsSceneSettings &settings ) -> void {
        mPhysicsSettings = settings;
    }

    auto World::GetPhysicsSettings() const -> const physics::PhysicsSceneSettings & {
        return mPhysicsSettings;
    }

    auto World::GetWind() -> WindField & {
        return mWind;
    }

    auto World::GetWindField() const -> const WindField & {
        return mWind;
    }

    auto World::GetCameraShakes() -> CameraShakePlayer & {
        return mCameraShakes;
    }

    auto World::GetCameraShakes() const -> const CameraShakePlayer & {
        return mCameraShakes;
    }

    auto World::GetDebugDraw() -> DebugDrawList & {
        return mDebugDraw;
    }

    auto World::GetDebugDraw() const -> const DebugDrawList & {
        return mDebugDraw;
    }

    auto World::GetWaterSurfaces() const -> const WaterSurfaceSnapshots & {
        return mWaterSurfaces;
    }

    auto World::GetAnimation() -> animation::AnimationWorld & {
        return mAnimation;
    }

    auto World::GetAnimation() const -> const animation::AnimationWorld & {
        return mAnimation;
    }

    auto World::GetPhysics() const -> physics::PhysicsSceneBridge * {
        return mPhysics;
    }

    auto World::GetRootActors() const -> const ankerl::unordered_dense::set<Actor *> & {
        MKT_BEGIN_PROFILER();
        return mRootEntities;
    }


    auto World::GetActorCount() const -> core::usize {
        MKT_BEGIN_PROFILER();
        return mEntities.size();
    }


    auto World::GetRegistry() -> entt::registry & {
        return mRegistry;
    }

    auto World::GetRegistry() const -> const entt::registry & {
        return mRegistry;
    }

    auto World::IsPlaying() const -> bool {
        return mWorldState == WorldState::ePlaying;
    }

    auto World::GetTime() const -> const WorldTime & {
        return mTime;
    }

    auto World::SetTimeScale( core::f32 scale ) -> void {
        mTimeScale = glm::max( scale, 0.0f );
    }

    auto World::GetTimeScale() const -> core::f32 {
        return mTimeScale;
    }

    auto World::RunFixedUpdate( WorldFrame &frame, core::f32 step ) -> void {
        for ( auto &system: mSystems ) {
            system->FixedUpdate( frame, step );
        }
    }

    auto World::GetContactEvents() const -> eastl::span<const physics::ContactEvent> {
        return { mContactEvents.data(), mContactEvents.size() };
    }

    auto World::IsLoadingActorArchive() const -> bool {
        return mLoadingActorArchive;
    }

    auto World::SetState( WorldState state ) -> void {
        MKT_BEGIN_PROFILER();

        const auto previous{ mWorldState };

        if ( state == WorldState::eIdle ) {
            mTime = WorldTime{};
            mTimeScale = 1.0f;
            mContactEvents.clear();
            mDebugDraw.Clear();
            mCameraShakes.Clear();
        }

        mWorldState = state;

        for ( auto &system: mSystems ) {
            system->OnStateChanged( *this, previous, state );
        }
    }

    auto World::SetToneMapping( renderer::ToneMapper type ) -> void {
        MKT_BEGIN_PROFILER();
        const core::i32 value{ static_cast<core::i32>( type ) };
        mToneMapping = value >= 0 && value < static_cast<core::i32>( renderer::ToneMapper::eCount )
                           ? type
                           : renderer::ToneMapper::eAces;
    }

    auto World::GetToneMapping() const -> renderer::ToneMapper {
        MKT_BEGIN_PROFILER();
        return mToneMapping;
    }

    auto World::GetEnvironmentLightingSource() const -> EnvironmentLightingSource {
        MKT_BEGIN_PROFILER();
        if ( const auto *sky{ GetSkyLight() } ) {
            return sky->GetSource() == SkyLightSource::eAtmosphere ? EnvironmentLightingSource::eAtmosphere : EnvironmentLightingSource::eEnvironmentMap;
        }

        return mEnvironmentLightingSource;
    }

    auto World::SetAtmosphereSettings( const renderer::AtmosphereSettings &settings ) -> void {
        mAtmosphereSettings = settings;
        mAtmosphereSettings.Sanitize();
    }

    auto World::GetAtmosphereSettings() const -> const renderer::AtmosphereSettings & {
        return mAtmosphereSettings;
    }

    auto World::FindSunLight() const -> eastl::optional<SunLight> {
        // Rec. 709 luma weights: how bright a light's color times intensity looks.
        static constexpr core::float3 kLuminanceWeights{ 0.2126f, 0.7152f, 0.0722f };
        static constexpr core::f32 kMinimumDirectionLengthSquared{ 1e-8f };

        const auto chosen{ mAtmosphereSettings.mSunActor };
        eastl::optional<SunLight> sun{};
        core::f32 sunBrightness{};

        for ( const auto [entity, tag, transform, light]: mRegistry.view<const TagComponent, const TransformComponent, const LightComponent>().each() ) {
            if ( !tag.IsActive() || light.GetActiveType() != renderer::LightType::eDirectional ) {
                continue;
            }

            // Light direction points away from the sun.
            const auto &directional{ light.Get<renderer::DirectionalLight>() };
            const core::float3 axis{ transform.GetWorldTransform() * core::float4{ directional.GetDirection(), 0.0f } };
            const core::f32 lengthSquared{ glm::dot( axis, axis ) };

            if ( lengthSquared < kMinimumDirectionLengthSquared ) {
                continue;
            }

            const SunLight candidate{
                .mDirection = -axis / glm::sqrt( lengthSquared ),
                .mIlluminance = directional.GetColor() * directional.GetIntensity(),
                .mGuid = tag.GetGuid(),
            };

            // The user's choice wins, even dimmed: they picked it.
            if ( chosen != 0 && candidate.mGuid == chosen ) {
                return candidate;
            }

            const core::f32 brightness{ glm::dot( candidate.mIlluminance, kLuminanceWeights ) };
            const bool brighter{ brightness > sunBrightness };
            const bool tied{ brightness == sunBrightness && sun && candidate.mGuid < sun->mGuid };

            if ( brightness > 0.0f && ( !sun || brighter || tied ) ) {
                sun = candidate;
                sunBrightness = brightness;
            }
        }

        return sun;
    }

    auto World::OnViewPortResize( const core::f32 width, const core::f32 height ) -> void {
        MKT_BEGIN_PROFILER();
        // Resize non-fixed aspect ratio cameras
        for ( const auto &entity: mRegistry.view<CameraComponent>() ) {
            CameraComponent &cameraComponent{ mRegistry.get<CameraComponent>( entity ) };
            cameraComponent.OnViewportResize( width, height );
        }
    }

    auto World::IsSimulating() const -> bool {
        MKT_BEGIN_PROFILER();
        return mWorldState == WorldState::eSimulating;
    }

    auto World::HasGpuParticleSimulators() const -> bool {
        for ( const auto entity: mRegistry.view<particles::ParticleSimulatorComponent>() ) {
            if ( mRegistry.get<particles::ParticleSimulatorComponent>( entity ).GetSimulationMode() == particles::ParticleSimulationMode::eGpu ) {
                return true;
            }
        }
        return false;
    }

    auto World::RunSystems( WorldPhase phase, WorldFrame &frame ) -> void {
        for ( auto &system: mSystems ) {
            if ( system->GetPhase() == phase ) {
                system->Update( frame );
            }
        }
    }

    auto World::Update( core::f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ProcessPendingCommands();

        // One clock per world: every view samples it and rendering never advances it. The time
        // scale slows everything that simulates; previews keep real time.
        mTime.mUnscaledDelta = glm::max( timeStep, 0.0f );
        mTime.mDelta = mWorldState != WorldState::eIdle ? mTime.mUnscaledDelta * mTimeScale : mTime.mUnscaledDelta;
        mTime.mPreviewTime += mTime.mUnscaledDelta;
        ++mTime.mFrame;

        if ( mWorldState != WorldState::eIdle ) {
            mTime.mSimulationTime += mTime.mDelta;
        }

        // Last frame's script lines go before this frame's scripts draw again.
        mDebugDraw.Expire( mTime.mSimulationTime, mTime.mFrame );

        // The last steps' contacts, drained in every state so a stale batch never reaches
        // scripts, and kept for this update's systems only while playing.
        mContactEvents.clear();

        if ( mPhysics ) {
            auto events{ mPhysics->GetContactEvents() };

            if ( IsPlaying() ) {
                mContactEvents = eastl::move( events );
            }
        }

        WorldFrame frame{ .mWorld = *this, .mTime = mTime, .mState = mWorldState };

        RunSystems( WorldPhase::eScripts, frame );
        RunSystems( WorldPhase::eAnimation, frame );

        // Publish script and keyframe edits before physics synchronization and the
        // spatial systems.
        UpdateWorldTransformations();
        UpdateMeshResidency();

        // The physics step runs on Jolt's job system while the simulation phase ( particles,
        // audio, water, captures ) reads last update's poses, then joins and presents.
        RunSystems( WorldPhase::ePhysics, frame );
        RunSystems( WorldPhase::eSimulation, frame );

        for ( auto &system: mSystems ) {
            system->Complete( frame );
        }

        // Late scripts follow what animation and physics moved; what they move is shown this frame.
        for ( auto &system: mSystems ) {
            system->LateUpdate( frame );
        }

        if ( frame.mTransformsChanged ) {
            UpdateWorldTransformations();
        }

        // This revision belongs to the world update, independent of how many views render.
        BumpRevision();

        RunSystems( WorldPhase::ePublish, frame );
    }

    auto World::GetEnvironmentIntensity() const -> core::f32 {
        const auto *sky{ GetSkyLight() };
        const core::f32 intensity{ sky ? ( sky->IsEnabled() ? sky->GetIntensity() : 0.0f ) : 1.0f };
        const auto source{ GetEnvironmentLightingSource() };
        if ( source == EnvironmentLightingSource::eSceneLightsOnly ) {
            return 0.0f;
        }
        const auto environment{ source == EnvironmentLightingSource::eEnvironmentMap ? GetEnvironmentMaterial() : material::MaterialHandle{} };
        return intensity * ( environment ? environment.As<material::SkyboxMaterial>()->GetAmbientScale() : 1.0f );
    }

    auto World::GetSkyLight() const -> const SkyLightComponent * {
        const SkyLightComponent *selected{};
        core::u64 selectedID{};
        for ( const auto [entity, sky, tag]: mRegistry.view<SkyLightComponent, TagComponent>().each() ) {
            if ( tag.IsActive() && ( !selected || tag.GetGuid() < selectedID ) ) {
                selected = &sky;
                selectedID = tag.GetGuid();
            }
        }

        return selected;
    }

    auto World::SetEnvironmentLightingSource( EnvironmentLightingSource source ) -> void {
        MKT_BEGIN_PROFILER();
        mEnvironmentLightingSource = source;
    }

    auto World::GetEnvironmentMaterial() const -> material::MaterialHandle {
        MKT_BEGIN_PROFILER();
        if ( const auto *sky{ GetSkyLight() }; sky && sky->GetSource() == SkyLightSource::eEnvironmentMap && sky->GetEnvironmentMaterial() ) {
            return sky->GetEnvironmentMaterial();
        }

        material::MaterialHandle selected;
        core::u64 selectedID{};
        bool selectedComplete{};

        for ( auto [entity, skybox, tag]: mRegistry.view<SkyboxMaterialComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() || !skybox.GetMaterial() ) {
                continue;
            }

            auto candidate{ skybox.GetMaterial().As<material::SkyboxMaterial>() };
            const bool complete{ candidate->HasRequiredTextures() };
            // Prefer a usable map, then use GUID order so save/load and ECS
            // storage reordering cannot silently pick a different environment.
            if ( !selected || ( complete && !selectedComplete ) ||
                 ( complete == selectedComplete && tag.GetGuid() < selectedID ) ) {
                selected = candidate;
                selectedID = tag.GetGuid();
                selectedComplete = complete;
            }
        }

        return selected;
    }

    auto World::SetupModelNode( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void {
        const auto& node{ model->GetMeshNode( index ) };
        entity->GetComponent<TransformComponent>().SetTransform( node.GetTransform() );

        if ( node.HasGeometry() ) {
            entity->SetType( ActorType::eMesh );
            SetupMeshComponent( entity, model, index );
        }

        if ( node.IsCamera() ) {
            SetupCameraComponent( entity, *node.GetCameraDescription() );

            if ( !node.HasGeometry() ) {
                entity->SetType( ActorType::eCamera );
            }
        }

        if ( !node.IsLight() ) {
            return;
        }

        const auto& imported{ *node.GetPunctualLight() };
        auto& component{ entity->AddComponent<LightComponent>( imported.mLightType ) };

        if ( !node.HasGeometry() ) {
            entity->SetType( ActorType::eLight );

            // A light authored at zero ( Intel Sponza's lamps and its "SUN" ) arrives switched off,
            // so the hierarchy shows it as unused rather than as a light that does nothing.
            if ( imported.mLightIntensity <= 0.0f ) {
                entity->GetComponent<TagComponent>().SetActive( false );
            }
        }

        // glTF directions are local -Z; keep them local so later entity/parent
        // rotations affect the light exactly once. Color stays linear. KHR_lights_punctual gives
        // directional lights in lux and point and spot lights in candela, which become lumens:
        // Φ = 4π I for points, Φ = Ω I over the cone for spots ( LightUnits.hh ).
        // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual#adding-light-instances-to-nodes
        const auto configure{ [&]( auto& light, const core::f32 intensity ) {
            light.SetColor( imported.mLightColor );
            light.SetIntensity( intensity );
        } };

        // Mikoto's influence volumes require a finite radius. Preserve omitted
        // glTF range as zero in the model and use a distant culling envelope at
        // instantiation; finite authored ranges are never scaled by the node.
        constexpr core::f32 unboundedLightRadius{ 1000000.0f };
        const core::f32 radius{ imported.mLightRange > 0.0f ? imported.mLightRange : unboundedLightRadius };

        switch ( imported.mLightType ) {
            case renderer::LightType::eDirectional: {
                auto& light{ component.Get<renderer::DirectionalLight>() };
                configure( light, imported.mLightIntensity );
                light.SetDirection( 0.0f, 0.0f, -1.0f );
                light.SetAngularRadius( 0.0f );
                break;
            }
            case renderer::LightType::ePoint: {
                auto& light{ component.Get<renderer::PointLight>() };
                configure( light, renderer::CandelaToLuminousPower( imported.mLightIntensity ) );
                light.SetRadius( radius );
                light.SetSourceRadius( 0.0f );
                break;
            }
            case renderer::LightType::eSpot: {
                auto& light{ component.Get<renderer::SpotLight>() };
                light.SetDirection( 0.0f, 0.0f, -1.0f );
                light.SetRadius( radius );
                light.SetConeAngles( glm::degrees( imported.mInnerConeAngle ), glm::degrees( imported.mOuterConeAngle ) );
                configure( light, renderer::CandelaToSpotLuminousPower( imported.mLightIntensity, light.GetOuterCutOff() ) );
                break;
            }
            default:
                break;
        }
    }

    auto World::GetMainCamera() const -> const Actor * {
        MKT_BEGIN_PROFILER();
        eastl::optional<core::u64> selected{};

        for ( const auto [handle, camera, tag]: mRegistry.view<CameraComponent, TagComponent>().each() ) {
            if ( tag.IsActive() && camera.HasCamera() && camera.IsMainCamera() ) {
                selected = std::min<core::u64>( selected.value_or( tag.GetGuid() ), tag.GetGuid() );
            }
        }

        return selected ? FindByID( *selected ) : nullptr;
    }

    auto World::SetupCameraComponent( Actor *entity, const asset::ModelCameraDescription &description ) -> void {
        const bool hasMainCamera{ GetMainCamera() != nullptr };
        auto& component{ entity->AddComponent<CameraComponent>() };
        component.SetMainCamera( !hasMainCamera );
        component.SetFixedAspectRatio( description.mAspectRatio.has_value() );
        auto& camera{ component.GetCamera() };
        camera.SetProjectionType( description.mOrthographic ? ProjectionType::eOrthographic : ProjectionType::ePerspective );

        // glTF permits an omitted perspective far plane. Keep that omission in
        // asset metadata; Mikoto's finite culling/shadow ranges need a distant
        // finite envelope when instantiating the runtime camera.
        constexpr core::f32 kUnboundedCameraDistance{ 1000000.0f };
        const auto farPlane{ description.mFarPlane.value_or( glm::max( kUnboundedCameraDistance, description.mNearPlane * 2.0f ) ) };
        camera.SetClipPlanes( description.mNearPlane, farPlane );
        camera.SetFieldOfView( glm::degrees( description.mVerticalFieldOfView ) );
        camera.SetOrthographicHeight( description.mOrthographicHeight );

        if ( description.mAspectRatio ) {
            camera.SetViewportSize( *description.mAspectRatio, 1.0f );
        }

        // glTF and Mikoto both look down local -Z with +Y up. Reuse the
        // scale/shear-free pose extraction also used by rendered scene cameras.
        // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#view-matrix
        camera.SetRenderPose( Camera::ExtractRenderPose( entity->GetComponent<TransformComponent>().GetTransform() ) );
    }

    auto World::SetupMeshComponent( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void {
        MKT_BEGIN_PROFILER();

        MKT_ASSERT( index > -1, "Index must be a positive integer" );
        MKT_ASSERT( entity != nullptr, "Entity cannot bet null" );
        MKT_ASSERT( !model.IsEmpty(), "Model cannot be empty" );

        entity->AddComponent<MeshComponent>( model, index );

        asset::MeshNode &meshNode{ model->GetMeshNode( index ) };

        // Meshes have their own transformation from whatever modeling tool they were used
        // We need to apply it to the mesh local transform in order to properly place it in our world
        TransformComponent &transform{ entity->GetComponent<TransformComponent>() };
        transform.SetTransform( meshNode.GetTransform() );

        if ( !entity->HasComponent<MaterialComponent>() ) {
            auto &imported{ mImportedMaterials[model.GetPtr()] };
            imported.mModel = model;

            // Procedural meshes without a source material ID remain distinct.
            const core::u64 key{ meshNode.GetMaterialSourceIndex() == ~core::u32{} ? ( core::u64{ 1 } << 32 ) | static_cast<core::u32>( index ) : meshNode.GetMaterialSourceIndex() };
            auto &material{ imported.mMaterials[key] };

            if ( material.IsEmpty() ) {
                material = asset::AssetRegistryService::Get()->CreateMaterial( meshNode.GetProperties() );
            }

            entity->AddComponent<MaterialComponent>( material );
        }
    }

    auto World::FindByID( const core::u64 uniqueID ) -> Actor * {
        MKT_BEGIN_PROFILER();

        const auto it{ mEntities.find( uniqueID ) };
        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::FindFirstByName( const eastl::string_view name ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const auto it{ eastl::find_if( mEntities.begin(), mEntities.end(), [&]( auto &pair ) -> bool {
            const auto &entity{ pair.second };

            // All entities have tag component you can only create
            // them from the CreateEntity method
            const auto &tag{ entity->template GetComponent<TagComponent>() };
            return tag.GetTag() == name;
        } ) };

        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::FindFirstByName( const eastl::string_view name ) const -> const Actor * {
        MKT_BEGIN_PROFILER();

        const auto it{ eastl::find_if( mEntities.begin(), mEntities.end(), [&]( auto &pair ) -> bool {
            const auto &entity{ pair.second };

            // All entities have tag component you can only create
            // them from the CreateEntity method
            const auto &tag{ entity->template GetComponent<TagComponent>() };
            return tag.GetTag() == name;
        } ) };

        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::ExistsByName( const eastl::string_view name ) -> bool {
        MKT_BEGIN_PROFILER();
        return FindFirstByName( name ) != nullptr;
    }

    auto World::CreateActorDefault( const ActorCreateInfo &info ) -> Actor * {
        MKT_BEGIN_PROFILER();

        if ( info.mRoot && info.mRoot->mRegistry != &mRegistry ) {
            MKT_THROW_RUNTIME_ERROR( "Entity parent belongs to another scene" );
        }

        Actor *parent{ info.mRoot && !info.mRoot->HasComponent<GroupComponent>() ? info.mRoot : nullptr };

        eastl::unique_ptr<Actor> entity{ new Actor{ mRegistry, info.mEntityType } };

        Actor *result{ entity.get() };
        const entt::entity handle{ result->Get() };

        core::u64 id{};
        bool registered{};

        try {
            if ( parent ) {
                result->AddComponent<RelationComponent>( eastl::make_optional( parent->GetComponent<TagComponent>().GetGuid() ) );
            }
            else {
                result->AddComponent<RelationComponent>();
            }

            result->AddComponent<HighlightComponent>();
            result->AddComponent<TagComponent>( info.mName );
            result->AddComponent<TransformComponent>( mikoto::core::double3{ 0.0 }, mikoto::core::float3{ 1.0f }, mikoto::core::float3{ 0.0f } );

            if ( info.mGuid != 0 && info.mGuid <= eastl::numeric_limits<core::u32>::max() && !mEntities.contains( info.mGuid ) ) {
                result->GetComponent<TagComponent>().GetGuidObject() = math::random::Guid{ static_cast<core::u32>( info.mGuid ) };
            }

            // TODO: improve
            do {
                id = result->GetComponent<TagComponent>().GetGuid();

                if ( mEntities.contains( id ) ) {
                    result->GetComponent<TagComponent>().GetGuidObject().Recreate();
                    id = result->GetComponent<TagComponent>().GetGuid();
                }
                else {
                    break;
                }
            } while ( true );

            result->GetComponent<TagComponent>().mScene = this;
            auto &relation{ result->GetComponent<RelationComponent>() };

            relation.mScene = this;
            relation.mEntityID = id;

            if ( info.mEntityType == ActorType::eGrouping ) {
                auto &group{ result->AddComponent<GroupComponent>() };
                group.mScene = this;
                group.mEntityID = id;
            }

            // Publish one owner before component callbacks run. A GUID collision
            // must never leak a registry handle or leave a dangling root pointer.
            const auto [it, inserted]{ mEntities.try_emplace( id ) };

            if ( !inserted ) {
                MKT_THROW_RUNTIME_ERROR( "Entity GUID collision" );
            }

            it->second = eastl::move( entity );
            registered = true;

            if ( parent ) {
                parent->GetComponent<RelationComponent>().mChildrenIDs.insert( id );

                // Newly created descendants inherit selection immediately,
                // including meshes published by deferred model creation.
                if ( mHighlightedEntities.contains( info.mRoot->GetComponent<TagComponent>().GetGuid() ) ) {
                    mHighlightedEntities.insert( id );
                    result->GetComponent<HighlightComponent>().SetHighlighted( true );
                }
            }
            else {
                mRootEntities.emplace( result );
            }

            if ( info.mRoot && !parent ) {
                SetActorGroup( id, info.mRoot->GetComponent<TagComponent>().GetGuid() );
            }

            // Creation already maintains highlight membership incrementally.
            mTransformOrderDirty = true;
            mHierarchySignal->publish( true );
            return result;

        } catch ( ... ) {
            if ( registered && parent ) {
                parent->GetComponent<RelationComponent>().mChildrenIDs.erase( id );
            }

            if ( registered ) {
                SetActorGroup( id, 0 );
            }

            mRootEntities.erase( result );
            mHighlightedEntities.erase( id );
            mRegistry.destroy( handle );

            if ( registered ) {
                mEntities.erase( id );
            }

            throw;
        }
    }

    auto World::CreateActorSingle( const ActorCreateInfo &createInfo ) -> Actor * {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !createInfo.mModel.IsEmpty() && createInfo.mModel->GetMeshNodeCount() == 0 ) {
            MKT_CORE_LOGGER_ERROR( "Cannot create entity from model with no meshes: {}", createInfo.mModel->GetPath().GetC_Str() );
            return nullptr;
        }

        Actor *result{ CreateActorDefault( createInfo ) };

        const core::u64 guid{ result->GetComponent<TagComponent>().GetGuid() };

        try {

            if ( createInfo.mEntityType == ActorType::eLight ) {
                if ( createInfo.mLightType == renderer::LightType::eSkyLight ) {
                    // Sky lighting has its own authoring component; the punctual-light
                    // component cannot expose its atmosphere, HDRI or occlusion settings.
                    result->AddComponent<SkyLightComponent>();
                } else {
                    result->AddComponent<LightComponent>( createInfo.mLightType );
                }
            }

            if ( createInfo.mEntityType == ActorType::eCanvas ) {
                result->AddComponent<CanvasComponent>();
            }

            if ( createInfo.mEntityType == ActorType::eWater ) {
                result->AddComponent<WaterRenderComponent>();
                result->AddComponent<WaterSimulationComponent>();
            }

            if ( createInfo.mEntityType == ActorType::eTerrain ) {
                result->AddComponent<LandscapeComponent>();
            }

            if ( createInfo.mEntityType == ActorType::eText ) {
                auto &text{ result->AddComponent<TextComponent>(
                    createInfo.mInitialContents,
                    createInfo.mTextSize,
                    createInfo.mTextSpacing,
                    createInfo.mIsWorldText ) };

                if ( !createInfo.mFont.IsEmpty() ) {
                    text.SetFont( createInfo.mFont );
                }
            }


            // in root model is not empty, we create the children for this entity each children well hold a mesh
            if ( !createInfo.mModel.IsEmpty() ) {
                result->SetType( ActorType::eMesh );

                if ( createInfo.mModel->GetMeshNodeCount() > 1 ) {
                    core::u64 animatorID{};

                    if ( createInfo.mModel->IsSkinned() ) {
                        animatorID = mAnimation.Create( createInfo.mModel );
                        result->AddComponent<AnimatorComponent>( animatorID );
                    }

                    for ( core::usize index{}; index < createInfo.mModel->GetMeshNodeCount(); index++ ) {
                        AddSingleActorWithRoot( result, createInfo.mModel, index, animatorID );
                    }
                }
                else {
                    if ( createInfo.mModel->IsSkinned() ) {
                        core::u64 animatorID{ mAnimation.Create( createInfo.mModel ) };
                        result->AddComponent<AnimatorComponent>( animatorID );
                        if ( createInfo.mModel->GetMeshNode( 0 ).HasGeometry() ) {
                            result->AddComponent<SkinnedMeshRenderer>( animatorID );
                        }
                    }

                    SetupModelNode( result, createInfo.mModel, 0 );
                }
            }
        } catch ( ... ) {
            ( void )DestroyActorSingle( guid );
            throw;
        }

        return result;
    }

    auto World::PushActor( eastl::string_view name ) -> void {
        MKT_BEGIN_PROFILER();
        const ActorCreateInfo info{
            .mRoot = nullptr,
            .mName = eastl::string{ name },
        };

        PushActor( info );
    }

    auto World::CreateActor( eastl::string_view name ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const ActorCreateInfo info{
            .mRoot{ nullptr },
            .mName{ name },
            .mModel{ asset::ModelHandle::CreateEmpty() }
        };

        return CreateActor( info );
    }

    auto World::DestroyActorSingle( core::u64 entityID ) -> bool {
        MKT_BEGIN_PROFILER();
        Actor *entity{ FindByID( entityID ) };

        if ( !entity ) {
            return false;
        }

        // Deleting an organizational folder dissolves it, not its contents.
        if ( entity->HasComponent<GroupComponent>() ) {
            const auto members{ entity->GetComponent<GroupComponent>().GetChildren() };
            const auto enclosingGroup{ GetActorGroup( entityID ) };

            for ( const auto member: members ) {
                SetActorGroup( member, enclosingGroup );
            }
        }

        SetActorGroup( entityID, 0 );

        const auto &relation{ entity->GetComponent<RelationComponent>() };
        const auto parentID{ relation.GetParent() };
        // Children erase themselves from this relation, so traverse a snapshot.
        const auto children{ relation.GetChildren() };

        for ( const core::u64 childID: children ) {
            ( void )DestroyActorSingle( childID );
        }

        if ( parentID ) {
            if ( auto *parent{ FindByID( *parentID ) } ) {
                parent->GetComponent<RelationComponent>().mChildrenIDs.erase( entityID );
            }
        }
        // Behaviours' OnDestroy and managed OnDestroy can still read transforms here, before any
        // component is removed.
        for ( auto &system: mSystems ) {
            system->OnActorDestroying( *this, *entity );
        }

        // Removal callbacks still need the owning Entity. Dense-map iterators
        // cannot be kept across recursive erase operations; the pointer is stable.
        mRegistry.destroy( entity->Get() );
        mRootEntities.erase( entity );
        mHighlightedEntities.erase( entityID );

        if ( mHighlightRoot == entityID ) {
            mHighlightRoot = 0;
        }

        mEntities.erase( entityID );
        mTransformOrderDirty = true;
        mHierarchySignal->publish( true );
        return true;
    }

    auto World::ReparentActor( const core::u64 entityID, const core::u64 parentID ) -> bool {
        auto *entity{ FindByID( entityID ) };
        auto *parent{ parentID ? FindByID( parentID ) : nullptr };

        if ( !entity || ( parentID && !parent ) ||
             ( parent && parent->HasComponent<GroupComponent>() ) || WouldCreateHierarchyCycle( entityID, parentID ) ) {
            return false;
        }

        auto &relation{ entity->GetComponent<RelationComponent>() };

        if ( relation.mParent.value_or( 0 ) == parentID ) {
            return true;
        }
        // Reject cycles before mutating either endpoint. The step limit also
        // prevents an already malformed ancestor chain from trapping the editor.
        core::usize remaining{ mEntities.size() };

        for ( auto *ancestor{ parent }; ancestor; ) {
            if ( ancestor == entity || remaining-- == 0 ) {
                return false;
            }

            const auto id{ ancestor->GetComponent<RelationComponent>().GetParent() };
            ancestor = id ? FindByID( *id ) : nullptr;
        }
        // Allocate the new membership before erasing the old one.
        if ( parent ) {
            parent->GetComponent<RelationComponent>().mChildrenIDs.insert( entityID );
        }
        else {
            mRootEntities.insert( entity );
        }

        if ( auto *oldParent{ FindByID( relation.mParent.value_or( 0 ) ) } ) {
            oldParent->GetComponent<RelationComponent>().mChildrenIDs.erase( entityID );
        }
        else if ( !relation.mParent ) {
            mRootEntities.erase( entity );
        }

        relation.mParent = parentID ? eastl::make_optional( parentID ) : eastl::nullopt;
        NotifyHierarchyChanged( true );
        return true;
    }

    auto World::CreateGroup( eastl::string_view name, Actor *container ) -> Actor * {
        ActorCreateInfo info{};
        info.mName = name;
        info.mRoot = container;
        info.mEntityType = ActorType::eGrouping;
        return CreateActor( info );
    }

    auto World::GetActorGroup( core::u64 entityID ) const -> core::u64 {
        const auto *entity{ FindByID( entityID ) };
        return entity ? entity->GetComponent<RelationComponent>().mGroup.value_or( 0 ) : 0;
    }

    auto World::GetHierarchyParent( core::u64 entityID ) const -> core::u64 {
        const auto *entity{ FindByID( entityID ) };

        if ( !entity ) {
            return 0;
        }

        const auto &relation{ entity->GetComponent<RelationComponent>() };
        return relation.mGroup.value_or( relation.mParent.value_or( 0 ) );
    }

    auto World::WouldCreateHierarchyCycle( core::u64 entityID, core::u64 parentID ) const -> bool {
        eastl::vector<core::u64> pending{ parentID };
        ankerl::unordered_dense::set<core::u64> visited;

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();

            if ( !id ) {
                continue;
            }

            if ( id == entityID ) {
                return true;
            }

            if ( !visited.insert( id ).second ) {
                continue;
            }

            if ( const auto *ancestor{ FindByID( id ) } ) {
                const auto &relation{ ancestor->GetComponent<RelationComponent>() };
                // Check both graphs so removing a folder cannot expose a hidden cycle.
                if ( relation.mParent ) {
                    pending.push_back( *relation.mParent );
                }

                if ( relation.mGroup ) {
                    pending.push_back( *relation.mGroup );
                }
            }
        }

        return false;
    }

    auto World::SetActorGroup( core::u64 entityID, core::u64 groupID ) -> void {
        auto *entity{ FindByID( entityID ) };
        auto *group{ groupID ? FindByID( groupID ) : nullptr };

        if ( !entity || ( groupID && ( !group || !group->HasComponent<GroupComponent>() ) ) ||
             WouldCreateHierarchyCycle( entityID, groupID ) ) {
            return;
        }

        auto &relation{ entity->GetComponent<RelationComponent>() };

        if ( relation.mGroup.value_or( 0 ) == groupID ) {
            return;
        }

        if ( group ) {
            group->GetComponent<GroupComponent>().mChildren.insert( entityID );
        }

        if ( auto *previous{ FindByID( relation.mGroup.value_or( 0 ) ) } ) {
            previous->GetComponent<GroupComponent>().mChildren.erase( entityID );
        }

        relation.mGroup = groupID ? eastl::make_optional( groupID ) : eastl::nullopt;
        // Organizational edits do not invalidate the transform traversal.
        mHierarchySignal->publish( true );
    }

    auto World::MoveActorInHierarchy( core::u64 entityID, core::u64 targetID ) -> void {
        auto *entity{ FindByID( entityID ) };
        auto *target{ targetID ? FindByID( targetID ) : nullptr };

        if ( !entity || ( targetID && !target ) || WouldCreateHierarchyCycle( entityID, targetID ) ) {
            return;
        }

        if ( target && target->HasComponent<GroupComponent>() ) {
            SetActorGroup( entityID, targetID );
            return;
        }
        // Un-grouping an item at the root only removes its folder membership.
        // Its independently authored transform parent remains intact.
        if ( !targetID && GetActorGroup( entityID ) ) {
            SetActorGroup( entityID, 0 );
            return;
        }

        UpdateWorldTransformations();
        const auto parentWorld{ target ? target->GetComponent<TransformComponent>().GetWorldTransform() : core::float4x4{ 1.0f } };
        const auto determinant{ glm::determinant( parentWorld ) };

        if ( glm::abs( determinant ) <= 1e-6f ) {
            return;
        }

        auto local{ glm::inverse( parentWorld ) * entity->GetComponent<TransformComponent>().GetWorldTransform() };
        local[0][3] = local[1][3] = local[2][3] = 0.0f;
        local[3][3] = 1.0f;

        if ( !ReparentActor( entityID, targetID ) ) {
            return;
        }

        SetActorGroup( entityID, 0 );
        entity->GetComponent<TransformComponent>().SetTransform( local );
    }

    auto World::SetLocalTransform( core::u64 entityID, const core::float4x4 &local, bool transformChildren ) -> void {
        auto *entity{ FindByID( entityID ) };

        if ( !entity ) {
            return;
        }

        if ( local[0][3] != 0.0f || local[1][3] != 0.0f || local[2][3] != 0.0f || local[3][3] != 1.0f ) {
            return;
        }

        auto &transform{ entity->GetComponent<TransformComponent>() };

        if ( transform.GetTransform() == local ) {
            return;
        }

        eastl::vector<eastl::pair<TransformComponent *, core::float4x4>> children;
        const auto &childIDs{ entity->GetComponent<RelationComponent>().GetChildren() };

        if ( !transformChildren && !childIDs.empty() ) {
            const auto determinant{ glm::determinant( local ) };

            if ( determinant == 0.0f ) {
                return;
            }
            // Ancestor transforms cancel out, so no possibly stale world cache is needed.
            const auto compensation{ glm::inverse( local ) * transform.GetTransform() };
            children.reserve( childIDs.size() );

            for ( const auto childID: childIDs ) {
                auto *child{ FindByID( childID ) };

                if ( !child ) {
                    return;
                }

                auto &childTransform{ child->GetComponent<TransformComponent>() };
                auto corrected{ compensation * childTransform.GetTransform() };
                corrected[0][3] = corrected[1][3] = corrected[2][3] = 0.0f;
                corrected[3][3] = 1.0f;
                children.emplace_back( &childTransform, corrected );
            }
        }
        // Validate the entire edit before committing. Keeping direct children fixed
        // also keeps their descendants fixed, without altering hierarchy membership.
        transform.SetTransform( local );

        for ( auto &[child, corrected]: children ) {
            child->SetTransform( corrected );
        }
    }

    auto World::GetHierarchySignal() const -> eastl::shared_ptr<HierarchySignal> {
        return mHierarchySignal;
    }

    auto World::NotifyHierarchyChanged( bool structureChanged ) -> void {
        mHighlightsDirty |= structureChanged;
        mTransformOrderDirty |= structureChanged;
        mHierarchySignal->publish( structureChanged );
    }

    auto World::SetHighlightRoot( const core::u64 uniqueID ) -> void {
        SetHighlightRoots( uniqueID ? eastl::vector<core::u64>{ uniqueID } : eastl::vector<core::u64>{} );
    }

    auto World::SetHighlightRoots( const eastl::vector<core::u64> &roots ) -> void {
        MKT_BEGIN_PROFILER();
        const auto uniqueID{ roots.empty() ? 0 : roots.front() };
        if ( mHighlightRoots == roots && !mHighlightsDirty ) {
            return;
        }

        // Discover new membership while retaining shared descendants' flags;
        // only the symmetric difference of the two sets is written.
        // Scratch storage is retained between changes to avoid allocation churn.
        mNextHighlightedEntities.clear();
        mHighlightPending.clear();

        mHighlightRoots = roots;
        for ( const auto id: roots ) {
            if ( id && FindByID( id ) ) {
                mHighlightPending.push_back( id );
            }
        }
        while ( !mHighlightPending.empty() ) {
            const core::u64 id{ mHighlightPending.back() };
            mHighlightPending.pop_back();
            auto *entity{ FindByID( id ) };

            if ( !entity || !mNextHighlightedEntities.insert( id ).second ) {
                continue;
            }

            if ( mHighlightedEntities.insert( id ).second ) {
                entity->GetComponent<HighlightComponent>().SetHighlighted( true );
            }

            for ( const core::u64 child: entity->GetComponent<RelationComponent>().GetChildren() ) {
                mHighlightPending.push_back( child );
            }
        }

        for ( auto it{ mHighlightedEntities.begin() }; it != mHighlightedEntities.end(); ) {
            const core::u64 id{ *it };

            if ( !mNextHighlightedEntities.contains( id ) ) {
                if ( auto *entity{ FindByID( id ) } ) {
                    entity->GetComponent<HighlightComponent>().SetHighlighted( false );
                }

                it = mHighlightedEntities.erase( it );
            }
            else {
                ++it;
            }
        }

        mHighlightRoot = mHighlightedEntities.contains( uniqueID ) ? uniqueID : 0;
        mHighlightsDirty = false;
    }

    auto World::WorkerDestroyActor( core::u64 entityID ) -> void {
        MKT_BEGIN_PROFILER();
        RemoveActor( entityID );
    }

    auto World::AddSingleActorWithRoot( Actor *root, asset::ModelHandle model, core::i32 index, core::u64 animatorID ) -> void {
        MKT_BEGIN_PROFILER();
        eastl::string name{ model->GetMeshNode( index ).GetName() };

        if ( name.empty() ) {
            name = string::Format( "{} ({})", model->GetName(), index );
        }

        const ActorCreateInfo entityCreateInfo{
            .mRoot = root,
            .mName = name.c_str()
        };

        if ( Actor * child{ CreateActor( entityCreateInfo ) } ) {
            if ( !model.IsEmpty() && model->IsSkinned() && model->GetMeshNode( index ).HasGeometry() ) {
                child->AddComponent<SkinnedMeshRenderer>( animatorID );
            }

            SetupModelNode( child, model, index );
        }
    }

    auto World::RemoveActor( core::u64 uniqueID ) -> void {
        MKT_BEGIN_PROFILER();
        const std::lock_guard lock{ mCommandQueueMutex };
        mEntityCommands.push_back( { .mType = ActorCommand::Type::eDestroy, .mEntityID = uniqueID } );
    }

    auto World::RemoveActorNow( core::u64 uniqueID ) -> bool {
        MKT_BEGIN_PROFILER();
        return DestroyActorSingle( uniqueID );
    }

    auto World::ApplyQueuedRemovals() -> void {
        MKT_BEGIN_PROFILER();
        CollectEntityCommands();
        ProcessDestroyCommands();
    }

    auto World::CancelQueuedActor( core::u64 uniqueID ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto queued = [uniqueID]( const ActorCommand &command ) -> bool {
            return command.mType == ActorCommand::Type::eCreate &&
                   ( command.mCreateInfo.mGuid == uniqueID || command.mModelRootID == uniqueID );
        };

        const std::lock_guard lock{ mCommandQueueMutex };
        const auto count{ mEntityCommands.size() + mPendingEntityCommands.size() };

        eastl::erase_if( mEntityCommands, queued );
        eastl::erase_if( mPendingEntityCommands, queued );

        return count != mEntityCommands.size() + mPendingEntityCommands.size();
    }

    auto World::FindByHandle( entt::entity handle ) -> Actor * {
        MKT_BEGIN_PROFILER();
        // Resolve through the registry's sparse set and GUID hash table instead
        // of scanning every entity for script and physics callbacks.
        if ( !mRegistry.valid( handle ) ) {
            return nullptr;
        }

        const auto *tag{ mRegistry.try_get<TagComponent>( handle ) };
        return tag ? FindByID( tag->GetGuid() ) : nullptr;
    }

    auto World::FindByID( const core::u64 uniqueID ) const -> const Actor * {
        MKT_BEGIN_PROFILER();
        const auto it{ mEntities.find( uniqueID ) };
        return it != mEntities.end() ? it->second.get() : nullptr;
    }

    auto World::ExistsByID( const core::u64 uniqueID ) -> bool {
        MKT_BEGIN_PROFILER();
        return FindByID( uniqueID ) != nullptr;
    }

    auto World::DuplicateActor( Actor *other ) -> Actor * {
        MKT_BEGIN_PROFILER();

        if ( !other || other->mRegistry != &mRegistry || !other->IsValid() ) {
            return nullptr;
        }

        const auto parentID{ other->GetComponent<RelationComponent>().GetParent() };
        Actor *parent{ parentID ? FindByID( *parentID ) : nullptr };
        ankerl::unordered_dense::map<core::u64, core::u64> animatorIDs{};
        ankerl::unordered_dense::map<core::u64, core::u64> entityIDs{};
        // Capture the original closure before creating anything. A grouped member
        // may retain a transform parent that is also being cloned; temporary new
        // children must not be mistaken for additional source entities.
        ankerl::unordered_dense::set<core::u64> sourceEntities;
        eastl::vector<core::u64> pending{ other->GetComponent<TagComponent>().GetGuid() };

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();
            const auto *source{ FindByID( id ) };

            if ( !source || !sourceEntities.insert( id ).second ) {
                continue;
            }

            for ( const auto child: source->GetComponent<RelationComponent>().GetChildren() ) {
                pending.push_back( child );
            }

            if ( source->HasComponent<GroupComponent>() ) {
                for ( const auto member: source->GetComponent<GroupComponent>().GetChildren() ) {
                    pending.push_back( member );
                }
            }
        }

        auto duplicate{ [&]( auto &&self, Actor *source, Actor *root ) -> Actor * {
            const auto sourceID{ source->GetComponent<TagComponent>().GetGuid() };

            if ( const auto found{ entityIDs.find( sourceID ) }; found != entityIDs.end() ) {
                return FindByID( found->second );
            }

            ActorCreateInfo info{};
            info.mName = source->GetComponent<TagComponent>().GetTag();
            info.mRoot = root;
            info.mEntityType = source->GetType();

            Actor *result{ CreateActorDefault( info ) };
            const core::u64 id{ result->GetComponent<TagComponent>().GetGuid() };

            try {
                entityIDs.emplace( sourceID, id );
                result->GetComponent<TransformComponent>() = source->GetComponent<TransformComponent>();
                result->GetComponent<TagComponent>().SetActive( source->GetComponent<TagComponent>().IsActive() );
                result->GetComponent<TagComponent>().SetStatic( source->GetComponent<TagComponent>().IsStatic() );
                result->GetComponent<TagComponent>().SetActorTag( source->GetComponent<TagComponent>().GetActorTag() );
                result->GetComponent<TagComponent>().SetLayer( source->GetComponent<TagComponent>().GetLayer() );

                const auto copy{ [&]<typename Component>() {
                    if ( source->HasComponent<Component>() ) {
                        result->AddComponent<Component>( source->GetComponent<Component>() );
                    }
                } };

                copy.template operator()<MeshComponent>();

                if ( const auto pending{ GetModelCreationProgress( source->GetComponent<TagComponent>().GetGuid() ) } ) {
                    ResumeModelCreation( id, pending->mReference, pending->mNextMesh );
                }

                copy.template operator()<MaterialComponent>();
                copy.template operator()<LightComponent>();
                copy.template operator()<CameraComponent>();
                copy.template operator()<TextComponent>();
                copy.template operator()<CanvasComponent>();
                copy.template operator()<PostProcessMaterialComponent>();
                copy.template operator()<PostProcessVolumeComponent>();
                copy.template operator()<AudioSourceComponent>();
                copy.template operator()<VideoComponent>();
                copy.template operator()<TextureRenderComponent>();
                copy.template operator()<AudioMixerComponent>();
                copy.template operator()<AudioMixerGroupComponent>();
                copy.template operator()<AudioListenerComponent>();
                copy.template operator()<SpriteRendererComponent>();
                copy.template operator()<TilemapComponent>();
                copy.template operator()<DecalComponent>();
                copy.template operator()<ReflectionProbeComponent>();
                copy.template operator()<SpringArmComponent>();
                copy.template operator()<CameraShakeSourceComponent>();
                copy.template operator()<UiDocumentComponent>();
                // Instance copying shares the recipe but starts with no live particles.
                copy.template operator()<particles::ParticleSimulatorComponent>();
                copy.template operator()<CloudComponent>();
                copy.template operator()<CloudInteractionComponent>();
                copy.template operator()<FogComponent>();
                copy.template operator()<WaterRenderComponent>();
                copy.template operator()<WaterSimulationComponent>();
                copy.template operator()<WaterInteractorComponent>();
                copy.template operator()<LandscapeComponent>();
                copy.template operator()<KeyframeAnimationComponent>();

                if ( source->HasComponent<KeyframeAnimationComponent>() ) {
                    const auto &animation{ source->GetComponent<KeyframeAnimationComponent>() };

                    if ( animation.IsPreviewing() ) {
                        result->GetComponent<TransformComponent>().SetTransform( animation.GetRestTransform() );

                        if ( result->HasComponent<LightComponent>() ) {
                            animation.RestoreLightProperties( result->GetComponent<LightComponent>() );
                        }
                    }
                }

                if ( source->HasComponent<SkyLightComponent>() ) {
                    result->AddComponent<SkyLightComponent>( source->GetComponent<SkyLightComponent>() );
                }

                if ( source->HasComponent<SkyboxMaterialComponent>() ) {
                    auto &skybox{ result->AddComponent<SkyboxMaterialComponent>() };
                    skybox.SetMaterial( source->GetComponent<SkyboxMaterialComponent>().GetMaterial() );
                }

                // Behaviours are plain data: the copy gets its own instances from the behaviour system.
                if ( source->HasComponent<BehaviourComponent>() ) {
                    result->AddComponent<BehaviourComponent>( source->GetComponent<BehaviourComponent>() );
                }

                core::u64 sourceAnimator{};

                if ( source->HasComponent<AnimatorComponent>() ) {
                    sourceAnimator = source->GetComponent<AnimatorComponent>().GetAnimatorID();
                }
                else if ( source->HasComponent<SkinnedMeshRenderer>() ) {
                    sourceAnimator = source->GetComponent<SkinnedMeshRenderer>().GetAnimatorID();
                }

                if ( sourceAnimator ) {
                    auto &animations{ mAnimation };
                    const auto *original{ animations.Find( sourceAnimator ) };

                    if ( original ) {
                        auto mapped{ animatorIDs.find( sourceAnimator ) };
                        core::u64 animatorID{};

                        if ( mapped != animatorIDs.end() ) {
                            animatorID = mapped->second;
                        }
                        else {
                            animatorID = animations.Create( original->GetModel() );

                            try {
                                result->AddComponent<AnimatorComponent>( animatorID );
                            } catch ( ... ) {
                                animations.Destroy( animatorID );
                                throw;
                            }

                            auto *animator{ animations.Find( animatorID ) };

                            if ( !animator ) {
                                MKT_THROW_RUNTIME_ERROR( "Cannot duplicate animator" );
                            }

                            animator->GetController() = original->GetController();
                            animator->SetTransitionDuration( original->GetTransitionDuration() );
                            animator->GetAimConstraints() = original->GetAimConstraints();
                            animator->GetTwoBoneConstraints() = original->GetTwoBoneConstraints();

                            for ( const auto &[name, clip]: original->GetAnimationList() ) {
                                if ( clip.get() == original->GetCurrentAnimation() ) {
                                    animator->SetCurrentAnimation( name );
                                    break;
                                }
                            }

                            if ( auto external{ original->GetAnimationAsset() } ) {
                                animator->SetAnimation( external, original->GetAnimationReference() );
                                animator->StopCurrentAnimation();
                            }

                            if ( original->GetControllerPlayback().IsPlaying() ) {
                                ( void )animator->PlayController();
                            }
                            else if ( original->IsPlaying() ) {
                                animator->PlayCurrentAnimation();
                            }

                            animator->EvaluatePose();
                            animatorIDs.emplace( sourceAnimator, animatorID );
                        }

                        if ( source->HasComponent<SkinnedMeshRenderer>() ) {
                            result->AddComponent<SkinnedMeshRenderer>( animatorID );
                        }
                    }
                }

                copy.template operator()<BoxColliderComponent>();
                copy.template operator()<SphereColliderComponent>();
                copy.template operator()<CapsuleColliderComponent>();
                copy.template operator()<MeshColliderComponent>();
                CopyPhysicsComponents( *source, *result );
                // Copy shapes before bodies so the default collider cannot replace them.
                copy.template operator()<RigidBodyComponent>();
                copy.template operator()<VehicleComponent>();
                copy.template operator()<VehicleWheelComponent>();
                copy.template operator()<BridgeSegmentComponent>();

                if ( result->HasComponent<VehicleComponent>() ) {
                    auto &vehicle{ result->GetComponent<VehicleComponent>() };
                    vehicle.mThrottle = vehicle.mSteer = vehicle.mBrake = vehicle.mHandBrake = 0.0f;
                }

                if ( source->HasComponent<RigidBodyComponent>() &&
                     !source->HasAnyOfComponents<BoxColliderComponent, SphereColliderComponent, CapsuleColliderComponent, MeshColliderComponent>() ) {
                    result->RemoveComponent<BoxColliderComponent>();
                }

                const auto children{ source->GetComponent<RelationComponent>().GetChildren() };

                for ( const core::u64 child: children ) {
                    if ( !sourceEntities.contains( child ) ) {
                        continue;
                    }

                    if ( auto *entity{ FindByID( child ) } ) {
                        self( self, entity, result );
                    }
                }

                if ( source->HasComponent<GroupComponent>() ) {
                    const auto members{ source->GetComponent<GroupComponent>().GetChildren() };

                    for ( const auto member: members ) {
                        if ( auto *entity{ FindByID( member ) } ) {
                            // Keep an external transform parent until all internal IDs can be remapped.
                            self( self, entity, FindByID( entity->GetComponent<RelationComponent>().GetParent().value_or( 0 ) ) );
                        }
                    }
                }

                return result;
            } catch ( ... ) {
                ( void )DestroyActorSingle( id );
                throw;
            }
        } };

        try {
            auto *result{ duplicate( duplicate, other, parent ) };

            for ( const auto &[source, destination]: entityIDs ) {
                const auto originalParent{ FindByID( source )->GetComponent<RelationComponent>().GetParent().value_or( 0 ) };

                if ( const auto found{ entityIDs.find( originalParent ) }; found != entityIDs.end() ) {
                    ( void )ReparentActor( destination, found->second );
                }

                auto *copy{ FindByID( destination ) };
                if ( const auto *sourceActor{ FindByID( source ) }; sourceActor->HasComponent<PrefabInstanceComponent>() ) {
                    copy->AddComponent<PrefabInstanceComponent>( sourceActor->GetComponent<PrefabInstanceComponent>() );
                }

                if ( const auto *sourceActor{ FindByID( source ) }; sourceActor->HasComponent<StreamingComponent>() ) {
                    copy->AddComponent<StreamingComponent>( sourceActor->GetComponent<StreamingComponent>() );
                }

                if ( const auto *sourceActor{ FindByID( source ) }; sourceActor->HasComponent<GroomComponent>() ) {
                    copy->AddComponent<GroomComponent>( sourceActor->GetComponent<GroomComponent>() );
                }

                RemapPhysicsEntities( *copy, [&]( core::u64 id ) {
                    const auto found{ entityIDs.find( id ) };
                    return found == entityIDs.end() ? id : found->second;
                } );
                const auto remap = [&]( core::u64 &id ) {
                    if ( const auto found{ entityIDs.find( id ) }; found != entityIDs.end() ) {
                        id = found->second;
                    }
                };

                if ( copy->HasComponent<PostProcessMaterialComponent>() ) {
                    auto &component{ copy->GetComponent<PostProcessMaterialComponent>() };
                    auto cameraID{ component.GetCameraEntityID() };
                    remap( cameraID );
                    component.SetCameraEntityID( cameraID );
                }

                if ( copy->HasComponent<PostProcessVolumeComponent>() ) {
                    auto &volume{ copy->GetComponent<PostProcessVolumeComponent>() };
                    auto sourceID{ volume.GetSceneMaterialEntityID() };
                    remap( sourceID );
                    volume.SetSceneMaterialEntityID( sourceID );
                }

                if ( copy->HasComponent<CameraComponent>() && copy->GetComponent<CameraComponent>().HasCamera() ) {
                    auto &camera{ copy->GetComponent<CameraComponent>().GetCamera() };
                    auto exposure{ camera.GetAutoExposureSettings() };
                    remap( exposure.mVolumeEntityID );
                    camera.SetAutoExposureSettings( exposure );
                    camera.ResetAutoExposure();
                }

                if ( copy->HasComponent<TextureRenderComponent>() ) {
                    auto &component{ copy->GetComponent<TextureRenderComponent>() };
                    auto cameraID{ component.GetCameraEntityID() };
                    remap( cameraID );
                    auto *cameraEntity{ FindByID( cameraID ) };

                    if ( cameraEntity && cameraEntity->HasComponent<CameraComponent>() ) {
                        const auto &camera{ cameraEntity->GetComponent<CameraComponent>() };
                        component.SetCamera( camera.HasCamera() ? &camera.GetCamera() : nullptr, cameraID );
                    }
                }

                if ( copy->HasComponent<LightComponent>() ) {
                    auto &area{ copy->GetComponent<LightComponent>().Get<renderer::AreaLight>() };
                    auto sourceID{ area.GetEmissionSourceEntityID() };
                    remap( sourceID );
                    area.SetEmissionSourceEntityID( sourceID );
                }

                if ( copy->HasComponent<AudioSourceComponent>() ) {
                    remap( copy->GetComponent<AudioSourceComponent>().mOutputID );
                }

                if ( copy->HasComponent<AudioMixerGroupComponent>() ) {
                    auto &group{ copy->GetComponent<AudioMixerGroupComponent>() };
                    remap( group.mMixerID );
                    remap( group.mOutputID );
                }
            }

            for ( const auto &[source, destination]: entityIDs ) {
                const auto originalGroup{ GetActorGroup( source ) };

                if ( originalGroup ) {
                    const auto found{ entityIDs.find( originalGroup ) };
                    SetActorGroup( destination, found != entityIDs.end() ? found->second : originalGroup );
                }
            }

            return result;
        } catch ( ... ) {
            for ( const auto &[source, destination]: entityIDs ) {
                ( void )DestroyActorSingle( destination );
            }

            throw;
        }
    }


    auto World::CreateActor( const ActorCreateInfo &createInfo ) -> Actor * {
        MKT_BEGIN_PROFILER();
        return CreateActorSingle( createInfo );
    }


    auto World::PushActor( const ActorCreateInfo &createInfo ) -> void {
        MKT_BEGIN_PROFILER();
        ActorCommand command{ .mCreateInfo = createInfo };

        // The caller keeps the parent alive while enqueueing. Only its ID crosses
        // the deferred boundary; resolve it again when the scene drains the queue.
        if ( createInfo.mRoot ) {
            if ( createInfo.mRoot->mRegistry != &mRegistry ) {
                MKT_THROW_RUNTIME_ERROR( "Entity parent belongs to another scene" );
            }

            command.mParentID = createInfo.mRoot->GetComponent<TagComponent>().GetGuid();
        }

        command.mCreateInfo.mRoot = nullptr;
        const std::lock_guard lock{ mCommandQueueMutex };
        mEntityCommands.push_back( eastl::move( command ) );
    }


    auto World::CreateActor( Actor *root, eastl::string_view name ) -> Actor * {
        MKT_BEGIN_PROFILER();
        const ActorCreateInfo info{
            .mRoot{ root },
            .mName{ name },
            .mModel{ asset::ModelHandle::CreateEmpty() }
        };

        return CreateActor( info );
    }


    auto World::UpdateStreamingView( const void *owner, const Camera &camera, bool retainDistant ) const -> void {
        MKT_BEGIN_PROFILER();

        auto view{ eastl::find_if( mStreamingViews.begin(), mStreamingViews.end(),
            [owner]( const StreamingView &candidate ) {
                return candidate.mOwner == owner;
            } ) };

        if ( view == mStreamingViews.end() ) {
            mStreamingViews.emplace_back();
            view = mStreamingViews.end() - 1;
        }

        // Keep some margin beyond the far plane to avoid dropping meshes at the
        // visible boundary. Views that retain distant geometry bypass this range.
        constexpr core::f32 rangeMargin{ 1.25f };
        const core::f32 range{ retainDistant ? std::numeric_limits<core::f32>::max() : camera.GetFarPlane() * rangeMargin };

        view->mOwner = owner;
        view->mPosition = camera.GetPosition();
        view->mRange = range;
        view->mLastSeen = std::chrono::steady_clock::now();
    }


    auto World::IsMeshResidencyRequired( entt::entity entity, const MeshComponent &mesh,
        const TransformComponent &transform, const TagComponent &tag ) const -> bool {
        // Without a live view, retain meshes. Physics and animation also need
        // their data independently of visibility, including inactive entities.
        if ( mStreamingViews.empty() ||
             mRegistry.any_of<MeshColliderComponent, RigidBodyComponent, SkinnedMeshRenderer>( entity ) ) {
            return true;
        }

        if ( const auto *highlight{ mRegistry.try_get<HighlightComponent>( entity ) } ) {
            if ( highlight->IsHighlighted() ) {
                return true;
            }
        }

        if ( !tag.IsActive() ) {
            return false;
        }

        // Transform the local bounds into a conservative world-space sphere.
        // Absolute basis vectors account for rotation and non-uniform scale.
        const auto &world{ transform.GetWorldTransform() };
        const auto &localExtent{ mesh.GetStreamingExtent() };
        const core::float3 center{ world * core::float4{ mesh.GetStreamingCenter(), 1.0f } };

        const core::float3 worldExtent{
            glm::abs( core::float3{ world[0] } ) * localExtent.x +
            glm::abs( core::float3{ world[1] } ) * localExtent.y +
            glm::abs( core::float3{ world[2] } ) * localExtent.z
        };
        const core::f32 radius{ glm::length( worldExtent ) };

        // A mesh stays resident if any active view needs it.
        for ( const auto &view: mStreamingViews ) {
            if ( glm::distance( center, view.mPosition ) <= view.mRange + radius ) {
                return true;
            }
        }

        return false;
    }


    auto World::UpdateMeshResidency() -> void {
        MKT_BEGIN_PROFILER();

        constexpr std::chrono::milliseconds updateInterval{ 250 };
        constexpr std::chrono::seconds viewTimeout{ 2 };
        const auto now{ std::chrono::steady_clock::now() };

        if ( now - mResidencyUpdate < updateInterval ) {
            return;
        }

        mResidencyUpdate = now;

        // Views refresh their timestamp when rendered. Remove views belonging
        // to closed or inactive panels before calculating the remaining demand.
        eastl::erase_if( mStreamingViews, [now, viewTimeout]( const StreamingView &view ) {
            return now - view.mLastSeen > viewTimeout;
        } );

        ankerl::unordered_dense::set<const asset::Model *> residentModels{};
        const auto meshes{ mRegistry.view<MeshComponent, TransformComponent, TagComponent>() };

        for ( auto [entity, mesh, transform, tag]: meshes.each() ) {
            const bool requiresResidency{ IsMeshResidencyRequired( entity, mesh, transform, tag ) };
            mesh.UpdateResidency( requiresResidency );

            if ( const auto model{ mesh.GetModel() } ) {
                residentModels.insert( model.GetPtr() );
            }

            // Texture residency follows the same demand as the owning mesh.
            auto *materialComponent{ mRegistry.try_get<MaterialComponent>( entity ) };

            if ( !materialComponent ) {
                continue;
            }

            if ( auto *surfaceMaterial{ dynamic_cast<material::SurfaceMaterial *>( materialComponent->GetMaterial().GetPtr() ) } ) {
                surfaceMaterial->UpdateTextureResidency( requiresResidency );
            }
        }

        // An emitting rectangle can light visible receivers while its own
        // mesh is culled, or have a material without any visible mesh at all.
        for ( auto [entity, light, tag]: mRegistry.view<LightComponent, TagComponent>().each() ) {
            if ( !light.IsTypeActive( renderer::LightType::eAreaLight ) ) {
                continue;
            }
            const auto &area{ light.Get<renderer::AreaLight>() };
            const auto *selected{ FindByID( area.GetEmissionSourceEntityID() ) };
            const auto sourceEntity{ area.GetEmissionSourceEntityID() ? ( selected ? selected->Get() : entt::null ) : entity };
            const auto *source{ mRegistry.try_get<MaterialComponent>( sourceEntity ) };
            if ( auto *surface{ source ? dynamic_cast<material::SurfaceMaterial *>( source->GetMaterial().GetPtr() ) : nullptr } ) {
                surface->UpdateTextureResidency( tag.IsActive() && area.GetShape() == renderer::AreaLightShape::eRectangle &&
                                                 area.IsMaterialEmissionEnabled() );
            }
        }

        // The material-sharing cache must not keep a model alive after its last
        // mesh unloads, otherwise the streaming system cannot evict the model.
        for ( auto entry{ mImportedMaterials.begin() }; entry != mImportedMaterials.end(); ) {
            if ( !residentModels.contains( entry->first ) ) {
                entry = mImportedMaterials.erase( entry );
            }
            else {
                ++entry;
            }
        }
    }


    auto World::GetModelCreationProgress( core::u64 rootID ) const -> eastl::optional<ModelCreationProgress> {
        MKT_BEGIN_PROFILER();

        // Workers only append to the incoming queue. Active commands belong to
        // the scene thread, where the inspector and serialization read them.
        const std::lock_guard lock{ mCommandQueueMutex };

        for ( const auto *commands: { &mPendingEntityCommands, &mEntityCommands } ) {
            for ( const auto &command: *commands ) {
                if ( command.mType != ActorCommand::Type::eCreate || command.mModelRootID != rootID ) {
                    continue;
                }

                auto reference{ command.mCreateInfo.mModelAsset };

                if ( !reference.GetID() && command.mCreateInfo.mModel ) {
                    reference = asset::AssetRef<asset::Model>{ command.mCreateInfo.mModel->GetPath() };
                }

                return ModelCreationProgress{
                    .mError = command.mModelRequest.GetError(),
                    .mNextMesh = command.mNextMesh,
                    .mReference = reference,
                    .mState = command.mCreateInfo.mModel ? asset::AssetState::eReady : command.mModelRequest.GetState(),
                };
            }
        }

        return eastl::nullopt;
    }


    auto World::HasPendingActorCommands() const -> bool {
        const std::lock_guard lock{ mCommandQueueMutex };
        return !mEntityCommands.empty() || !mPendingEntityCommands.empty();
    }


    auto World::ResumeModelCreation( core::u64 rootID, const asset::AssetRef<asset::Model> &reference, core::usize nextMesh ) -> void {
        MKT_BEGIN_PROFILER();

        ActorCommand command{};
        command.mCreateInfo.mModelAsset = reference;
        command.mModelRootID = rootID;
        command.mNextMesh = nextMesh;

        const std::lock_guard lock{ mCommandQueueMutex };
        mEntityCommands.push_back( eastl::move( command ) );
    }


    auto World::CollectEntityCommands() -> void {
        MKT_BEGIN_PROFILER();

        // Drain new work every frame, even while older imports are waiting.
        const std::lock_guard lock{ mCommandQueueMutex };

        // Appends, mEntityCommands might not be
        // empty we cannot simply swap
        for ( auto &command: mEntityCommands ) {
            mPendingEntityCommands.push_back( eastl::move( command ) );
        }

        mEntityCommands.clear();
    }


    auto World::ProcessDestroyCommands() -> void {
        MKT_BEGIN_PROFILER();
        const auto generation{ mCommandGeneration };

        // Deletions must not wait behind an import or its entity creation budget.
        for ( core::usize index{}; index < mPendingEntityCommands.size(); ) {
            if ( mPendingEntityCommands[index].mType != ActorCommand::Type::eDestroy ) {
                ++index;
                continue;
            }

            const auto id{ mPendingEntityCommands[index].mEntityID };
            mPendingEntityCommands.erase( mPendingEntityCommands.begin() + index );
            ( void )DestroyActorSingle( id );

            if ( generation != mCommandGeneration ) {
                return;
            }
        }

        // Drop requests and model references for deleted roots or parents now,
        // even if this frame has no time left for creating entities.
        eastl::erase_if( mPendingEntityCommands,
            [this]( const ActorCommand &command ) {
                return command.mModelRootID ? !FindByID( command.mModelRootID ) : command.mParentID && !FindByID( command.mParentID );
            } );
    }


    auto World::ResolveCommandModel( ActorCommand &command ) -> asset::ModelHandle {
        MKT_BEGIN_PROFILER();

        if ( command.mCreateInfo.mModel ) {
            return command.mCreateInfo.mModel;
        }

        // A retry invalidates the registry entry. Start a new request while
        // preserving the root and any mesh children already created.
        if ( command.mModelRequest.GetState() == asset::AssetState::eUnloaded ) {
            command.mModelRequest = asset::AssetRegistryService::Get()->Load<asset::Model>( command.mCreateInfo.mModelAsset );
            command.mFailureReported = false;
        }

        if ( command.mModelRequest.GetState() == asset::AssetState::eFailed && !command.mFailureReported ) {
            MKT_CORE_LOGGER_ERROR( "Cannot stream model '{}': {}", command.mCreateInfo.mModelAsset.GetPath().GetC_Str(), command.mModelRequest.GetError() );
            command.mFailureReported = true;
        }

        return command.mModelRequest.GetIfReady();
    }


    auto World::ProcessCreateCommand( ActorCommand &command, core::usize &created ) -> bool {
        MKT_BEGIN_PROFILER();

        const bool expandModel{
            command.mCreateInfo.mModelAsset.GetID() ||
            ( command.mCreateInfo.mModel && command.mCreateInfo.mModel->GetMeshNodeCount() > 1 )
        };

        if ( !expandModel ) {
            auto info{ command.mCreateInfo };
            info.mRoot = command.mParentID ? FindByID( command.mParentID ) : nullptr;

            if ( !command.mParentID || info.mRoot ) {
                ( void )CreateActorSingle( info );
                ++created;
            }

            return true;
        }

        // Publish a selectable root immediately. The command owns the loading
        // request and expansion cursor until all of its mesh children exist.
        if ( !command.mModelRootID ) {
            auto info{ command.mCreateInfo };
            info.mRoot = command.mParentID ? FindByID( command.mParentID ) : nullptr;

            if ( command.mParentID && !info.mRoot ) {
                return true;
            }

            info.mModel.Reset();
            auto *root{ CreateActorSingle( info ) };

            command.mModelRootID = root->GetComponent<TagComponent>().GetGuid();

            ++created;
            return false;
        }

        auto *root{ FindByID( command.mModelRootID ) };

        if ( !root ) {
            return true;
        }

        const auto model{ ResolveCommandModel( command ) };

        if ( !model ) {
            return false;
        }

        root->SetType( ActorType::eMesh );

        if ( model->IsSkinned() ) {
            if ( !root->HasComponent<AnimatorComponent>() ) {
                root->AddComponent<AnimatorComponent>( mAnimation.Create( model ) );
            }

            command.mAnimatorID = root->GetComponent<AnimatorComponent>().GetAnimatorID();
        }

        // Create one child per visit so ready imports share the frame budget.
        if ( command.mNextMesh < model->GetMeshNodeCount() ) {
            AddSingleActorWithRoot( root, model, core::as<core::i32>( command.mNextMesh ), command.mAnimatorID );
            ++command.mNextMesh;
            ++created;
        }

        return command.mNextMesh >= model->GetMeshNodeCount();
    }

    auto World::ProcessPendingCommands() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mProcessingEntityCommands ) {
            return;
        }

        mProcessingEntityCommands = true;
        struct Guard {
            bool &mProcessing;
            ~Guard() {
                mProcessing = false;
            }
        } guard{ mProcessingEntityCommands };

        const auto generation{ mCommandGeneration };

        CollectEntityCommands();
        ProcessDestroyCommands();

        if ( generation != mCommandGeneration ) {
            mPendingEntityCommands.clear();
            return;
        }

        constexpr core::usize maximumEntities{ 128 };
        constexpr std::chrono::milliseconds creationBudget{ 2 };
        const auto start{ std::chrono::steady_clock::now() };
        core::usize created{};

        // Visit waiting requests once, but keep advancing ready commands while
        // the shared budget permits. A pending load never blocks the next command.
        while ( !mPendingEntityCommands.empty() ) {
            const auto previousCount{ created };

            for ( core::usize index{}; index < mPendingEntityCommands.size(); ) {
                auto &command{ mPendingEntityCommands[index] };
                bool complete{};

                try {
                    complete = ProcessCreateCommand( command, created );
                } catch ( ... ) {
                    // Retire a failed command before cleanup can invoke callbacks.
                    const auto rootID{ command.mModelRootID };
                    mPendingEntityCommands.erase( mPendingEntityCommands.begin() + index );

                    if ( rootID && generation == mCommandGeneration ) {
                        ( void )DestroyActorSingle( rootID );
                    }

                    if ( generation != mCommandGeneration ) {
                        mPendingEntityCommands.clear();
                    }

                    throw;
                }

                if ( generation != mCommandGeneration ) {
                    mPendingEntityCommands.clear();
                    return;
                }

                if ( complete ) {
                    mPendingEntityCommands.erase( mPendingEntityCommands.begin() + index );
                }
                else {
                    ++index;
                }

                if ( created >= maximumEntities || std::chrono::steady_clock::now() - start >= creationBudget ) {
                    return;
                }
            }

            if ( created == previousCount ) {
                break;
            }
        }
    }

    auto World::WorkerCreateActor( const ActorCreateInfo &info ) -> void {
        MKT_BEGIN_PROFILER();
        PushActor( info );
    }

    auto ActorCreateInfo::SetName( eastl::string_view name ) -> ActorCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mName = name;
        return *this;
    }

    auto ActorCreateInfo::SetRoot( Actor *root ) -> ActorCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mRoot = root;
        return *this;
    }

    auto ActorCreateInfo::SetModel( asset::ModelHandle modelMesh ) -> ActorCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mModel = modelMesh;
        return *this;
    }

    auto World::BindGeometryChanges( entt::registry &registry, entt::entity entity ) -> void {
        // Bind freshly constructed/replaced components without retaining addresses
        // into EnTT storage. Storage moves carry the binding with the component.
        const auto bind = [&]<typename Component>() {
            if ( auto *component{ registry.try_get<Component>( entity ) } ) {
                component->BindGeometryChanges( mGeometryChanges, entity );
            }
        };
        bind.template operator()<TagComponent>();
        bind.template operator()<TransformComponent>();
        bind.template operator()<MeshComponent>();
        bind.template operator()<MaterialComponent>();
        bind.template operator()<HighlightComponent>();
    }

    auto World::OnGeometryDataChanged( entt::registry &registry, entt::entity entity ) -> void {
        BindGeometryChanges( registry, entity );
        mGeometryChanges->Notify( entity, false );
    }

    auto World::OnGeometryMembershipChanged( entt::registry &registry, entt::entity entity ) -> void {
        BindGeometryChanges( registry, entity );
        mGeometryChanges->Notify( entity, true );
        if ( mGeometryCache ) {
            mGeometryCache->InvalidateMembership( entity );
        }
    }

    auto World::OnTransformStorageChanged( entt::registry &, entt::entity ) -> void {
        mTransformOrderDirty = true;
    }

    auto World::RebuildTransformOrder() -> void {
        MKT_BEGIN_PROFILER();
        mTransformEntities.clear();
        mTransformParents.clear();
        mLocalPoses.clear();
        mWorldPoses.clear();
        mTransformDirty.clear();

        const auto count{ mEntities.size() };
        mTransformEntities.reserve( count );
        mTransformParents.reserve( count );
        mLocalPoses.reserve( count );
        mWorldPoses.reserve( count );
        mTransformDirty.reserve( count );

        // The growing array is also a breadth-first queue. Hierarchy traversal
        // and GUID lookups only happen when its structure changes.
        ankerl::unordered_dense::set<entt::entity> visited{};
        visited.reserve( count );
        const auto append = [&]( Actor *entity, core::usize parent ) {
            if ( !entity || !mRegistry.valid( entity->Get() ) || !visited.insert( entity->Get() ).second ) {
                return;
            }

            mTransformEntities.push_back( entity->Get() );
            mTransformParents.push_back( parent );
            auto *transform{ mRegistry.try_get<TransformComponent>( entity->Get() ) };
            mLocalPoses.push_back( transform ? transform->GetLocalPose() : TransformPose{} );
            mWorldPoses.emplace_back();
            mTransformDirty.push_back( 1 );
        };

        for ( auto *root: mRootEntities ) {
            append( root, kNoTransformParent );
        }

        for ( core::usize index{}; index < mTransformEntities.size(); ++index ) {
            if ( const auto *relation{ mRegistry.try_get<RelationComponent>( mTransformEntities[index] ) } ) {
                for ( const auto child: relation->GetChildren() ) {
                    append( FindByID( child ), index );
                }
            }
        }

        mTransformOrderDirty = false;
    }

    auto World::UpdateWorldTransformations() -> void {
        MKT_BEGIN_PROFILER();
        const bool rebuilt{ mTransformOrderDirty };

        if ( rebuilt ) {
            RebuildTransformOrder();
        }

        // Gather local edits. Never cache component addresses: EnTT can move
        // components when another entity is removed or storage is sorted.
        bool anyDirty{ rebuilt };

        for ( core::usize index{}; index < mTransformEntities.size(); ++index ) {
            auto *transform{ mRegistry.try_get<TransformComponent>( mTransformEntities[index] ) };
            mTransformDirty[index] = rebuilt || ( transform && transform->mTransformDirty );
            anyDirty |= mTransformDirty[index] != 0;

            if ( transform && mTransformDirty[index] ) {
                mLocalPoses[index] = transform->GetLocalPose();
            }
        }

        if ( !anyDirty ) {
            return;
        }

        const auto count{ mTransformEntities.size() };
        const auto updated{ UpdateWorldTransforms(
            { mTransformParents.data(), count }, { mLocalPoses.data(), count },
            { mWorldPoses.data(), count }, { mTransformDirty.data(), count } ) };

        if ( updated == 0 ) {
            return;
        }

        // Preserve the existing component-facing world matrix API, publishing
        // only changed results. Publishing must not mark local data dirty again.
        for ( core::usize index{}; index < count; ++index ) {
            if ( mTransformDirty[index] ) {
                if ( auto *transform{ mRegistry.try_get<TransformComponent>( mTransformEntities[index] ) } ) {
                    const auto &pose{ mWorldPoses[index] };
                    const auto relative{ pose.ToRelativeMatrix( mOrigin ) };

                    if ( transform->mWorldPosition != pose.mPosition || transform->mWorldTransform != relative ) {
                        transform->mWorldPosition = pose.mPosition;
                        transform->mWorldTransform = relative;
                        transform->mWorldRevision = TransformComponent::NextWorldRevision();
                        // Publish after parent propagation. Every changed child
                        // queues its own GPU record, including hierarchy edits.
                        mGeometryChanges->Notify( mTransformEntities[index], false );
                    }

                    transform->mTransformDirty = false;
                }
            }
        }
    }

    auto World::SetOrigin( const core::double3 &origin ) -> void {
        if ( mOrigin == origin ) {
            return;
        }

        // CPU particles live in world space relative to the origin: they move with it.
        const core::float3 shift{ origin - mOrigin };

        for ( auto [entity, simulator]: mRegistry.view<particles::ParticleSimulatorComponent>().each() ) {
            for ( auto &instance: simulator.GetInstances() ) {
                instance.ShiftOrigin( shift );
            }
        }

        // Every relative matrix changes: rebuilding the order marks every transform dirty.
        mOrigin = origin;
        mTransformOrderDirty = true;
        ++mOriginRevision;
    }

    auto World::FollowOrigin( const core::double3 &focus ) -> core::double3 {
        const auto offset{ focus - mOrigin };

        if ( glm::all( glm::lessThanEqual( glm::abs( offset ), core::double3{ kOriginRecenterDistance } ) ) ) {
            return core::double3{ 0.0 };
        }

        const auto previous{ mOrigin };
        SetOrigin( glm::round( focus / kOriginGrid ) * kOriginGrid );
        return mOrigin - previous;
    }

    auto World::GetOriginRevision() const -> core::u64 {
        return mOriginRevision;
    }

    auto World::GetOrigin() const -> const core::double3 & {
        return mOrigin;
    }

    auto World::SetActorWorldPose( const entt::entity entity, const core::double3 &position, const core::quat &rotation, const core::float3 &scale ) -> void {
        auto basis{ core::float3x3{ glm::mat3_cast( rotation ) } };
        basis[0] *= scale.x;
        basis[1] *= scale.y;
        basis[2] *= scale.z;

        const TransformPose world{ .mPosition = position, .mBasis = basis };
        const auto *relation{ mRegistry.try_get<RelationComponent>( entity ) };
        const auto *parent{ relation && relation->HasParent() ? FindByID( *relation->GetParent() ) : nullptr };
        const auto local{ parent ? parent->GetComponent<TransformComponent>().GetWorldPose().ToLocal( world ) : world };

        mRegistry.get<TransformComponent>( entity ).SetLocalPose( local.mPosition, local.mBasis );
    }

    auto World::GetGeometryChanges() const -> const eastl::shared_ptr<GeometryChanges> & {
        return mGeometryChanges;
    }

    auto World::GetGeometryCache() const -> eastl::shared_ptr<renderer::SceneGeometryCache> & {
        return mGeometryCache;
    }

    auto World::GetRenderState() const -> core::Ref<renderer::WorldRenderState> {
        if ( mRenderState.IsEmpty() ) {
            mRenderState = core::Ref<renderer::WorldRenderState>::New( this );
        }

        return mRenderState;
    }
}// namespace mikoto::scene
