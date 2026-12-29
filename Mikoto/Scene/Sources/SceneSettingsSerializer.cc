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
#include <EASTL/algorithm.h>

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
    static auto SerializeGameClass( yaml::Emitter &output, const char *key, const GameClassReference &reference ) -> void {
        if ( reference.IsEmpty() ) {
            return;
        }

        output << yaml::kKey << key << yaml::kValue << yaml::kBeginMap;
        output << yaml::kKey << "Language" << yaml::kValue << reference.mLanguage.c_str();
        output << yaml::kKey << "Source" << yaml::kValue << reference.mSource.c_str();
        output << yaml::kKey << "Class" << yaml::kValue << reference.mClass.c_str();
        output << yaml::kEndMap;
    }

    static auto DeserializeGameClass( const yaml::Node &node ) -> GameClassReference {
        if ( !node || !node.IsMap() ) {
            return {};
        }

        return {
            .mLanguage = node["Language"].as<std::string>( "" ).c_str(),
            .mSource = node["Source"].as<std::string>( "" ).c_str(),
            .mClass = node["Class"].as<std::string>( "" ).c_str(),
        };
    }

    auto SerializeAtmosphere( yaml::Emitter &output, const renderer::AtmosphereSettings &settings ) -> void {
        output << yaml::kBeginMap;

        for ( const auto &field: kAtmosphereFields ) {
            output << yaml::kKey << field.mName << yaml::kValue << settings.*( field.mValue );
        }

        output << yaml::kKey << kSunIlluminanceKey << yaml::kValue << settings.mSunIlluminance;

        output << yaml::kKey << "UseDirectionalLight" << yaml::kValue << settings.mUseDirectionalLight;
        output << yaml::kKey << "SunActor" << yaml::kValue << settings.mSunActor;
        output << yaml::kKey << "AerialPerspective" << yaml::kValue << settings.mAerialPerspective;
        output << yaml::kEndMap;
    }

    auto DeserializeAtmosphere( const yaml::Node &node ) -> renderer::AtmosphereSettings {
        renderer::AtmosphereSettings settings{};

        if ( !node ) {
            return settings;
        }

        if ( !node.IsMap() ) {
            throw yaml::Exception{ "Atmosphere must be a map." };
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

    auto SerializePhysicsSettings( yaml::Emitter &output, const physics::PhysicsSceneSettings &settings ) -> void {
        output << yaml::kBeginMap;
        output << yaml::kKey << "Dimension" << yaml::kValue << ( settings.mDimension == physics::PhysicsDimension::e2D ? "2D" : "3D" );
        output << yaml::kKey << "Backend" << yaml::kValue << ( settings.mBackend ? physics::GetPhysicsBackendName( *settings.mBackend ) : kAutomaticPhysicsBackend );
        output << yaml::kKey << "Required" << yaml::kValue << settings.mRequired.mData;
        output << yaml::kKey << "Preferred" << yaml::kValue << settings.mPreferred.mData;
        output << yaml::kKey << "Gravity" << yaml::kValue << static_cast<core::i32>( settings.mGravityBody );
        output << yaml::kKey << "MostDebris" << yaml::kValue << settings.mMostDebris;

        if ( settings.mMostBodies ) {
            output << yaml::kKey << "MostBodies" << yaml::kValue << *settings.mMostBodies;
        }

        output << yaml::kEndMap;
    }

    auto DeserializePhysicsSettings( const yaml::Node &node ) -> physics::PhysicsSceneSettings {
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

        if ( const auto bodies{ node["MostBodies"] } ) {
            settings.mMostBodies = eastl::clamp( bodies.as<core::u32>(), physics::PhysicsWorldLimits::kLeastMaxActors, physics::PhysicsWorldLimits::kMostMaxActors );
        }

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

    auto DeserializeGameRules( const yaml::Node &document ) -> SceneGameRules {
        return { .mGameMode = DeserializeGameClass( document["GameMode"] ), .mGameState = DeserializeGameClass( document["GameState"] ) };
    }

    auto SerializeGameRules( yaml::Emitter &output, const SceneGameRules &rules ) -> void {
        SerializeGameClass( output, "GameMode", rules.mGameMode );
        SerializeGameClass( output, "GameState", rules.mGameState );
    }
}// namespace mikoto::scene
