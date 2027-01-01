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

#include <format>
#include <stdexcept>
#include <unordered_map>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    // The engine type each value type converts to ( ScriptApiBridge.hh holds the conversions ).
    // ---------------------------------------------------------------- ABI

    // ABI types are always written qualified: the same signatures appear inside the ABI's own
    // namespace and in the engine thunks, where api::Space and abi::Space both exist.
    static constexpr std::string_view kAbiNamespace{ "abi::" };

    static auto AbiType( const std::string &name ) -> std::string {
        return std::string{ kAbiNamespace } + name;
    }

    static auto AbiPrimitive( Primitive primitive ) -> std::string {
        switch ( primitive ) {
            case Primitive::eBool: return "std::uint8_t";
            case Primitive::eI32: return "std::int32_t";
            case Primitive::eU32: return "std::uint32_t";
            case Primitive::eF32: return "float";
            case Primitive::eF64: return "double";
            case Primitive::eU64: return "std::uint64_t";
            default: return {};
        }
    }

    /** One parameter as the C ABI takes it ( strings in as UTF-8, values and objects by pointer ). */
    static auto AbiInput( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eBytes ) {
                    return "const void *" + parameter.mName + ", std::uint32_t " + parameter.mName + "Size";
                }

                return type.mPrimitive == Primitive::eString ? "const char *" + parameter.mName : AbiPrimitive( type.mPrimitive ) + " " + parameter.mName;
            case TypeKind::eValue: return ( parameter.mOut ? "" : "const " ) + AbiType( type.mName ) + " *" + parameter.mName;
            case TypeKind::eEnum: return "std::uint32_t " + parameter.mName;
            case TypeKind::eObject: return "const " + AbiType( "ActorRef" ) + " *" + parameter.mName;
            case TypeKind::eResource: return "std::uint64_t " + parameter.mName;
            default: throw std::runtime_error( "'" + type.mName + "' cannot be a parameter" );
        }
    }

    /** The result parameters: a pointer to fill, or a buffer for strings. */
    static auto IsList( const Function &function ) -> bool {
        return function.mMember->mKind == MemberKind::eMethod && function.mMember->mList;
    }

    static auto EngineList( const Schema &schema, const std::string &element ) -> std::string {
        return schema.Find( element ).mKind == TypeKind::eValue ? "eastl::vector<" + GetEngineValueType( element ) + ">" : "eastl::vector<scene::Actor *>";
    }

    static auto AbiOutput( const Schema &schema, const Function &function ) -> std::vector<std::string> {
        const auto result{ function.GetResult() };

        if ( result.empty() ) {
            return {};
        }

        // A list fills the caller's buffer up to its capacity and reports the full count, so a
        // caller with too small a buffer can call again.
        if ( IsList( function ) ) {
            const bool isValue{ schema.Find( result ).mKind == TypeKind::eValue };
            return { AbiType( isValue ? result : "ActorRef" ) + " *buffer", "std::uint32_t capacity", "std::uint32_t *count" };
        }

        const auto &type{ schema.Find( result ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eString ) {
                    return { "char *buffer", "std::uint32_t capacity", "std::uint32_t *length" };
                }

                if ( type.mPrimitive == Primitive::eBytes ) {
                    return { "void *buffer", "std::uint32_t capacity", "std::uint32_t *length" };
                }

                return { AbiPrimitive( type.mPrimitive ) + " *result" };
            case TypeKind::eValue: return { AbiType( type.mName ) + " *result" };
            case TypeKind::eEnum: return { "std::uint32_t *result" };
            case TypeKind::eObject: return { AbiType( "ActorRef" ) + " *result" };
            case TypeKind::eResource: return { "std::uint64_t *result" };
            default: throw std::runtime_error( "'" + type.mName + "' cannot be a result" );
        }
    }

    static auto AbiParameters( const Schema &schema, const Function &function ) -> std::vector<std::string> {
        std::vector<std::string> parameters{};

        if ( function.HasSelf() ) {
            parameters.push_back( function.mOwner->mKind == TypeKind::eResource ? "std::uint64_t self" : "const " + AbiType( "ActorRef" ) + " *self" );
        }

        for ( const auto &parameter: function.GetParameters() ) {
            parameters.push_back( AbiInput( schema, parameter ) );
        }

        for ( const auto &output: AbiOutput( schema, function ) ) {
            parameters.push_back( output );
        }

        return parameters;
    }

    static auto Join( const std::vector<std::string> &parts, const std::string &separator ) -> std::string {
        std::string joined{};

        for ( std::size_t index{}; index < parts.size(); ++index ) {
            joined += ( index > 0 ? separator : std::string{} ) + parts[index];
        }

        return joined;
    }

    static auto Describe( const Function &function ) -> std::string {
        const auto access{ function.mMember->mKind == MemberKind::eMethod ? "" : ( function.mSetter ? " ( set )" : " ( get )" ) };
        return function.mOwner->mName + "." + function.mMember->mName + access;
    }

    auto WriteAbiHeader( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// The C ABI of Mikoto's scripting API: every language calls the engine through ScriptApi.\n"
            << "// Results come back through pointers; each call returns kOk, kMissingObject ( the object's\n"
            << "// actor is gone ) or kFailed ( the engine refused the call and logged why ).\n\n"
            << "#ifndef MIKOTO_SCRIPTING_ABI_G_HH\n#define MIKOTO_SCRIPTING_ABI_G_HH\n\n#include <cstdint>\n\n"
            << "namespace mikoto::scripting::abi {\n\n"
            << std::format( "    inline constexpr std::uint64_t kApiHash{{ 0x{:016x}ull }};\n\n", schema.GetHash() )
            << "    inline constexpr std::int32_t kOk{ 1 };\n"
            << "    inline constexpr std::int32_t kMissingObject{ 0 };\n"
            << "    inline constexpr std::int32_t kFailed{ -1 };\n\n"
            << "    /** An actor in a world: what every object type crosses the ABI as. Zeros are no actor.\n"
            << "     * mInstance names one of several instanced objects on the actor ( a behaviour ), zero otherwise.\n"
            << "     */\n"
            << "    struct ActorRef {\n        std::uint64_t mWorld{};\n        std::uint64_t mActor{};\n        std::uint64_t mInstance{};\n    };\n\n";

        // The messages of each inheritable type: an index each language maps to its own method.
        for ( const auto *type: schema.GetInheritableTypes() ) {
            out << "    /** What the engine sends a " << type->mName << ", in the order of ScriptApi.yaml. */\n"
                << "    enum class " << type->mName << "Message : std::uint32_t {\n";

            for ( const auto &message: type->mMessages ) {
                out << "        " << EnumeratorName( message.mName ) << ",\n";
            }

            out << "    };\n\n"
                << "    inline constexpr std::uint32_t k" << type->mName << "MessageCount{ " << type->mMessages.size() << " };\n\n"
                << "    inline constexpr const char *k" << type->mName << "MessageNames[]{\n";

            for ( const auto &message: type->mMessages ) {
                out << "        \"" << message.mName << "\",\n";
            }

            out << "    };\n\n";
        }

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eValue ) {
                out << "    /** " << type.mDoc << " */\n    struct " << type.mName << " {\n";

                for ( const auto &field: type.mFields ) {
                    const auto &fieldType{ schema.Find( field.mType ) };
                    const auto declared{ fieldType.mKind == TypeKind::eObject ? std::string{ "ActorRef" } : field.mType == "f32" ? "float" : field.mType == "i32" ? "std::int32_t" : field.mType };
                    out << "        " << declared << " " << MemberName( field.mName ) << "{};\n";
                }

                out << "    };\n\n";
            }
            else if ( type.mKind == TypeKind::eEnum ) {
                out << "    /** " << type.mDoc << " */\n    enum class " << type.mName << " : std::uint32_t {\n";

                for ( const auto &value: type.mValues ) {
                    out << "        " << EnumeratorName( value ) << ",\n";
                }

                // The values' names, in order, for tools that show or parse them ( the editor ).
                out << "    };\n\n    inline constexpr const char *k" << type.mName << "Names[]{\n";

                for ( const auto &value: type.mValues ) {
                    out << "        \"" << value << "\",\n";
                }

                out << "    };\n\n";
            }
        }

        out << "    struct ScriptApi {\n        std::uint32_t mSize{};\n        std::uint64_t mHash{};\n";

        for ( const auto &function: schema.GetFunctions() ) {
            out << "\n        /** " << Describe( function ) << ": " << function.mMember->mDoc << " */\n"
                << "        std::int32_t ( *m" << function.mName << " )( " << Join( AbiParameters( schema, function ), ", " ) << " ){};\n";
        }

        out << "    };\n\n}// namespace mikoto::scripting::abi\n\n#endif// MIKOTO_SCRIPTING_ABI_G_HH\n";
    }

    // ---------------------------------------------------------------- engine declarations

    static auto EngineType( const Schema &schema, const std::string &name, bool result ) -> std::string {
        if ( name.empty() ) {
            return "void";
        }

        const auto &type{ schema.Find( name ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eBool: return "bool";
                    case Primitive::eI32: return "core::i32";
                    case Primitive::eU32: return "core::u32";
                    case Primitive::eF32: return "core::f32";
                    case Primitive::eF64: return "core::f64";
                    case Primitive::eU64: return "core::u64";
                    case Primitive::eBytes: return result ? "eastl::vector<core::ubyte>" : "eastl::span<const core::ubyte>";
                    case Primitive::eString: return result ? "eastl::string" : "eastl::string_view";
                    default: return {};
                }
            case TypeKind::eValue: return result ? GetEngineValueType( name ) : "const " + GetEngineValueType( name ) + " &";
            case TypeKind::eEnum: return name;
            case TypeKind::eObject: return "scene::Actor *";
            case TypeKind::eResource: return "core::u64";
            default: throw std::runtime_error( "'" + name + "' has no engine type" );
        }
    }

    static auto EngineParameters( const Schema &schema, const Function &function ) -> std::vector<std::string> {
        std::vector<std::string> parameters{};

        if ( function.HasSelf() ) {
            parameters.push_back( function.mOwner->mKind == TypeKind::eResource ? "core::u64 self" : "scene::Actor &self" );

            if ( function.mOwner->mInstanced ) {
                parameters.push_back( "core::u64 instance" );
            }
        }

        for ( const auto &parameter: function.GetParameters() ) {
            const auto type{ parameter.mOut ? GetEngineValueType( parameter.mType ) + " &" : EngineType( schema, parameter.mType, false ) };
            parameters.push_back( type + ( type.ends_with( '&' ) || type.ends_with( '*' ) ? "" : " " ) + parameter.mName );
        }

        return parameters;
    }

    /** The engine function's name inside its type's namespace: GetPosition, SetPosition, Translate. */
    static auto EngineName( const Function &function ) -> std::string {
        return function.mName.substr( function.mOwner->mName.size() );
    }

    auto WriteEngineDeclarations( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// The engine side of every scripting entry point, one namespace per type. They are written\n"
            << "// by hand in Scripting/Api/Sources and run on the engine thread; an exception becomes the\n"
            << "// caller's kFailed and a Console message.\n\n"
            << "#ifndef MIKOTO_SCRIPTING_API_IMPLEMENTATION_G_HH\n#define MIKOTO_SCRIPTING_API_IMPLEMENTATION_G_HH\n\n"
            << "#include <EASTL/span.h>\n#include <EASTL/string.h>\n#include <EASTL/string_view.h>\n#include <EASTL/vector.h>\n\n#include <Core/Core.hh>\n#include <Core/Types.hh>\n\n"
            << "#include \"MikotoScriptAbi.g.hh\"\n\n"
            << "namespace mikoto::scene {\n    class Actor;\n}\n\n"
            << "namespace mikoto::scripting::api {\n\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind != TypeKind::eEnum ) {
                continue;
            }

            out << "    /** " << type.mDoc << " */\n    enum class " << type.mName << " : core::u32 {\n";

            for ( const auto &value: type.mValues ) {
                out << "        " << EnumeratorName( value ) << ",\n";
            }

            out << "    };\n\n    inline constexpr core::u32 k" << type.mName << "Count{ " << type.mValues.size() << " };\n\n";
        }

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind != TypeKind::eStatic && type.mKind != TypeKind::eObject && type.mKind != TypeKind::eResource ) {
                continue;
            }

            out << "    /** " << type.mDoc << " */\n    namespace " << type.mName << " {\n";
            bool first{ true };

            for ( const auto &function: schema.GetFunctions() ) {
                if ( function.mOwner != &type ) {
                    continue;
                }

                const auto result{ function.GetResult() };
                const auto parameters{ Join( EngineParameters( schema, function ), ", " ) };
                out << ( first ? "" : "\n" ) << "        /** " << function.mMember->mDoc << " */\n        "
                    << ( result.empty() ? "" : "MKT_NODISCARD " ) << "auto " << EngineName( function ) << ( parameters.empty() ? "()" : "( " + parameters + " )" )
                    << " -> " << ( IsList( function ) ? EngineList( schema, result ) : EngineType( schema, result, true ) ) << ";\n";
                first = false;
            }

            // GetComponent's test, written with the component's other functions.
            if ( type.mComponent && !type.mInstanced && !type.mInheritable ) {
                out << ( first ? "" : "\n" ) << "        /** Whether the actor has this component ( GetComponent ). */\n"
                    << "        MKT_NODISCARD auto Exists( scene::Actor &self ) -> bool;\n";
            }

            out << "    }// namespace " << type.mName << "\n\n";
        }

        if ( const auto *components{ schema.FindComponentEnum() } ) {
            out << "    /** Whether @p self has the component @p type: each type's Exists. */\n"
                << "    MKT_NODISCARD auto HasComponentOf( scene::Actor &self, " << components->mName << " type ) -> bool;\n\n";
        }

        out << "    /** The table every language calls ( ScriptApi.g.cc ). */\n"
            << "    MKT_NODISCARD auto GetScriptApi() -> const abi::ScriptApi &;\n\n"
            << "}// namespace mikoto::scripting::api\n\n#endif// MIKOTO_SCRIPTING_API_IMPLEMENTATION_G_HH\n";
    }

    // ---------------------------------------------------------------- engine thunks

    /** An ABI argument converted to its engine type. */
    static auto ToEngine( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };
        const auto &name{ parameter.mName };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eBool ) {
                    return name + " != 0";
                }

                if ( type.mPrimitive == Primitive::eBytes ) {
                    return "ToBytes( " + name + ", " + name + "Size )";
                }

                return type.mPrimitive == Primitive::eString ? "ToView( " + name + " )" : name;
            case TypeKind::eValue: return "FromAbi( *" + name + " )";
            case TypeKind::eEnum: return "ToEnum<" + type.mName + ">( " + name + ", k" + type.mName + "Count )";
            case TypeKind::eObject: return "ResolveOptional( " + name + " )";
            default: return name;
        }
    }

    /** The statement storing @p call's engine result through the ABI's result parameters. */
    static auto StoreResult( const Schema &schema, const std::string &result, const std::string &call ) -> std::string {
        if ( result.empty() ) {
            return call + ";";
        }

        const auto &type{ schema.Find( result ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eBool ) {
                    return "*result = " + call + " ? 1 : 0;";
                }

                if ( type.mPrimitive == Primitive::eBytes ) {
                    return "CopyBytes( " + call + ", buffer, capacity, length );";
                }

                return type.mPrimitive == Primitive::eString ? "CopyString( " + call + ", buffer, capacity, length );" : "*result = " + call + ";";
            case TypeKind::eValue: return "ToAbi( " + call + ", *result );";
            case TypeKind::eEnum: return "*result = static_cast<std::uint32_t>( " + call + " );";
            case TypeKind::eObject: return "*result = MakeRef( " + call + " );";
            case TypeKind::eResource: return "*result = " + call + ";";
            default: return call + ";";
        }
    }

    auto WriteEngineThunks( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// Each entry point resolves its object, converts the ABI values ( ScriptApiBridge.hh ),\n"
            << "// calls the engine function and stores the result.\n\n"
            << "#include <Scripting/Api/ScriptApiBridge.hh>\n\n#include \"ScriptApiImplementation.g.hh\"\n\n"
            << "namespace mikoto::scripting::api {\n\n";

        for ( const auto &function: schema.GetFunctions() ) {
            std::vector<std::string> arguments{};

            const bool isResource{ function.mOwner->mKind == TypeKind::eResource };

            if ( function.HasSelf() ) {
                arguments.push_back( isResource ? "self" : "actor" );

                if ( function.mOwner->mInstanced ) {
                    arguments.push_back( "self->mInstance" );
                }
            }

            // An out parameter is an engine value the call fills, copied to the caller's afterwards.
            std::string prelude{};
            std::string epilogue{};

            for ( const auto &parameter: function.GetParameters() ) {
                if ( parameter.mOut ) {
                    prelude += GetEngineValueType( parameter.mType ) + " " + parameter.mName + "Value{};\n            ";
                    epilogue += "\n            ToAbi( " + parameter.mName + "Value, *" + parameter.mName + " );";
                    arguments.push_back( parameter.mName + "Value" );
                    continue;
                }

                arguments.push_back( ToEngine( schema, parameter ) );
            }

            const auto &owner{ function.mOwner->mName };
            const auto call{ owner + "::" + EngineName( function ) + ( arguments.empty() ? "()" : "( " + Join( arguments, ", " ) + " )" ) };

            const auto store{ prelude + ( IsList( function ) ? "CopyList( " + call + ", buffer, capacity, count );" : StoreResult( schema, function.GetResult(), call ) ) + epilogue };
            const auto description{ owner + "." + function.mMember->mName };

            out << "    static auto " << function.mName << "( " << Join( AbiParameters( schema, function ), ", " ) << " ) -> std::int32_t {\n";

            if ( function.HasSelf() && !isResource ) {
                out << "        return InvokeOn( \"" << description << "\", self, [&]( scene::Actor &actor ) {\n"
                    << "            " << store << "\n        } );\n";
            }
            else {
                out << "        return Invoke( \"" << description << "\", [&] {\n"
                    << "            " << store << "\n        } );\n";
            }

            out << "    }\n\n";
        }

        if ( const auto *components{ schema.FindComponentEnum() } ) {
            out << "    auto HasComponentOf( scene::Actor &self, " << components->mName << " type ) -> bool {\n        switch ( type ) {\n";

            for ( const auto *component: schema.GetComponentTypes() ) {
                out << "            case " << components->mName << "::" << EnumeratorName( component->mName ) << ": return " << component->mName << "::Exists( self );\n";
            }

            out << "            default: return false;\n        }\n    }\n\n";
        }

        out << "    auto GetScriptApi() -> const abi::ScriptApi & {\n"
            << "        static constexpr abi::ScriptApi kApi{\n"
            << "            .mSize = sizeof( abi::ScriptApi ),\n"
            << "            .mHash = abi::kApiHash,\n";

        for ( const auto &function: schema.GetFunctions() ) {
            out << "            .m" << function.mName << " = &" << function.mName << ",\n";
        }

        out << "        };\n\n        return kApi;\n    }\n\n}// namespace mikoto::scripting::api\n";
    }

}// namespace mikoto::scriptgen
