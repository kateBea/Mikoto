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

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/PrefabLinks.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Script.hh>

namespace mikoto::scene {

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

    static auto SerializeComponent( const BehaviourComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginSequence;

        for ( const auto &slot: component.GetSlots() ) {
            emitter << yaml::kBeginMap;
            emitter << yaml::kKey << "Id" << yaml::kValue << slot.mId;
            emitter << yaml::kKey << "Language" << yaml::kValue << GetLanguageName( slot.mLanguage );
            // Relative to the project, so the project can move ( ProjectScripts ).
            emitter << yaml::kKey << "Source" << yaml::kValue << scripting::ProjectScripts::MakeRelative( slot.mSource ).c_str();
            emitter << yaml::kKey << "Class" << yaml::kValue << slot.mClassName.c_str();
            emitter << yaml::kKey << "Enabled" << yaml::kValue << slot.mEnabled;
            emitter << yaml::kKey << "Fields" << yaml::kValue << slot.mFields.c_str();
            emitter << yaml::kEndMap;
        }

        emitter << yaml::kEndSequence;
    }

    static auto DeserializeBehaviours( const yaml::Node &node ) -> BehaviourComponent {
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
    static auto ConvertScriptComponent( const yaml::Node &script ) -> BehaviourSlot {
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

    // ---------------------------------------------------------------- Network actors

    static constexpr const char *kRelevanceNames[]{ "Distance", "Always", "Owner", "Team" };
    static constexpr const char *kSmoothingNames[]{ "Interpolate", "None" };

    /** The value called @p name, or the first one. */
    template<typename Value, core::usize Count>
    MKT_NODISCARD static auto ParseName( const char *const ( &names )[Count], const std::string &name ) -> Value {
        for ( core::usize index{}; index < Count; ++index ) {
            if ( name == names[index] ) {
                return static_cast<Value>( index );
            }
        }

        return {};
    }

    static auto SerializeComponent( const NetworkActorComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Relevance" << yaml::kValue << kRelevanceNames[static_cast<core::usize>( component.mRelevance )];
        emitter << yaml::kKey << "Smoothing" << yaml::kValue << kSmoothingNames[static_cast<core::usize>( component.mSmoothing )];
        emitter << yaml::kKey << "Range" << yaml::kValue << component.mRange;
        emitter << yaml::kKey << "Priority" << yaml::kValue << component.mPriority;
        emitter << yaml::kKey << "SendsMovement" << yaml::kValue << component.mSendsMovement;
        emitter << yaml::kKey << "Properties" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence;

        for ( const auto &property: component.mProperties ) {
            emitter << property.c_str();
        }

        emitter << yaml::kEndSequence;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeNetworkActor( const yaml::Node &node ) -> NetworkActorComponent {
        NetworkActorComponent component{
            .mRelevance = ParseName<NetworkRelevance>( kRelevanceNames, node["Relevance"].as<std::string>( "" ) ),
            .mSmoothing = ParseName<NetworkSmoothing>( kSmoothingNames, node["Smoothing"].as<std::string>( "" ) ),
        };
        component.mRange = node["Range"].as<core::f32>( component.mRange );
        component.mPriority = node["Priority"].as<core::f32>( component.mPriority );
        component.mSendsMovement = node["SendsMovement"].as<bool>( component.mSendsMovement );

        for ( const auto &property: node["Properties"] ) {
            component.mProperties.emplace_back( property.as<std::string>().c_str() );
        }

        return component;
    }

    // A field can mean an actor of the same prefab or duplicate.
    static auto ReconnectBehaviours( ActorReferences &references ) -> void {
        if ( !references.mActor.HasComponent<BehaviourComponent>() ) {
            return;
        }

        auto &behaviours{ references.mActor.GetComponent<BehaviourComponent>() };

        for ( const auto &slot: behaviours.GetSlots() ) {
            if ( const auto fields{ MapFieldReferences( { slot.mFields.data(), slot.mFields.size() }, references.mFind ) } ) {
                ( void )behaviours.SetFields( slot.mId, { fields->data(), fields->size() } );
            }
        }
    }

    auto AddScriptingSerializers( ComponentSerializers &serializers ) -> void {
        // Plain data: a copy gets its own instances from the behaviour system.
        serializers.Add( {
            .mKey = "Behaviours",
            .mHas = &HasComponentToWrite<BehaviourComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<BehaviourComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeBehaviours( reader.mNode ) );
            },
            .mCopy = &CopyComponent<BehaviourComponent>,
            .mReconnect = &ReconnectBehaviours,
        } );

        serializers.Add( {
            .mKey = "NetworkActorComponent",
            .mHas = &HasComponentToWrite<NetworkActorComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<NetworkActorComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeNetworkActor( reader.mNode ) );
            },
            .mCopy = []( ComponentCopy &copy ) {
                CopyComponent<NetworkActorComponent>( copy );

                if ( copy.mResult.HasComponent<NetworkActorComponent>() ) {
                    copy.mResult.GetComponent<NetworkActorComponent>().ResetRuntime();
                }
            },
        } );

        serializers.Add( {
            .mKey = "ScriptComponent",
            .mRead = []( const ComponentReader &reader ) -> ComponentInstaller {
                return [slot = ConvertScriptComponent( reader.mNode )]( ComponentTarget &target ) {
                    ( void )target.mActor.GetOrEmplace<BehaviourComponent>().Add( slot );
                };
            },
        } );
    }
}// namespace mikoto::scene
