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

#include <EASTL/array.h>

#include <Scene/SceneSettingsSerializer.hh>

namespace mikoto::scene {

    struct AtmosphereField {
        core::cstr mName{};
        core::f32 renderer::AtmosphereSettings::*mValue{};
    };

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

    // The atmosphere's own sun, in lux, used when no directional light is the sun.
    static constexpr core::cstr kSunIlluminanceKey{ "SunIlluminanceLux" };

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

    auto SerializeAtmosphere( YAML::Emitter &output, const renderer::AtmosphereSettings &settings ) -> void {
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

    auto DeserializeAtmosphere( const YAML::Node &node ) -> renderer::AtmosphereSettings {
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

    auto SerializePhysicsSettings( YAML::Emitter &output, const physics::PhysicsSceneSettings &settings ) -> void {
        output << YAML::BeginMap;
        output << YAML::Key << "Dimension" << YAML::Value << ( settings.mDimension == physics::PhysicsDimension::e2D ? "2D" : "3D" );
        output << YAML::Key << "Backend" << YAML::Value << ( settings.mBackend ? physics::GetPhysicsBackendName( *settings.mBackend ) : kAutomaticPhysicsBackend );
        output << YAML::Key << "Required" << YAML::Value << settings.mRequired.mData;
        output << YAML::Key << "Preferred" << YAML::Value << settings.mPreferred.mData;
        output << YAML::Key << "Gravity" << YAML::Value << static_cast<core::i32>( settings.mGravityBody );
        output << YAML::Key << "MostDebris" << YAML::Value << settings.mMostDebris;
        output << YAML::EndMap;
    }

    auto DeserializePhysicsSettings( const YAML::Node &node ) -> physics::PhysicsSceneSettings {
        physics::PhysicsSceneSettings settings{};

        // Older scenes have no physics settings: 3D, automatic, the default capabilities.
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
        settings.mMostDebris = node["MostDebris"].as<core::u32>( settings.mMostDebris );

        // A scene that wanted all there was before these still wants all there is.
        constexpr auto kAdded{ physics::PhysicsCapabilityFlagsBits::Destruction | physics::PhysicsCapabilityFlagsBits::SwingJoints |
                               physics::PhysicsCapabilityFlagsBits::Recording | physics::PhysicsCapabilityFlagsBits::Deterministic };

        if ( ( settings.mPreferred | kAdded ) == physics::kDefaultPreferred ) {
            settings.mPreferred = physics::kDefaultPreferred;
        }

        const auto gravity{ node["Gravity"].as<core::i32>( static_cast<core::i32>( physics::GravityBody::eEarth ) ) };
        const bool known{ gravity >= static_cast<core::i32>( physics::GravityBody::eEarth ) && gravity <= static_cast<core::i32>( physics::GravityBody::eJupiter ) };
        settings.mGravityBody = known ? static_cast<physics::GravityBody>( gravity ) : physics::GravityBody::eEarth;

        return settings;
    }

    auto DeserializeGameRules( const YAML::Node &document ) -> SceneGameRules {
        return { .mGameMode = DeserializeGameClass( document["GameMode"] ), .mGameState = DeserializeGameClass( document["GameState"] ) };
    }

    auto SerializeGameRules( YAML::Emitter &output, const SceneGameRules &rules ) -> void {
        SerializeGameClass( output, "GameMode", rules.mGameMode );
        SerializeGameClass( output, "GameState", rules.mGameState );
    }
}// namespace mikoto::scene
