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

#include <cctype>
#include <stdexcept>
#include <unordered_map>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    static auto Join( const std::vector<std::string> &parts ) -> std::string {
        std::string joined{};

        for ( std::size_t index{}; index < parts.size(); ++index ) {
            joined += ( index > 0 ? ", " : "" ) + parts[index];
        }

        return joined;
    }

    static auto HandleName( const std::string &type ) -> std::string {
        return "Lua" + type;
    }

    /** A Lua-side parameter declaration. */
    static auto LuaParameter( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eBool: return "bool " + parameter.mName;
                    case Primitive::eI32: return "core::i32 " + parameter.mName;
                    case Primitive::eU32: return "core::u32 " + parameter.mName;
                    case Primitive::eF32: return "core::f32 " + parameter.mName;
                    case Primitive::eF64: return "core::f64 " + parameter.mName;
                    case Primitive::eString: return "std::string_view " + parameter.mName;
                    default: return {};
                }
            case TypeKind::eValue: return "const abi::" + type.mName + " &" + parameter.mName;
            case TypeKind::eEnum: return type.mName + " " + parameter.mName;
            case TypeKind::eObject: return "const " + HandleName( type.mName ) + " *" + parameter.mName;
            default: return {};
        }
    }

    /** A Lua argument as the engine function takes it. */
    static auto ToEngine( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };
        const auto &name{ parameter.mName };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                return type.mPrimitive == Primitive::eString ? "eastl::string_view{ " + name + ".data(), " + name + ".size() }" : name;
            case TypeKind::eValue: return "FromAbi( " + name + " )";
            case TypeKind::eObject: return name + " ? ResolveOptional( &" + name + "->mReference ) : nullptr";
            default: return name;
        }
    }

    /** A default as an engine-typed C++ expression. */
    static auto DefaultExpression( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };
        const auto &value{ *parameter.mDefault };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eF32: return "core::f32{ " + value + " }";
                    case Primitive::eF64: return "core::f64{ " + value + " }";
                    case Primitive::eI32: return "core::i32{ " + value + " }";
                    case Primitive::eU32: return "core::u32{ " + value + " }";
                    case Primitive::eString: return "eastl::string_view{ \"" + value + "\" }";
                    default: return value;
                }
            case TypeKind::eEnum: return type.mName + "::" + EnumeratorName( value );
            case TypeKind::eValue: return GetEngineValueType( type.mName ) + "{ " + Join( SplitDefault( value ) ) + " }";
            case TypeKind::eObject: return "nullptr";
            default: return value;
        }
    }

    /** The return statement for the engine call's result, as Lua receives it. */
    static auto ReturnStatement( const Schema &schema, const std::string &result, const std::string &call ) -> std::string {
        if ( result.empty() ) {
            return call + ";";
        }

        const auto &type{ schema.Find( result ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eString ) {
                    return "const auto text{ " + call + " }; return std::string{ text.c_str(), text.size() };";
                }

                return "return " + call + ";";
            case TypeKind::eValue: return "abi::" + type.mName + " result{}; ToAbi( " + call + ", result ); return result;";
            case TypeKind::eObject: return "return ToLua<" + HandleName( type.mName ) + ">( " + call + " );";
            default: return "return " + call + ";";
        }
    }

    /** A list result as a Lua array of handles. */
    static auto ListStatement( const std::string &element, const std::string &call ) -> std::string {
        return "std::vector<" + HandleName( element ) + "> result{}; for ( auto *actor: " + call + " ) { result.push_back( { MakeRef( actor ) } ); } return result;";
    }

    /** One lambda for @p function, taking the first @p count of its parameters. Out parameters
     * are not passed: Lua gets them back after the result, as extra values.
     */
    static auto Lambda( const Schema &schema, const Function &function, std::size_t count, bool instance ) -> std::string {
        const auto parameters{ function.GetParameters() };
        std::vector<std::string> declared{};
        std::vector<std::string> arguments{};
        std::vector<std::string> outputs{};
        std::string prelude{};

        if ( instance ) {
            declared.push_back( "const " + HandleName( function.mOwner->mName ) + " &" );
        }

        if ( function.HasSelf() ) {
            declared.back() += "self";
            arguments.push_back( "RequireActor( self.mReference )" );

            if ( function.mOwner->mInstanced ) {
                arguments.push_back( "self.mReference.mInstance" );
            }
        }

        for ( std::size_t index{}; index < parameters.size(); ++index ) {
            if ( parameters[index].mOut ) {
                const auto &name{ parameters[index].mName };
                prelude += GetEngineValueType( parameters[index].mType ) + " " + name + "Value{}; ";
                arguments.push_back( name + "Value" );
                outputs.push_back( "ToLuaValue<abi::" + parameters[index].mType + ">( " + name + "Value )" );
            }
            else if ( index < count ) {
                declared.push_back( LuaParameter( schema, parameters[index] ) );
                arguments.push_back( ToEngine( schema, parameters[index] ) );
            }
            else {
                arguments.push_back( DefaultExpression( schema, parameters[index] ) );
            }
        }

        const auto engineName{ function.mName.substr( function.mOwner->mName.size() ) };
        const auto call{ function.mOwner->mName + "::" + engineName + ( arguments.empty() ? "()" : "( " + Join( arguments ) + " )" ) };

        if ( function.mMember->mKind == MemberKind::eMethod && function.mMember->mList ) {
            return "[]( " + Join( declared ) + " ) { " + ListStatement( function.GetResult(), call ) + " }";
        }

        if ( outputs.empty() ) {
            return "[]( " + Join( declared ) + " ) { " + ReturnStatement( schema, function.GetResult(), call ) + " }";
        }

        // ( result, out values... ): the result goes first, as Unity's bool Raycast( ..., out hit ).
        const auto result{ function.GetResult() };
        std::string body{ prelude };

        if ( result.empty() ) {
            body += call + "; return std::make_tuple( " + Join( outputs ) + " );";
        }
        else {
            body += "const auto value{ " + call + " }; return std::make_tuple( value, " + Join( outputs ) + " );";
        }

        return "[]( " + Join( declared ) + " ) { " + body + " }";
    }

    // The userdata types are shared with the hand-written Lua runtime, which makes the
    // handles of behaviours ( instanced objects that no API call returns ).
    auto WriteLuaHeader( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// The Lua userdata of each object and static type: objects hold an ActorRef, static types\n"
            << "// are empty ( their single instance is a global ).\n\n"
            << "#ifndef MIKOTO_SCRIPTING_LUA_SCRIPT_API_G_HH\n#define MIKOTO_SCRIPTING_LUA_SCRIPT_API_G_HH\n\n"
            << "#include <optional>\n\n#include <Scripting/Api/ScriptApiBridge.hh>\n\n#include \"MikotoScriptAbi.g.hh\"\n\n"
            << "namespace mikoto::scripting::api {\n\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eObject ) {
                out << "    struct " << HandleName( type.mName ) << " {\n        abi::ActorRef mReference{};\n    };\n\n";
            }
            else if ( type.mKind == TypeKind::eStatic ) {
                out << "    struct " << HandleName( type.mName ) << " {\n    };\n\n";
            }
        }

        out << "    template<typename Handle>\n"
            << "    auto ToLua( scene::Actor *actor ) -> std::optional<Handle> {\n"
            << "        return actor ? std::optional<Handle>{ Handle{ MakeRef( actor ) } } : std::nullopt;\n    }\n\n"
            << "    /** An engine value as the ABI struct Lua holds. */\n"
            << "    template<typename Abi, typename Engine>\n"
            << "    auto ToLuaValue( const Engine &value ) -> Abi {\n        Abi result{};\n        ToAbi( value, result );\n        return result;\n    }\n\n"
            << "    /** The actor an object belongs to: its reference without the instance. */\n"
            << "    inline auto OwnerOf( const abi::ActorRef &reference ) -> abi::ActorRef {\n"
            << "        return { .mWorld = reference.mWorld, .mActor = reference.mActor };\n    }\n\n"
            << "}// namespace mikoto::scripting::api\n\n#endif// MIKOTO_SCRIPTING_LUA_SCRIPT_API_G_HH\n";
    }

    auto WriteLua( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// Lua reaches the same engine functions as the C ABI, with the same names. Objects are\n"
            << "// userdata over an ActorRef; a missing actor raises a Lua error. Static classes are a\n"
            << "// single instance whose members need no object.\n\n"
            << "#include <optional>\n#include <string>\n#include <string_view>\n#include <tuple>\n#include <vector>\n\n#include <sol/sol.hpp>\n\n"
            << "#include <Scripting/Api/ScriptApiBridge.hh>\n#include <Scripting/Api/LuaScriptApi.hh>\n\n"
            << "#include \"LuaScriptApi.g.hh\"\n#include \"ScriptApiImplementation.g.hh\"\n\n"
            << "namespace mikoto::scripting::api {\n\n"
            << "    auto RegisterLuaScriptApi( sol::state &lua ) -> void {\n";

        for ( const auto &type: schema.GetTypes() ) {
            const auto handle{ HandleName( type.mName ) };

            switch ( type.mKind ) {
                case TypeKind::eValue: {
                    std::vector<std::string> fieldsDeclared{};
                    std::vector<std::string> fieldsSet{};

                    for ( const auto &field: type.mFields ) {
                        auto parameter{ field.mName };
                        parameter.front() = static_cast<char>( std::tolower( static_cast<unsigned char>( parameter.front() ) ) );
                        fieldsDeclared.push_back( "core::f32 " + parameter );
                        fieldsSet.push_back( parameter );
                    }

                    // The fields come from the schema; each arithmetic type's operators and helpers
                    // from its ExtendLuaValueType overload ( LuaScriptApi.hh ). Records ( hits,
                    // collisions ) are read-mostly: a default constructor and their fields.
                    const auto arithmetic{ IsArithmetic( type ) };
                    out << "        {\n            auto type{ lua.new_usertype<abi::" << type.mName << ">( \"" << type.mName << "\",\n"
                        << "                sol::call_constructor, sol::factories( []() { return abi::" << type.mName << "{}; }";

                    if ( arithmetic ) {
                        out << ",\n                    []( " << Join( fieldsDeclared ) << " ) { return abi::" << type.mName << "{ " << Join( fieldsSet ) << " }; }";
                    }

                    out << " )";

                    for ( const auto &field: type.mFields ) {
                        const auto member{ "&abi::" + type.mName + "::" + MemberName( field.mName ) };
                        out << ",\n                \"" << field.mName << "\", ";

                        if ( schema.Find( field.mType ).mKind == TypeKind::eObject ) {
                            out << "sol::readonly_property( []( const abi::" << type.mName << " &self ) { const auto &reference{ self." << MemberName( field.mName )
                                << " }; return reference.mActor ? std::optional<" << HandleName( field.mType ) << ">{ { reference } } : std::nullopt; } )";
                        }
                        else {
                            out << member;
                        }
                    }

                    out << " ) };\n" << ( arithmetic ? "\n            ExtendLuaValueType( lua, type );\n" : "" ) << "        }\n\n";
                    break;
                }
                case TypeKind::eEnum:
                    out << "        lua.new_enum<" << type.mName << ">( \"" << type.mName << "\", {";

                    for ( std::size_t index{}; index < type.mValues.size(); ++index ) {
                        out << ( index > 0 ? "," : "" ) << " { \"" << type.mValues[index] << "\", " << type.mName << "::" << EnumeratorName( type.mValues[index] ) << " }";
                    }

                    out << " } );\n\n";
                    break;
                case TypeKind::eStatic:
                case TypeKind::eObject: {
                    const auto staticType{ type.mKind == TypeKind::eStatic };
                    // Actor is extended by hand afterwards ( ExtendLuaActor: behaviours by name ).
                    const auto extended{ type.mName == "Actor" };
                    out << "        " << ( extended ? "auto actorType{ " : "" ) << "lua.new_usertype<" << handle << ">( \"" << type.mName << ( staticType ? "Type" : "" )
                        << "\", sol::no_constructor";

                    // GetComponent by type name, as Lua has no generics: actor:GetComponent( "Light" ).
                    if ( const auto *components{ schema.FindComponentEnum() }; components && type.mName == "Actor" ) {
                        out << ",\n            \"GetComponent\", []( const LuaActor &self, std::string_view name, sol::this_state state ) -> sol::object {\n"
                            << "                auto &actor{ RequireActor( self.mReference ) };\n"
                            << "                const sol::state_view lua{ state };\n";

                        for ( const auto *component: schema.GetComponentTypes() ) {
                            out << "                if ( name == \"" << component->mName << "\" ) {\n"
                                << "                    return HasComponentOf( actor, " << components->mName << "::" << EnumeratorName( component->mName ) << " ) ? sol::make_object( lua, "
                                << HandleName( component->mName ) << "{ OwnerOf( self.mReference ) } ) : sol::make_object( lua, sol::lua_nil );\n"
                                << "                }\n";
                        }

                        out << "                return sol::make_object( lua, sol::lua_nil );\n            }";

                        // AddComponent and RemoveComponent by type name too: actor:AddComponent( "Light" )
                        // returns the component ( nil when it cannot be added ), RemoveComponent whether
                        // there was one.
                        out << ",\n            \"AddComponent\", []( const LuaActor &self, std::string_view name, sol::this_state state ) -> sol::object {\n"
                            << "                auto &actor{ RequireActor( self.mReference ) };\n"
                            << "                const sol::state_view lua{ state };\n";

                        for ( const auto *component: schema.GetComponentTypes() ) {
                            out << "                if ( name == \"" << component->mName << "\" ) {\n"
                                << "                    return Actor::AddEngineComponent( actor, " << components->mName << "::" << EnumeratorName( component->mName ) << " ) ? sol::make_object( lua, "
                                << HandleName( component->mName ) << "{ OwnerOf( self.mReference ) } ) : sol::make_object( lua, sol::lua_nil );\n"
                                << "                }\n";
                        }

                        out << "                return sol::make_object( lua, sol::lua_nil );\n            }";

                        out << ",\n            \"RemoveComponent\", []( const LuaActor &self, std::string_view name ) -> bool {\n"
                            << "                auto &actor{ RequireActor( self.mReference ) };\n";

                        for ( const auto *component: schema.GetComponentTypes() ) {
                            out << "                if ( name == \"" << component->mName << "\" ) {\n"
                                << "                    return Actor::RemoveEngineComponent( actor, " << components->mName << "::" << EnumeratorName( component->mName ) << " );\n"
                                << "                }\n";
                        }

                        out << "                return false;\n            }";
                    }

                    // Components reach their actor and its transform, as in C#.
                    if ( type.mComponent ) {
                        out << ",\n            \"Actor\", sol::readonly_property( []( const " << handle << " &self ) { return LuaActor{ OwnerOf( self.mReference ) }; } )";

                        if ( type.mName != "Transform" ) {
                            out << ",\n            \"Transform\", sol::readonly_property( []( const " << handle << " &self ) { return LuaTransform{ OwnerOf( self.mReference ) }; } )";
                        }
                    }

                    for ( const auto &member: type.mMembers ) {
                        const Function *getter{};
                        const Function *setter{};

                        for ( const auto &function: schema.GetFunctions() ) {
                            if ( function.mMember == &member ) {
                                ( function.mSetter ? setter : getter ) = &function;
                            }
                        }

                        // Properties are read through an instance ( a static type's single one );
                        // methods of static types and static methods of objects are reached through
                        // the table with a dot, so they take no instance.
                        const auto methodInstance{ !staticType && !member.mStatic };
                        out << ",\n            \"" << member.mName << "\", ";

                        if ( member.mKind == MemberKind::eProperty ) {
                            if ( setter ) {
                                out << "sol::property( " << Lambda( schema, *getter, 0, true ) << ",\n                " << Lambda( schema, *setter, 1, true ) << " )";
                            }
                            else {
                                out << "sol::readonly_property( " << Lambda( schema, *getter, 0, true ) << " )";
                            }

                            continue;
                        }

                        const auto counts{ GetOverloadCounts( member.mParameters ) };

                        if ( counts.size() == 1 ) {
                            out << Lambda( schema, *getter, counts.front(), methodInstance );
                            continue;
                        }

                        out << "sol::overload( ";

                        for ( std::size_t index{}; index < counts.size(); ++index ) {
                            out << ( index > 0 ? ",\n                " : "" ) << Lambda( schema, *getter, counts[index], methodInstance );
                        }

                        out << " )";
                    }

                    out << ( extended ? " ) };\n        ExtendLuaActor( lua, actorType );\n" : " );\n" );

                    if ( staticType ) {
                        out << "        lua[\"" << type.mName << "\"] = " << handle << "{};\n";
                    }

                    out << "\n";
                    break;
                }
                default: break;
            }
        }

        out << "        ExtendLuaScriptApi( lua );\n    }\n";

        // A message's argument as Lua sees it: objects as their userdata, values as their struct.
        const auto readArgument = [&]( const std::string &name ) -> std::string {
            const auto &type{ schema.Find( name ) };

            if ( type.mKind == TypeKind::eObject ) {
                return HandleName( name ) + "{ *static_cast<const abi::ActorRef *>( argument ) }";
            }

            switch ( type.mPrimitive ) {
                case Primitive::eBool: return "*static_cast<const bool *>( argument )";
                case Primitive::eF32: return "*static_cast<const float *>( argument )";
                case Primitive::eString: return "static_cast<const char *>( argument )";
                default: return "*static_cast<const abi::" + name + " *>( argument )";
            }
        };

        for ( const auto *type: schema.GetInheritableTypes() ) {
            out << "\n    auto Make" << type->mName << "MessageArgument( sol::state_view lua, abi::" << type->mName
                << "Message message, const void *argument ) -> sol::object {\n"
                << "        if ( argument == nullptr ) {\n            return sol::lua_nil;\n        }\n\n"
                << "        switch ( message ) {\n";

            for ( const auto &message: type->mMessages ) {
                if ( message.mParameters.empty() ) {
                    continue;
                }

                out << "            case abi::" << type->mName << "Message::" << EnumeratorName( message.mName ) << ":\n"
                    << "                return sol::make_object( lua, " << readArgument( message.mParameters.front().mType ) << " );\n";
            }

            out << "            default: return sol::lua_nil;\n        }\n    }\n";
        }

        out << "\n}// namespace mikoto::scripting::api\n";
    }

}// namespace mikoto::scriptgen
