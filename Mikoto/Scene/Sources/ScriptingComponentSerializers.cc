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
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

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
