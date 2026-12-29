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
#include <string_view>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Scene/Component.hh>
#include <Scene/SkyUpgrade.hh>

namespace mikoto::scene {

    static constexpr core::cstr kSkyLightKey{ "SkyLightComponent" };
    static constexpr core::cstr kSkyboxKey{ "SkyboxMaterialComponent" };
    static constexpr core::cstr kSettingKey{ "EnvironmentLightingSource" };
    static constexpr core::cstr kMaterialKey{ "MaterialPath" };

    // The values of the old setting.
    static constexpr core::i32 kSettingPicture{ 0 };
    static constexpr core::i32 kSettingLightsOnly{ 1 };
    static constexpr core::i32 kSettingAtmosphere{ 2 };

    /** The records of the actors that have something to do with the sky. */
    struct SkyRecords {
        eastl::vector<yaml::Node> mLights{};
        eastl::vector<yaml::Node> mSkyboxes{};
    };

    static auto Collect( const yaml::Node &objects, SkyRecords &records ) -> void {
        for ( const auto &object: objects ) {
            if ( object[kSkyLightKey] ) {
                records.mLights.push_back( object );
            }

            if ( object[kSkyboxKey] ) {
                records.mSkyboxes.push_back( object );
            }

            if ( const auto children{ object["Children"] }; children && children.IsSequence() ) {
                Collect( children, records );
            }
        }
    }

    static auto GetID( const yaml::Node &object ) -> core::u64 {
        return object["ID"].as<core::u64>( 0 );
    }

    static auto IsActive( const yaml::Node &object ) -> bool {
        return object["TagComponent"]["Visibility"].as<bool>( true );
    }

    // The one that counted: active, with the lowest ID. Null without one.
    static auto FindUsed( const eastl::vector<yaml::Node> &objects ) -> const yaml::Node * {
        const yaml::Node *used{};

        for ( const auto &object: objects ) {
            if ( IsActive( object ) && ( !used || GetID( object ) < GetID( *used ) ) ) {
                used = &object;
            }
        }

        return used;
    }

    static auto HasPicture( const yaml::Node &sky ) -> bool {
        return static_cast<bool>( sky[kMaterialKey] );
    }

    // Older skyboxes were written in the component, newer ones in a file it names.
    static auto CopyPicture( const yaml::Node &skybox, yaml::Node sky ) -> void {
        if ( HasPicture( skybox ) ) {
            sky[kMaterialKey] = skybox[kMaterialKey].as<std::string>();
        }
        else if ( skybox.size() > 0 ) {
            auto picture{ yaml::Clone( skybox ) };
            picture["SkyboxType"] = skybox["Type"].as<core::i32>( 1 );
            sky[kInlineSkyPictureKey.data()] = picture;
        }
    }

    // Without occlusion, which only a Sky Light ever had.
    static auto MakeSky( const core::i32 setting ) -> yaml::Node {
        const auto source{ setting == kSettingAtmosphere ? SkyLightSource::eAtmosphere : SkyLightSource::ePicture };
        yaml::Node sky{};
        sky["Enabled"] = setting != kSettingLightsOnly;
        sky["Source"] = core::as<core::u32>( source );
        sky["OcclusionEnabled"] = false;
        return sky;
    }

    static auto HasID( const yaml::Node &objects, const core::u64 id ) -> bool {
        return eastl::any_of( objects.begin(), objects.end(), [id]( const yaml::Node &object ) {
            const auto children{ object["Children"] };
            return GetID( object ) == id || ( children && children.IsSequence() && HasID( children, id ) );
        } );
    }

    // The same for a file each time, and hardly ever the same in two: scenes that are loaded together, and machines that
    // play together, rely on it.
    static auto MakeID( const yaml::Node &document ) -> core::u64 {
        static constexpr core::u64 kSeed{ 14695981039346656037ull };
        static constexpr core::u64 kPrime{ 1099511628211ull };
        auto hash{ kSeed };

        for ( const auto letter: document["Scene"].as<std::string>( "" ) + " sky" ) {
            hash = ( hash ^ static_cast<core::u8>( letter ) ) * kPrime;
        }

        // As wide as the ids the editor gives.
        core::u64 id{ static_cast<core::u32>( hash ^ ( hash >> 32u ) ) };

        while ( id == 0 || HasID( document["Objects"], id ) ) {
            ++id;
        }

        return id;
    }

    static auto AddSkyActor( yaml::Node document, const yaml::Node &sky ) -> void {
        yaml::Node actor{};
        actor["Type"] = 0;
        actor["ID"] = MakeID( document );
        actor["TagComponent"]["Name"] = "Sky";
        actor[kSkyLightKey] = sky;
        document["Objects"].push_back( actor );
    }

    auto UpgradeSky( yaml::Node document, const bool hasSettings ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !document.IsMap() || !document["Objects"].IsSequence() ) {
            return;
        }

        SkyRecords records{};
        Collect( document["Objects"], records );

        const auto setting{ hasSettings ? document[kSettingKey].as<core::i32>( kSettingPicture ) : kSettingPicture };
        const auto *light{ FindUsed( records.mLights ) };
        const auto *skybox{ FindUsed( records.mSkyboxes ) };

        if ( light && skybox ) {
            if ( const auto sky{ ( *light )[kSkyLightKey] }; !HasPicture( sky ) ) {
                CopyPicture( ( *skybox )[kSkyboxKey], sky );
            }
        }

        for ( auto &actor: records.mSkyboxes ) {
            // The scene's Sky Light has the picture now; an actor that is switched off, or a scene without one, gets its own.
            if ( !( light && IsActive( actor ) ) && !actor[kSkyLightKey] ) {
                auto sky{ MakeSky( setting ) };
                CopyPicture( actor[kSkyboxKey], sky );
                actor[kSkyLightKey] = sky;
            }

            actor.remove( kSkyboxKey );
        }

        if ( !light && !skybox && setting == kSettingAtmosphere ) {
            AddSkyActor( document, MakeSky( setting ) );
        }
        else if ( !light && !skybox && setting == kSettingLightsOnly ) {
            yaml::Node sky{};
            sky["Source"] = core::as<core::u32>( SkyLightSource::eNone );
            AddSkyActor( document, sky );
        }

        document.remove( kSettingKey );
    }

}// namespace mikoto::scene
