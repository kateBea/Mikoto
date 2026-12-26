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

#include <EASTL/array.h>
#include <EASTL/utility.h>

#include <nlohmann/json.hpp>

#include <Scripting/Behaviour/BehaviourSchema.hh>

namespace mikoto::scripting {

    // The names the runtimes write ( BehaviourSchema.cs, LuaBehaviourRuntime.cc ).
    static constexpr eastl::array<eastl::pair<BehaviourFieldType, eastl::string_view>, 14> kFieldTypeNames{ {
        { BehaviourFieldType::eBool, "Bool" },
        { BehaviourFieldType::eInt, "Int" },
        { BehaviourFieldType::eFloat, "Float" },
        { BehaviourFieldType::eString, "String" },
        { BehaviourFieldType::eVector2, "Vector2" },
        { BehaviourFieldType::eVector3, "Vector3" },
        { BehaviourFieldType::eVector4, "Vector4" },
        { BehaviourFieldType::eQuaternion, "Quaternion" },
        { BehaviourFieldType::eColor, "Color" },
        { BehaviourFieldType::eEnum, "Enum" },
        { BehaviourFieldType::eActor, "Actor" },
        { BehaviourFieldType::eComponent, "Component" },
        { BehaviourFieldType::eAsset, "Asset" },
        { BehaviourFieldType::eScriptableAsset, "ScriptableAsset" },
    } };

    static constexpr eastl::array<eastl::pair<BehaviourClassKind, eastl::string_view>, 7> kClassKindNames{ {
        { BehaviourClassKind::eBehaviour, "Behaviour" },
        { BehaviourClassKind::eScriptableAsset, "ScriptableAsset" },
        { BehaviourClassKind::eGameInstance, "GameInstance" },
        { BehaviourClassKind::eGameInstanceSubsystem, "GameInstanceSubsystem" },
        { BehaviourClassKind::eGameMode, "GameMode" },
        { BehaviourClassKind::eGameState, "GameState" },
        { BehaviourClassKind::eWorldSubsystem, "WorldSubsystem" },
    } };

    static constexpr eastl::array<eastl::pair<BehaviourAssetKind, eastl::string_view>, 8> kAssetKindNames{ {
        { BehaviourAssetKind::eTexture, "Texture" },
        { BehaviourAssetKind::eMaterial, "Material" },
        { BehaviourAssetKind::eModel, "Model" },
        { BehaviourAssetKind::ePrefab, "Prefab" },
        { BehaviourAssetKind::eScene, "Scene" },
        { BehaviourAssetKind::eAudioClip, "AudioClip" },
        { BehaviourAssetKind::eVideo, "Video" },
        { BehaviourAssetKind::eShader, "Shader" },
    } };

    template<typename Enum, core::usize Count>
    static auto NameOf( const eastl::array<eastl::pair<Enum, eastl::string_view>, Count> &names, Enum value ) -> eastl::string_view {
        for ( const auto &[entry, name]: names ) {
            if ( entry == value ) {
                return name;
            }
        }

        return {};
    }

    template<typename Enum, core::usize Count>
    static auto ValueOf( const eastl::array<eastl::pair<Enum, eastl::string_view>, Count> &names, eastl::string_view name ) -> eastl::optional<Enum> {
        for ( const auto &[entry, entryName]: names ) {
            if ( entryName == name ) {
                return entry;
            }
        }

        return eastl::nullopt;
    }

    auto GetFieldTypeName( BehaviourFieldType type ) -> eastl::string_view {
        return NameOf( kFieldTypeNames, type );
    }

    auto ParseFieldType( eastl::string_view name ) -> eastl::optional<BehaviourFieldType> {
        return ValueOf( kFieldTypeNames, name );
    }

    auto GetBehaviourClassKindName( BehaviourClassKind kind ) -> eastl::string_view {
        return NameOf( kClassKindNames, kind );
    }

    auto ParseBehaviourClassKind( eastl::string_view name ) -> eastl::optional<BehaviourClassKind> {
        return ValueOf( kClassKindNames, name );
    }

    auto GetAssetKindName( BehaviourAssetKind kind ) -> eastl::string_view {
        return NameOf( kAssetKindNames, kind );
    }

    auto ParseAssetKind( eastl::string_view name ) -> eastl::optional<BehaviourAssetKind> {
        return ValueOf( kAssetKindNames, name );
    }

    auto BehaviourSchema::FindField( eastl::string_view name ) const -> const BehaviourField * {
        for ( const auto &field: mFields ) {
            if ( field.mName == name ) {
                return &field;
            }
        }

        return nullptr;
    }

    auto BehaviourSchema::GetDefaults() const -> eastl::string {
        auto defaults{ nlohmann::json::object() };

        for ( const auto &field: mFields ) {
            defaults[field.mName.c_str()] = nlohmann::json::parse( field.mDefault.c_str(), nullptr, false );
        }

        return defaults.dump().c_str();
    }

    static auto Text( const nlohmann::json &object, const char *key ) -> eastl::string {
        const auto found{ object.find( key ) };
        return found != object.end() && found->is_string() ? eastl::string{ found->get<std::string>().c_str() } : eastl::string{};
    }

    static auto Number( const nlohmann::json &object, const char *key ) -> eastl::optional<core::f64> {
        const auto found{ object.find( key ) };
        return found != object.end() && found->is_number() ? eastl::optional<core::f64>{ found->get<core::f64>() } : eastl::nullopt;
    }

    static auto Strings( const nlohmann::json &object, const char *key ) -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> strings{};
        const auto found{ object.find( key ) };

        if ( found == object.end() || !found->is_array() ) {
            return strings;
        }

        for ( const auto &entry: *found ) {
            if ( entry.is_string() ) {
                strings.emplace_back( entry.get<std::string>().c_str() );
            }
        }

        return strings;
    }

    static auto ParseField( const nlohmann::json &object ) -> eastl::optional<BehaviourField> {
        const auto type{ ParseFieldType( Text( object, "type" ) ) };
        auto name{ Text( object, "name" ) };

        if ( !type || name.empty() ) {
            return eastl::nullopt;
        }

        const auto defaultValue{ object.find( "default" ) };

        return BehaviourField{
            .mName = eastl::move( name ),
            .mType = *type,
            .mReference = Text( object, "reference" ),
            .mEnumNames = Strings( object, "enum" ),
            .mDefault = defaultValue != object.end() ? defaultValue->dump().c_str() : "null",
            .mHeader = Text( object, "header" ),
            .mTooltip = Text( object, "tooltip" ),
            .mMinimum = Number( object, "min" ),
            .mMaximum = Number( object, "max" ),
            .mLines = static_cast<core::u32>( Number( object, "lines" ).value_or( 0.0 ) ),
            .mList = object.value( "list", false ),
            .mHidden = object.value( "hidden", false ),
            .mIsReplicated = object.value( "replicated", false ),
            .mIsPredicted = object.value( "predicted", false ),
            .mOnChanged = Text( object, "onChanged" ),
        };
    }

    static auto ParseCall( const nlohmann::json &object ) -> BehaviourCall {
        return {
            .mName = Text( object, "name" ),
            .mIsForServer = object.value( "server", false ),
            .mRequiresOwner = object.value( "requiresOwner", true ),
            .mIsReliable = object.value( "reliable", true ),
        };
    }

    static auto ParseClass( const nlohmann::json &object ) -> eastl::optional<BehaviourSchema> {
        if ( !object.is_object() ) {
            return eastl::nullopt;
        }

        BehaviourSchema schema{
            .mKind = ParseBehaviourClassKind( Text( object, "kind" ) ).value_or( BehaviourClassKind::eBehaviour ),
            .mClassName = Text( object, "class" ),
            .mMenu = Text( object, "menu" ),
            .mFileName = Text( object, "fileName" ),
            .mRequiredComponents = Strings( object, "requires" ),
            .mDisallowMultiple = object.value( "disallowMultiple", false ),
            .mPredicts = object.value( "predicts", false ),
        };

        if ( schema.mClassName.empty() ) {
            return eastl::nullopt;
        }

        if ( const auto fields{ object.find( "fields" ) }; fields != object.end() && fields->is_array() ) {
            for ( const auto &entry: *fields ) {
                if ( auto field{ entry.is_object() ? ParseField( entry ) : eastl::nullopt } ) {
                    schema.mFields.push_back( eastl::move( *field ) );
                }
            }
        }

        if ( const auto calls{ object.find( "calls" ) }; calls != object.end() && calls->is_array() ) {
            for ( const auto &entry: *calls ) {
                if ( entry.is_object() ) {
                    schema.mCalls.push_back( ParseCall( entry ) );
                }
            }
        }

        return schema;
    }

    auto BehaviourSchema::ParseList( eastl::string_view json ) -> eastl::vector<BehaviourSchema> {
        eastl::vector<BehaviourSchema> classes{};
        const auto document{ nlohmann::json::parse( json.begin(), json.end(), nullptr, false ) };

        if ( !document.is_array() ) {
            return classes;
        }

        for ( const auto &entry: document ) {
            if ( auto schema{ ParseClass( entry ) } ) {
                classes.push_back( eastl::move( *schema ) );
            }
        }

        return classes;
    }

}// namespace mikoto::scripting
