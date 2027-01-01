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
#include <cctype>
#include <map>
#include <set>
#include <sstream>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    // Lua sees Vector3 as Luau's own vector; every other value and object is tagged userdata.
    static constexpr const char *kVectorType{ "Vector3" };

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

    /** The C++ type Lua holds for a value or object type. */
    static auto HeldType( const Type &type ) -> std::string {
        return type.mKind == TypeKind::eObject || type.mKind == TypeKind::eResource ? HandleName( type.mName ) : "abi::" + type.mName;
    }

    /** The members Lua gets: all but those of the languages' own layers. */
    static auto GetMembers( const Type &type ) -> std::vector<const Member *> {
        std::vector<const Member *> members{};

        for ( const auto &member: type.mMembers ) {
            if ( !member.mInternal ) {
                members.push_back( &member );
            }
        }

        return members;
    }

    static auto Atom( const std::string &name ) -> std::string {
        return "LuaAtom::e" + name;
    }

    /** Every member name a script can write after a dot or a colon, once. */
    static auto GetAtoms( const Schema &schema ) -> std::set<std::string> {
        // The maths types' own properties ( LuaMath.cc ).
        std::set<std::string> atoms{ "Magnitude", "SqrMagnitude", "Normalized", "EulerAngles", "Actor", "Transform", "GetBehaviour", "GetComponent", "AddComponent", "RemoveComponent" };

        for ( const auto &type: schema.GetTypes() ) {
            for ( const auto &field: type.mFields ) {
                atoms.insert( field.mName );
            }

            for ( const auto *listed: GetMembers( type ) ) {
                const auto &member{ *listed };
                atoms.insert( member.mName );
            }
        }

        // GetComponent( "Light" ) finds the type by its name's atom.
        for ( const auto *component: schema.GetComponentTypes() ) {
            atoms.insert( component->mName );
        }

        return atoms;
    }

    static auto FindFunction( const Schema &schema, const Member &member, bool setter ) -> const Function * {
        for ( const auto &function: schema.GetFunctions() ) {
            if ( function.mMember == &member && function.mSetter == setter ) {
                return &function;
            }
        }

        return nullptr;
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
            case TypeKind::eResource: return "core::u64{}";
            default: return "static_cast<scene::Actor *>( nullptr )";
        }
    }

    /** The argument at @p index as the engine function takes it. */
    static auto Argument( const Schema &schema, const Parameter &parameter, std::size_t index ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };
        const auto position{ std::to_string( index ) };
        const auto check{ [&]( const std::string &name ) { return "Check<" + name + ">( lua, " + position + " )"; } };
        std::string value{};

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eBool: value = check( "bool" ); break;
                    case Primitive::eI32: value = check( "core::i32" ); break;
                    case Primitive::eU32: value = check( "core::u32" ); break;
                    case Primitive::eF32: value = check( "core::f32" ); break;
                    case Primitive::eF64: value = check( "core::f64" ); break;
                    case Primitive::eBytes: return "CheckBytes( lua, " + position + " )";
                    default: value = check( "eastl::string_view" ); break;
                }
                break;
            case TypeKind::eValue: value = "FromAbi( " + check( "abi::" + type.mName ) + " )"; break;
            case TypeKind::eEnum: value = "CheckEnum<" + type.mName + ">( lua, " + position + ", " + std::to_string( type.mValues.size() ) + " )"; break;

            case TypeKind::eResource: return "CheckResource<" + HandleName( type.mName ) + ">( lua, " + position + " )";

            // Any object argument may be nil.
            default: return "CheckActor<" + HandleName( type.mName ) + ">( lua, " + position + " )";
        }

        return parameter.mDefault ? "lua_isnoneornil( lua, " + position + " ) ? " + DefaultExpression( schema, parameter ) + " : " + value : value;
    }

    /** Statements that call the engine and push what Lua gets back; they return the value count. */
    static auto CallBody( const Schema &schema, const Function &function, std::size_t firstArgument, const std::string &indent ) -> std::string {
        std::vector<std::string> arguments{};
        std::vector<std::string> outputs{};
        std::string body{};

        if ( function.HasSelf() ) {
            arguments.push_back( function.mOwner->mKind == TypeKind::eResource ? "self.mHandle" : "RequireActor( self.mReference )" );

            if ( function.mOwner->mInstanced ) {
                arguments.push_back( "self.mReference.mInstance" );
            }
        }

        // Each argument is read first: its type error names it before anything happens.
        for ( const auto &parameter: function.GetParameters() ) {
            if ( parameter.mOut ) {
                body += indent + GetEngineValueType( parameter.mType ) + " " + parameter.mName + "{};\n";
                outputs.push_back( "Push( lua, ToLuaValue<abi::" + parameter.mType + ">( " + parameter.mName + " ) )" );
            }
            else {
                body += indent + "const auto " + parameter.mName + "{ " + Argument( schema, parameter, firstArgument++ ) + " };\n";
            }

            arguments.push_back( parameter.mName );
        }

        const auto engineName{ function.mName.substr( function.mOwner->mName.size() ) };
        const auto call{ function.mOwner->mName + "::" + engineName + ( arguments.empty() ? "()" : "( " + Join( arguments ) + " )" ) };
        const auto result{ function.GetResult() };

        if ( function.mMember->mKind == MemberKind::eMethod && function.mMember->mList ) {
            const bool isValue{ schema.Find( result ).mKind == TypeKind::eValue };
            const auto element{ isValue ? "ToLuaValue<abi::" + result + ">( listed )" : HandleName( result ) + "{ MakeRef( listed ) }" };
            return body + indent + "lua_newtable( lua );\n" + indent + "int luaPosition{};\n\n" + indent + "for ( const auto " + ( isValue ? "&" : "*" ) + "listed: " + call + " ) {\n" + indent +
                   "    Push( lua, " + element + " );\n" + indent + "    lua_rawseti( lua, -2, ++luaPosition );\n" + indent + "}\n\n" + indent + "return 1;\n";
        }

        if ( result.empty() ) {
            return body + indent + call + ";\n" + indent + "return " + ( outputs.empty() ? "0" : "" ) + [&] {
                std::string sum{};

                for ( const auto &output: outputs ) {
                    sum += ( sum.empty() ? "" : " + " ) + output;
                }

                return sum;
            }() + ";\n";
        }

        const auto &type{ schema.Find( result ) };
        std::string pushed{};

        switch ( type.mKind ) {
            case TypeKind::eValue: pushed = "Push( lua, ToLuaValue<abi::" + type.mName + ">( luaResult ) )"; break;
            case TypeKind::eObject: pushed = "Push( lua, ToLua<" + HandleName( type.mName ) + ">( luaResult ) )"; break;
            case TypeKind::eResource: pushed = "Push( lua, ToLuaResource<" + HandleName( type.mName ) + ">( luaResult ) )"; break;
            default: pushed = ( type.mPrimitive == Primitive::eBytes ? "PushBytes" : "Push" ) + std::string{ "( lua, luaResult )" }; break;
        }

        // ( result, out values... ): the result goes first, as Unity's bool Raycast( ..., out hit ).
        body += indent + "const auto &luaResult{ " + call + " };\n" + indent + "auto luaCount{ " + pushed + " };\n";

        for ( const auto &output: outputs ) {
            body += indent + "luaCount += " + output + ";\n";
        }

        return body + indent + "return luaCount;\n";
    }

    static auto WriteSelf( const Type &type, std::ostream &out, const std::string &indent ) -> void {
        out << indent << "const auto self{ Check<" << HeldType( type ) << ">( lua, 1 ) };\n";
    }

    static auto WriteMethods( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        for ( const auto *listed: GetMembers( type ) ) {
            const auto &member{ *listed };
            if ( member.mKind != MemberKind::eMethod ) {
                continue;
            }

            const auto *function{ FindFunction( schema, member, false ) };
            const auto hasSelf{ function->HasSelf() };
            out << "    static auto " << type.mName << "_" << member.mName << "( lua_State *lua ) -> int {\n        return Protect( lua, [lua]() -> int {\n";

            if ( hasSelf ) {
                WriteSelf( type, out, "            " );
            }

            out << CallBody( schema, *function, hasSelf ? 2 : 1, "            " ) << "        } );\n    }\n\n";
        }
    }

    // GetComponent, AddComponent and RemoveComponent by type name, as Lua has no generics:
    // actor:GetComponent( "Light" ).
    static auto WriteComponentAccess( const Schema &schema, std::ostream &out ) -> void {
        const auto *components{ schema.FindComponentEnum() };

        if ( !components ) {
            return;
        }

        const auto writeSwitch{ [&]( const std::string &name, const std::string &found, bool pushes ) {
            out << "    static auto Actor_" << name << "( lua_State *lua ) -> int {\n        return Protect( lua, [lua]() -> int {\n"
                << "            const auto self{ Check<LuaActor>( lua, 1 ) };\n            auto &actor{ RequireActor( self.mReference ) };\n"
                << "            luaL_checkstring( lua, 2 );\n\n            switch ( static_cast<LuaAtom>( GetMemberAtom( lua ) ) ) {\n";

            for ( const auto *component: schema.GetComponentTypes() ) {
                const auto call{ found + "( actor, " + components->mName + "::" + EnumeratorName( component->mName ) + " )" };
                out << "                case " << Atom( component->mName ) << ": return Push( lua, ";

                if ( pushes ) {
                    out << call << " ? std::optional{ " << HandleName( component->mName ) << "{ OwnerOf( self.mReference ) } } : std::nullopt );\n";
                }
                else {
                    out << call << " );\n";
                }
            }

            out << "                default: return " << ( pushes ? "0" : "Push( lua, false )" ) << ";\n            }\n        } );\n    }\n\n";
        } };

        writeSwitch( "GetComponent", "HasComponentOf", true );
        writeSwitch( "AddComponent", "Actor::AddEngineComponent", true );
        writeSwitch( "RemoveComponent", "Actor::RemoveEngineComponent", false );
    }

    // A type's functions beyond its members: { name, C++ function }.
    static auto GetExtraMethods( const Schema &schema, const Type &type ) -> std::vector<std::pair<std::string, std::string>> {
        if ( type.mName != "Actor" ) {
            return {};
        }

        std::vector<std::pair<std::string, std::string>> extra{ { "GetBehaviour", "GetLuaBehaviour" } };

        if ( schema.FindComponentEnum() ) {
            for ( const auto *name: { "GetComponent", "AddComponent", "RemoveComponent" } ) {
                extra.emplace_back( name, std::string{ "Actor_" } + name );
            }
        }

        return extra;
    }

    static auto WriteFunctionTable( const Schema &schema, const Type &type, std::ostream &out ) -> bool {
        std::string entries{};

        for ( const auto *listed: GetMembers( type ) ) {
            const auto &member{ *listed };
            if ( member.mKind == MemberKind::eMethod ) {
                entries += "        LuaFunction{ \"" + member.mName + "\", &" + type.mName + "_" + member.mName + " },\n";
            }
        }

        for ( const auto &[name, function]: GetExtraMethods( schema, type ) ) {
            entries += "        LuaFunction{ \"" + name + "\", &" + function + " },\n";
        }

        if ( !entries.empty() ) {
            out << "    static constexpr LuaFunction k" << type.mName << "Functions[]{\n" << entries << "    };\n\n";
        }

        return !entries.empty();
    }

    // __index and __newindex for the properties of an object or static type.
    static auto WriteProperties( const Schema &schema, const Type &type, bool setters, std::ostream &out ) -> bool {
        const auto isStatic{ type.mKind == TypeKind::eStatic };
        std::ostringstream cases{};

        if ( type.mComponent && !setters ) {
            // Components reach their actor and its transform, as in C#.
            cases << "                case LuaAtom::eActor: return Push( lua, LuaActor{ OwnerOf( self.mReference ) } );\n";

            if ( type.mName != "Transform" ) {
                cases << "                case LuaAtom::eTransform: return Push( lua, LuaTransform{ OwnerOf( self.mReference ) } );\n";
            }
        }

        for ( const auto *listed: GetMembers( type ) ) {
            const auto &member{ *listed };
            const auto *function{ member.mKind == MemberKind::eProperty ? FindFunction( schema, member, setters ) : nullptr };

            if ( function ) {
                cases << "                case " << Atom( member.mName ) << ": {\n" << CallBody( schema, *function, 3, "                    " ) << "                }\n";
            }
        }

        if ( cases.str().empty() ) {
            return false;
        }

        out << "    static auto " << type.mName << ( setters ? "_NewIndex" : "_Index" ) << "( lua_State *lua ) -> int {\n        return Protect( lua, [lua]() -> int {\n";

        if ( !isStatic ) {
            WriteSelf( type, out, "            " );
            out << "\n";
        }

        out << "            switch ( static_cast<LuaAtom>( GetMemberAtom( lua ) ) ) {\n" << cases.str() << "                default: "
            << ( setters ? "RaiseUnknownMember( lua, \"" + type.mName + "\", true );" : isStatic ? "return 0;" : "return IndexLuaTypeTable( lua );" ) << "\n            }\n        } );\n    }\n\n";
        return true;
    }

    static auto WriteReadOnly( const Type &type, std::ostream &out ) -> void {
        out << "    static auto " << type.mName << "_NewIndex( lua_State *lua ) -> int {\n        RaiseUnknownMember( lua, \"" << type.mName << "\", true );\n    }\n\n";
    }

    // actor:Method( ... ) without making a function value first.
    static auto WriteNamecall( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        out << "    static auto " << type.mName << "_Namecall( lua_State *lua ) -> int {\n        int atom{ -1 };\n        ( void )lua_namecallatom( lua, &atom );\n\n"
            << "        switch ( static_cast<LuaAtom>( atom ) ) {\n";

        for ( const auto *listed: GetMembers( type ) ) {
            const auto &member{ *listed };
            if ( member.mKind == MemberKind::eMethod && !member.mStatic ) {
                out << "            case " << Atom( member.mName ) << ": return " << type.mName << "_" << member.mName << "( lua );\n";
            }
        }

        for ( const auto &[name, function]: GetExtraMethods( schema, type ) ) {
            out << "            case " << Atom( name ) << ": return " << function << "( lua );\n";
        }

        out << "            default: return CallLuaTypeTable( lua );\n        }\n    }\n\n";
    }

    static auto WriteValue( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        const auto isVector{ type.mName == kVectorType };
        const auto arithmetic{ IsArithmetic( type ) };
        const auto held{ HeldType( type ) };

        out << "    static auto " << type.mName << "_Index( lua_State *lua ) -> int {\n        const auto self{ Check<" << held << ">( lua, 1 ) };\n        const auto atom{ GetMemberAtom( lua ) };\n\n"
            << "        switch ( static_cast<LuaAtom>( atom ) ) {\n";

        for ( const auto &field: type.mFields ) {
            const auto member{ "self." + MemberName( field.mName ) };
            out << "            case " << Atom( field.mName ) << ": return Push( lua, ";

            if ( schema.Find( field.mType ).mKind == TypeKind::eObject ) {
                out << member << ".mActor ? std::optional{ " << HandleName( field.mType ) << "{ " << member << " } } : std::nullopt );\n";
            }
            else {
                out << member << " );\n";
            }
        }

        out << "            default: break;\n        }\n\n";

        if ( arithmetic ) {
            out << "        if ( const auto count{ IndexLuaVector( lua, atom, self ) } ) {\n            return count;\n        }\n\n";
        }

        out << "        return IndexLuaTypeTable( lua );\n    }\n\n";

        if ( !isVector ) {
            out << "    static auto " << type.mName << "_NewIndex( lua_State *lua ) -> int {\n        ( void )Check<" << held << ">( lua, 1 );\n        auto &self{ *To<" << held << ">( lua, 1 ) };\n\n"
                << "        switch ( static_cast<LuaAtom>( GetMemberAtom( lua ) ) ) {\n";

            for ( const auto &field: type.mFields ) {
                const auto &fieldType{ schema.Find( field.mType ) };

                if ( fieldType.mKind == TypeKind::eObject ) {
                    continue;
                }

                const auto read{ fieldType.mKind == TypeKind::eEnum ? "CheckEnum<abi::" + field.mType + ">( lua, 3, " + std::to_string( fieldType.mValues.size() ) + " )"
                                 : fieldType.mKind == TypeKind::eValue ? "Check<abi::" + field.mType + ">( lua, 3 )" : "Check<core::" + field.mType + ">( lua, 3 )" };
                out << "            case " << Atom( field.mName ) << ": self." << MemberName( field.mName ) << " = " << read << "; return 0;\n";
            }

            out << "            default: RaiseUnknownMember( lua, \"" << type.mName << "\", true );\n        }\n    }\n\n";
        }

        // The first argument is the global table that was called.
        out << "    static auto " << type.mName << "_New( lua_State *lua ) -> int {\n        return Push( lua, " << held << "{";

        if ( arithmetic ) {
            for ( std::size_t index{}; index < type.mFields.size(); ++index ) {
                out << ( index > 0 ? ", " : " " ) << "." << MemberName( type.mFields[index].mName ) << " = static_cast<core::f32>( luaL_optnumber( lua, " << index + 2 << ", 0.0 ) )";
            }

            out << " ";
        }

        out << "} );\n    }\n\n";
    }

    auto WriteLuaHeader( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// What Lua holds for each type, and the numbers of the member names. Objects hold an ActorRef.\n\n"
            << "#ifndef MIKOTO_SCRIPTING_LUA_SCRIPT_API_G_HH\n#define MIKOTO_SCRIPTING_LUA_SCRIPT_API_G_HH\n\n"
            << "#include <optional>\n\n#include <Scripting/Api/LuaScriptApi.hh>\n#include <Scripting/Api/ScriptApiBridge.hh>\n\n"
            << "namespace mikoto::scripting::api {\n\n";

        // Luau numbers a string once, when it is made, so members are found with a switch.
        out << "    enum class LuaAtom : core::i16 {\n        eNone = -1,\n";

        for ( const auto &atom: GetAtoms( schema ) ) {
            out << "        e" << atom << ",\n";
        }

        out << "    };\n\n    inline constexpr const char *kLuaAtomNames[]{\n";

        for ( const auto &atom: GetAtoms( schema ) ) {
            out << "        \"" << atom << "\",\n";
        }

        out << "    };\n\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eObject ) {
                out << "    struct " << HandleName( type.mName ) << " {\n        abi::ActorRef mReference{};\n    };\n\n";
            }
            else if ( type.mKind == TypeKind::eResource && !type.mInternal ) {
                out << "    struct " << HandleName( type.mName ) << " {\n        core::u64 mHandle{};\n    };\n\n";
            }
        }

        // Tag 0 is userdata without a type.
        int tag{ 1 };

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eValue && type.mName == kVectorType ) {
                out << "    template<>\n    struct LuaTypeTraits<abi::Vector3> {\n        static constexpr const char *kName{ \"Vector3\" };\n    };\n\n";
            }
            else if ( type.mKind == TypeKind::eValue || type.mKind == TypeKind::eObject || ( type.mKind == TypeKind::eResource && !type.mInternal ) ) {
                out << "    template<>\n    struct LuaTypeTraits<" << HeldType( type ) << "> {\n        static constexpr int kTag{ " << tag++
                    << " };\n        static constexpr const char *kName{ \"" << type.mName << "\" };\n    };\n\n";
            }
        }

        out << "    static_assert( " << tag << " <= LUA_UTAG_LIMIT );\n\n"
            << "    template<typename Handle>\n"
            << "    auto ToLua( const scene::Actor *actor ) -> std::optional<Handle> {\n"
            << "        return actor ? std::optional<Handle>{ Handle{ MakeRef( actor ) } } : std::nullopt;\n    }\n\n"
            << "    /** An object argument's actor; nullptr for nil, and for an actor that is gone. */\n"
            << "    template<typename Handle>\n"
            << "    auto CheckActor( lua_State *lua, int index ) -> scene::Actor * {\n"
            << "        if ( lua_isnoneornil( lua, index ) ) {\n            return nullptr;\n        }\n\n"
            << "        const auto handle{ Check<Handle>( lua, index ) };\n        return ResolveOptional( &handle.mReference );\n    }\n\n"
            << "    /** A resource, which Lua's userdata lets go of; nil for none. */\n"
            << "    template<typename Handle>\n"
            << "    auto ToLuaResource( core::u64 handle ) -> std::optional<Handle> {\n"
            << "        return handle != 0 ? std::optional<Handle>{ Handle{ handle } } : std::nullopt;\n    }\n\n"
            << "    /** A resource argument's number; 0 for nil. */\n"
            << "    template<typename Handle>\n"
            << "    auto CheckResource( lua_State *lua, int index ) -> core::u64 {\n"
            << "        return lua_isnoneornil( lua, index ) ? core::u64{} : Check<Handle>( lua, index ).mHandle;\n    }\n\n"
            << "    /** An engine value as the ABI struct Lua holds. */\n"
            << "    template<typename Abi, typename Engine>\n"
            << "    auto ToLuaValue( const Engine &value ) -> Abi {\n        Abi result{};\n        ToAbi( value, result );\n        return result;\n    }\n\n"
            << "    /** The actor an object belongs to: its reference without the instance. */\n"
            << "    inline auto OwnerOf( const abi::ActorRef &reference ) -> abi::ActorRef {\n"
            << "        return { .mWorld = reference.mWorld, .mActor = reference.mActor };\n    }\n\n"
            << "    // The properties of the maths types besides their fields ( LuaMath.cc ). 0: not one.\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eValue && IsArithmetic( type ) ) {
                out << "    auto IndexLuaVector( lua_State *lua, int atom, const abi::" << type.mName << " &value ) -> int;\n";
            }
        }

        out << "\n}// namespace mikoto::scripting::api\n\n#endif// MIKOTO_SCRIPTING_LUA_SCRIPT_API_G_HH\n";
    }

    static auto WriteRegistration( const Schema &schema, const std::map<std::string, std::set<std::string>> &parts, std::ostream &out ) -> void {
        const auto has{ [&]( const std::string &type, const std::string &part ) {
            return parts.contains( type ) && parts.at( type ).contains( part );
        } };

        const auto pointer{ [&]( const std::string &type, const std::string &part ) {
            return has( type, part ) ? "&" + type + "_" + part : std::string{ "nullptr" };
        } };

        const auto functions{ [&]( const std::string &type ) {
            return has( type, "Functions" ) ? "k" + type + "Functions" : std::string{ "{}" };
        } };

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind != TypeKind::eEnum ) {
                continue;
            }

            out << "    static constexpr const char *k" << type.mName << "Values[]{ ";

            for ( const auto &value: type.mValues ) {
                out << "\"" << value << "\", ";
            }

            out << "};\n";
        }

        out << "\n    auto RegisterLuaScriptApi( lua_State *lua ) -> void {\n";

        for ( const auto &type: schema.GetTypes() ) {
            switch ( type.mKind ) {
                case TypeKind::eEnum:
                    out << "        RegisterLuaEnum( lua, { .mName = \"" << type.mName << "\", .mValues = k" << type.mName << "Values } );\n";
                    break;
                case TypeKind::eStatic:
                    out << "        RegisterLuaStatic( lua, { .mName = \"" << type.mName << "\", .mIndex = " << pointer( type.mName, "Index" ) << ", .mNewIndex = " << pointer( type.mName, "NewIndex" )
                        << ", .mFunctions = " << functions( type.mName ) << " } );\n";
                    break;
                case TypeKind::eValue:
                case TypeKind::eResource:
                case TypeKind::eObject: {
                    if ( type.mInternal ) {
                        break;
                    }

                    const auto isValue{ type.mKind == TypeKind::eValue };
                    out << "        RegisterLuaType( lua, { .mName = \"" << type.mName << "\", .mTag = " << ( type.mName == kVectorType ? "kLuaVectorTag" : "LuaTypeTraits<" + HeldType( type ) + ">::kTag" )
                        << ", .mIsObject = " << ( type.mKind == TypeKind::eObject ? "true" : "false" ) << ",\n            .mIndex = &" << type.mName << "_Index, .mNamecall = &" << ( isValue ? "CallLuaTypeTable" : type.mName + "_Namecall" )
                        << ", .mNewIndex = " << pointer( type.mName, "NewIndex" ) << ", .mConstructor = " << pointer( type.mName, "New" ) << ", .mFunctions = " << functions( type.mName )
                        << ", .mExtend = " << ( isValue && IsArithmetic( type ) ? "&ExtendLua" + type.mName : "nullptr" )
                        << ( type.mKind == TypeKind::eResource ? ", .mRelease = &ReleaseLuaResource" : "" ) << " } );\n";
                    break;
                }
                default: break;
            }
        }

        out << "        ExtendLuaScriptApi( lua );\n    }\n\n";
    }

    // A message's argument as Lua sees it: objects as their userdata, values as their struct.
    static auto WriteMessageArguments( const Schema &schema, std::ostream &out ) -> void {
        const auto readArgument = [&]( const std::string &name ) -> std::string {
            const auto &type{ schema.Find( name ) };

            if ( type.mKind == TypeKind::eObject ) {
                return HandleName( name ) + "{ *static_cast<const abi::ActorRef *>( argument ) }";
            }

            switch ( type.mPrimitive ) {
                case Primitive::eBool: return "*static_cast<const bool *>( argument )";
                case Primitive::eI32: return "*static_cast<const core::i32 *>( argument )";
                case Primitive::eF32: return "*static_cast<const float *>( argument )";
                case Primitive::eString: return "static_cast<const char *>( argument )";
                default: return "*static_cast<const abi::" + name + " *>( argument )";
            }
        };

        for ( const auto *type: schema.GetInheritableTypes() ) {
            out << "    auto Push" << type->mName << "MessageArgument( lua_State *lua, abi::" << type->mName << "Message message, const void *argument ) -> void {\n"
                << "        if ( !argument ) {\n            lua_pushnil( lua );\n            return;\n        }\n\n        switch ( message ) {\n";

            for ( const auto &message: type->mMessages ) {
                if ( !message.mParameters.empty() ) {
                    out << "            case abi::" << type->mName << "Message::" << EnumeratorName( message.mName ) << ":\n                Push( lua, " << readArgument( message.mParameters.front().mType )
                        << " );\n                break;\n";
                }
            }

            out << "            default:\n                lua_pushnil( lua );\n                break;\n        }\n    }\n\n";
        }
    }

    auto WriteLua( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// Lua reaches the same engine functions as the C ABI, with the same names. Objects are\n"
            << "// userdata over an ActorRef; a missing actor raises a Lua error.\n\n"
            << "#include <optional>\n\n#include <Scripting/Api/LuaScriptApi.hh>\n#include <Scripting/Api/ScriptApiBridge.hh>\n\n"
            << "#include \"LuaScriptApi.g.hh\"\n#include \"ScriptApiImplementation.g.hh\"\n\n"
            << "namespace mikoto::scripting::api {\n\n";

        // What was written for each type, by the suffix of its C++ name.
        std::map<std::string, std::set<std::string>> parts{};

        for ( const auto &type: schema.GetTypes() ) {
            auto &written{ parts[type.mName] };

            if ( type.mKind == TypeKind::eValue ) {
                WriteValue( schema, type, out );
                written.insert( { "New", "Index" } );

                if ( type.mName != kVectorType ) {
                    written.insert( "NewIndex" );
                }

                continue;
            }

            if ( type.mInternal || ( type.mKind != TypeKind::eStatic && type.mKind != TypeKind::eObject && type.mKind != TypeKind::eResource ) ) {
                continue;
            }

            WriteMethods( schema, type, out );

            if ( type.mName == "Actor" ) {
                WriteComponentAccess( schema, out );
            }

            if ( WriteFunctionTable( schema, type, out ) ) {
                written.insert( "Functions" );
            }

            if ( WriteProperties( schema, type, false, out ) ) {
                written.insert( "Index" );
            }

            if ( WriteProperties( schema, type, true, out ) ) {
                written.insert( "NewIndex" );
            }
            else if ( type.mKind != TypeKind::eStatic || written.contains( "Index" ) ) {
                WriteReadOnly( type, out );
                written.insert( "NewIndex" );
            }

            if ( type.mKind != TypeKind::eStatic ) {
                WriteNamecall( schema, type, out );
            }
        }

        WriteRegistration( schema, parts, out );
        WriteMessageArguments( schema, out );

        out << "    auto GetLuaMutableGlobals() -> const char *const * {\n        static constexpr const char *kGlobals[]{ ";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eStatic && parts[type.mName].contains( "Index" ) ) {
                out << "\"" << type.mName << "\", ";
            }
        }

        out << "\"Shared\", nullptr };\n        return kGlobals;\n    }\n\n}// namespace mikoto::scripting::api\n";
    }

}// namespace mikoto::scriptgen
