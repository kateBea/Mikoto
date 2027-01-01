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

#include <stdexcept>

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    // As C#: strings come back through a stack buffer first.
    static constexpr std::size_t kStringStackBytes{ 256 };

    // Lists come back through a buffer of this many references first.
    static constexpr std::size_t kListCapacity{ 64 };

    static auto Join( const std::vector<std::string> &parts ) -> std::string {
        std::string joined{};

        for ( std::size_t index{}; index < parts.size(); ++index ) {
            joined += ( index > 0 ? ", " : "" ) + parts[index];
        }

        return joined;
    }

    static auto Parenthesize( const std::string &list ) -> std::string {
        return list.empty() ? "()" : "( " + list + " )";
    }

    static auto NativeType( const Schema &schema, const std::string &name, bool result ) -> std::string {
        if ( name.empty() ) {
            return "void";
        }

        const auto &type{ schema.Find( name ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eBool: return "bool";
                    case Primitive::eI32: return "std::int32_t";
                    case Primitive::eU32: return "std::uint32_t";
                    case Primitive::eF32: return "float";
                    case Primitive::eF64: return "double";
                    case Primitive::eU64: return "std::uint64_t";
                    case Primitive::eBytes: return result ? "std::vector<std::byte>" : "std::span<const std::byte>";
                    case Primitive::eString: return result ? "std::string" : "std::string_view";
                    default: return {};
                }
            case TypeKind::eValue: return result ? name : "const " + name + " &";
            case TypeKind::eEnum: return name;
            case TypeKind::eObject: return result ? "std::optional<" + name + ">" : "const " + name + " *";
            case TypeKind::eResource: return result ? name : "const " + name + " &";
            default: return {};
        }
    }

    /** The C++ name: GetPosition / SetPosition for properties, the method's own name otherwise. */
    static auto NativeName( const Function &function ) -> std::string {
        return function.mName.substr( function.mOwner->mName.size() );
    }

    /** A schema number as a C++ float literal: "1" -> "1.0f", "0.2" -> "0.2f". */
    static auto FloatLiteral( const std::string &value ) -> std::string {
        return value + ( value.find_first_of( ".eE" ) == std::string::npos ? ".0f" : "f" );
    }

    static auto DefaultExpression( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };
        const auto &value{ *parameter.mDefault };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eF32: return FloatLiteral( value );
                    case Primitive::eString: return "\"" + value + "\"";
                    default: return value;
                }
            case TypeKind::eEnum: return type.mName + "::" + EnumeratorName( value );
            case TypeKind::eValue: {
                std::vector<std::string> components{};

                for ( const auto &component: SplitDefault( value ) ) {
                    components.push_back( FloatLiteral( component ) );
                }

                return type.mName + "{ " + Join( components ) + " }";
            }
            case TypeKind::eObject: return "nullptr";
            case TypeKind::eResource: return type.mName + "{}";
            default: return value;
        }
    }

    static auto Declaration( const Schema &schema, const Function &function, bool withDefaults, bool qualified ) -> std::string {
        std::vector<std::string> parameters{};

        for ( const auto &parameter: function.GetParameters() ) {
            const auto type{ parameter.mOut ? parameter.mType + " &" : NativeType( schema, parameter.mType, false ) };
            auto declared{ type + ( type.ends_with( '&' ) || type.ends_with( '*' ) ? "" : " " ) + parameter.mName };

            if ( withDefaults && parameter.mDefault ) {
                declared += " = " + DefaultExpression( schema, parameter );
            }

            parameters.push_back( declared );
        }

        const auto owner{ function.mOwner };
        const auto staticMember{ owner->mKind == TypeKind::eStatic || function.mMember->mStatic };
        const auto name{ qualified ? owner->mName + "::" + NativeName( function ) : NativeName( function ) };
        // Objects are handles to the engine's, as pointers are: a const handle still changes the
        // actor, so every member is const.
        const auto constant{ !staticMember ? " const" : "" };
        const auto list{ function.mMember->mKind == MemberKind::eMethod && function.mMember->mList };
        const auto result{ list ? "std::vector<" + function.GetResult() + ">" : NativeType( schema, function.GetResult(), true ) };
        return ( qualified ? "inline auto " : ( staticMember ? "static auto " : "auto " ) ) + name + Parenthesize( Join( parameters ) ) + constant + " -> " + result;
    }

    static auto WriteBody( const Schema &schema, const Function &function, std::ostream &out ) -> void {
        const auto description{ function.mOwner->mName + "." + function.mMember->mName };
        std::vector<std::string> arguments{};
        std::vector<std::string> prelude{};

        if ( function.HasSelf() ) {
            arguments.push_back( function.mOwner->mKind == TypeKind::eResource ? "GetHandle()" : "&mReference" );
        }

        for ( const auto &parameter: function.GetParameters() ) {
            const auto &type{ schema.Find( parameter.mType ) };
            const auto &name{ parameter.mName };

            switch ( type.mKind ) {
                case TypeKind::ePrimitive:
                    if ( type.mPrimitive == Primitive::eBool ) {
                        arguments.push_back( "static_cast<std::uint8_t>( " + name + " ? 1 : 0 )" );
                    }
                    else if ( type.mPrimitive == Primitive::eBytes ) {
                        arguments.push_back( name + ".data(), static_cast<std::uint32_t>( " + name + ".size() )" );
                    }
                    else if ( type.mPrimitive == Primitive::eString ) {
                        prelude.push_back( "const std::string " + name + "Text{ " + name + " };" );
                        arguments.push_back( name + "Text.c_str()" );
                    }
                    else {
                        arguments.push_back( name );
                    }

                    break;
                case TypeKind::eValue: arguments.push_back( "&" + name ); break;
                case TypeKind::eEnum: arguments.push_back( "static_cast<std::uint32_t>( " + name + " )" ); break;
                case TypeKind::eObject:
                    prelude.push_back( "const ActorRef " + name + "Reference{ " + name + " ? " + name + "->GetReference() : ActorRef{} };" );
                    arguments.push_back( "&" + name + "Reference" );
                    break;
                case TypeKind::eResource: arguments.push_back( name + ".GetHandle()" ); break;
                default: break;
            }
        }

        const auto call{ [&]( const std::vector<std::string> &extra ) {
            auto all{ arguments };
            all.insert( all.end(), extra.begin(), extra.end() );
            return "Check( gScriptApi->m" + function.mName + "( " + Join( all ) + " ), \"" + description + "\" );";
        } };

        for ( const auto &line: prelude ) {
            out << "        " << line << "\n";
        }

        const auto result{ function.GetResult() };

        if ( result.empty() ) {
            out << "        " << call( {} ) << "\n";
            return;
        }

        const auto &type{ schema.Find( result ) };

        // Like strings: a buffer, and a second call with the reported count when it was too small.
        if ( function.mMember->mKind == MemberKind::eMethod && function.mMember->mList && type.mKind == TypeKind::eValue ) {
            const std::vector<std::string> output{ "result.data()", "static_cast<std::uint32_t>( result.size() )", "&count" };
            out << "        std::vector<" << result << "> result( " << kListCapacity << " );\n"
                << "        std::uint32_t count{};\n"
                << "        " << call( output ) << "\n\n"
                << "        if ( count > result.size() ) {\n"
                << "            result.resize( count );\n"
                << "            " << call( output ) << "\n"
                << "        }\n\n"
                << "        result.resize( count );\n"
                << "        return result;\n";
            return;
        }

        if ( function.mMember->mKind == MemberKind::eMethod && function.mMember->mList ) {
            out << "        std::vector<ActorRef> references( " << kListCapacity << " );\n"
                << "        std::uint32_t count{};\n"
                << "        " << call( { "references.data()", "static_cast<std::uint32_t>( references.size() )", "&count" } ) << "\n\n"
                << "        if ( count > references.size() ) {\n"
                << "            references.resize( count );\n"
                << "            " << call( { "references.data()", "static_cast<std::uint32_t>( references.size() )", "&count" } ) << "\n"
                << "        }\n\n"
                << "        std::vector<" << result << "> result{};\n\n"
                << "        for ( std::uint32_t index{}; index < count && index < references.size(); ++index ) {\n"
                << "            result.emplace_back( references[index] );\n        }\n\n"
                << "        return result;\n";
            return;
        }

        if ( type.mPrimitive == Primitive::eString ) {
            out << "        std::string text( " << kStringStackBytes << ", '\\0' );\n"
                << "        std::uint32_t length{};\n"
                << "        " << call( { "text.data()", "static_cast<std::uint32_t>( text.size() )", "&length" } ) << "\n\n"
                << "        if ( length >= text.size() ) {\n"
                << "            text.resize( length + 1 );\n"
                << "            " << call( { "text.data()", "static_cast<std::uint32_t>( text.size() )", "&length" } ) << "\n"
                << "        }\n\n"
                << "        text.resize( length );\n        return text;\n";
            return;
        }

        if ( type.mPrimitive == Primitive::eBytes ) {
            out << "        std::uint32_t length{};\n"
                << "        " << call( { "nullptr", "0", "&length" } ) << "\n"
                << "        std::vector<std::byte> bytes( length );\n"
                << "        " << call( { "bytes.data()", "length", "&length" } ) << "\n"
                << "        return bytes;\n";
            return;
        }

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                if ( type.mPrimitive == Primitive::eBool ) {
                    out << "        std::uint8_t result{};\n        " << call( { "&result" } ) << "\n        return result != 0;\n";
                }
                else {
                    out << "        " << NativeType( schema, result, true ) << " result{};\n        " << call( { "&result" } ) << "\n        return result;\n";
                }

                break;
            case TypeKind::eValue:
                out << "        " << result << " result{};\n        " << call( { "&result" } ) << "\n        return result;\n";
                break;
            case TypeKind::eEnum:
                out << "        std::uint32_t result{};\n        " << call( { "&result" } ) << "\n        return static_cast<" << result << ">( result );\n";
                break;
            case TypeKind::eObject:
                out << "        ActorRef result{};\n        " << call( { "&result" } ) << "\n"
                    << "        return result.mActor == 0 ? std::nullopt : std::optional<" << result << ">{ " << result << "{ result } };\n";
                break;
            case TypeKind::eResource:
                out << "        std::uint64_t result{};\n        " << call( { "&result" } ) << "\n        return " << result << "{ result };\n";
                break;
            default: break;
        }
    }

    // A native script overrides the messages it needs; the rest are empty. The runtime creates the
    // object, then binds its reference through the access struct before Awake.
    static auto WriteMessages( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        for ( const auto &message: type.mMessages ) {
            std::string parameters{};

            // Never null, so objects come by reference.
            if ( !message.mParameters.empty() ) {
                const auto &parameter{ message.mParameters.front() };
                const bool primitive{ schema.Find( parameter.mType ).mKind == TypeKind::ePrimitive };
                parameters = ( primitive ? NativeType( schema, parameter.mType, false ) + " " : "const " + parameter.mType + " &" ) + parameter.mName;
            }

            out << "        /** " << message.mDoc << " */\n        virtual auto " << message.mName << Parenthesize( parameters ) << " -> void {\n";

            if ( !parameters.empty() ) {
                out << "            ( void )" << message.mParameters.front().mName << ";\n";
            }

            out << "        }\n\n";
        }

        out << "    protected:\n        " << type.mName << "() : Component{ ActorRef{} } {\n        }\n\n"
            << "    private:\n        friend struct " << type.mName << "Access;\n";
    }

    // The module entry point ( 46f's generated factory, or the registration macro ) calls these.
    static auto WriteAccess( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        out << "    /** What the module's entry point uses to drive a " << type.mName << ": bind it, then send it messages. */\n"
            << "    struct " << type.mName << "Access {\n"
            << "        static auto Bind( " << type.mName << " &object, const ActorRef &reference ) -> void {\n"
            << "            object.mReference = reference;\n        }\n\n"
            << "        static auto Send( " << type.mName << " &object, scripting::abi::" << type.mName << "Message message, const void *argument ) -> void {\n"
            << "            switch ( message ) {\n";

        for ( const auto &message: type.mMessages ) {
            out << "                case scripting::abi::" << type.mName << "Message::" << EnumeratorName( message.mName ) << ":\n                    object." << message.mName;

            if ( message.mParameters.empty() ) {
                out << "();\n";
            }
            else {
                // Objects arrive as an ActorRef, values as their struct, strings as their characters.
                const auto &parameter{ message.mParameters.front().mType };
                const auto &parameterType{ schema.Find( parameter ) };

                if ( parameterType.mKind == TypeKind::eObject ) {
                    out << "( " << parameter << "{ *static_cast<const ActorRef *>( argument ) } );\n";
                }
                else if ( parameterType.mPrimitive == Primitive::eString ) {
                    out << "( static_cast<const char *>( argument ) );\n";
                }
                else {
                    out << "( *static_cast<const " << ( parameterType.mKind == TypeKind::ePrimitive ? NativeType( schema, parameter, false ) : parameter ) << " *>( argument ) );\n";
                }
            }

            out << "                    break;\n";
        }

        out << "            }\n        }\n    };\n\n";
    }

    auto WriteNative( const Schema &schema, std::ostream &out ) -> void {
        out << "// " << kGeneratedNotice << "\n"
            << "// The scripting API for native script modules: classes over the C ABI table, which the\n"
            << "// module's entry point binds to gScriptApi. A refused call throws ScriptError.\n\n"
            << "#ifndef MIKOTO_SCRIPT_API_G_HH\n#define MIKOTO_SCRIPT_API_G_HH\n\n"
            << "#include <cstddef>\n#include <cstdint>\n#include <memory>\n#include <optional>\n#include <span>\n#include <stdexcept>\n#include <string>\n#include <string_view>\n#include <vector>\n\n"
            << "#include \"MikotoScriptAbi.g.hh\"\n\nnamespace mikoto::script {\n\n"
            << "    using ActorRef = scripting::abi::ActorRef;\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eValue || type.mKind == TypeKind::eEnum ) {
                out << "    using " << type.mName << " = scripting::abi::" << type.mName << ";\n";
            }
        }

        out << "\n    /** The engine's table, set once by the module's entry point. */\n"
            << "    inline const scripting::abi::ScriptApi *gScriptApi{};\n\n"
            << "    class ScriptError : public std::runtime_error {\n    public:\n        using std::runtime_error::runtime_error;\n    };\n\n"
            << "    inline auto Check( std::int32_t status, const char *member ) -> void {\n"
            << "        if ( status == scripting::abi::kOk ) {\n            return;\n        }\n\n"
            << "        throw ScriptError( std::string{ member } + ( status == scripting::abi::kMissingObject ? \": the actor is gone\" : \": the engine refused the call\" ) );\n"
            << "    }\n\n"
            << "    /** Anything bound to an actor. */\n"
            << "    class Object {\n    public:\n        explicit Object( const ActorRef &reference ) : mReference{ reference } {\n        }\n\n"
            << "        auto GetReference() const -> const ActorRef & {\n            return mReference;\n        }\n\n"
            << "    protected:\n        ActorRef mReference{};\n    };\n\n"
            << "    /** Something on the GPU Device that a script made or loaded. Copies share it, and it goes with the last one. */\n"
            << "    class Resource {\n    public:\n        Resource() = default;\n\n"
            << "        explicit Resource( std::uint64_t handle );\n\n"
            << "        /** The engine's number for it; 0 for none. */\n        auto GetHandle() const -> std::uint64_t {\n            return mHandle ? *mHandle : 0;\n        }\n\n"
            << "        explicit operator bool() const {\n            return GetHandle() != 0;\n        }\n\n"
            << "    private:\n        std::shared_ptr<const std::uint64_t> mHandle{};\n    };\n\n"
            << "    class Actor;\n    class Transform;\n\n"
            << "    /** A part of an actor that GetComponent returns. */\n"
            << "    class Component : public Object {\n    public:\n        using Object::Object;\n\n"
            << "        /** The actor this component belongs to. */\n        auto GetActor() const -> Actor;\n\n"
            << "        /** The actor's transform. */\n        auto GetTransform() const -> Transform;\n    };\n\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind == TypeKind::eResource || ( type.mKind == TypeKind::eObject && type.mName != "Actor" && type.mName != "Transform" ) ) {
                out << "    class " << type.mName << ";\n";
            }
        }

        out << "\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mKind != TypeKind::eStatic && type.mKind != TypeKind::eObject && type.mKind != TypeKind::eResource ) {
                continue;
            }

            const auto object{ type.mKind != TypeKind::eStatic };
            const std::string base{ type.mKind == TypeKind::eResource ? "Resource" : type.mComponent ? "Component" : "Object" };
            out << "    /** " << type.mDoc << " */\n    class " << type.mName << ( object ? " : public " + base : std::string{} ) << " {\n    public:\n";

            // Entries are separated by a blank line, none after the last.
            std::vector<std::string> entries{};

            if ( type.mInheritable ) {
                entries.push_back( "        virtual ~" + type.mName + "() = default;\n" );
            }
            else if ( object ) {
                entries.push_back( "        using " + base + "::" + base + ";\n" );
            }

            // GetComponent<T>: each component class names its ComponentType; Actor asks the engine.
            if ( const auto *components{ schema.FindComponentEnum() } ) {
                if ( type.mComponent && !type.mInstanced && !type.mInheritable ) {
                    entries.push_back( "        static constexpr " + components->mName + " kComponentType{ " + components->mName + "::" + EnumeratorName( type.mName ) + " };\n" );
                }

                if ( type.mName == "Actor" ) {
                    entries.push_back( "        /** The component of type T, or nothing when the actor has none. */\n"
                                       "        template<typename T>\n"
                                       "        auto GetComponent() const -> std::optional<T> {\n"
                                       "            return HasComponent( T::kComponentType ) ? std::optional<T>{ T{ mReference } } : std::nullopt;\n"
                                       "        }\n" );
                    entries.push_back( "        /** The actor's component of type T, added with the editor's starting values when it has\n"
                                       "         * none; nothing when T cannot be added ( AddEngineComponent ). */\n"
                                       "        template<typename T>\n"
                                       "        auto AddComponent() const -> std::optional<T> {\n"
                                       "            return AddEngineComponent( T::kComponentType ) ? std::optional<T>{ T{ mReference } } : std::nullopt;\n"
                                       "        }\n" );
                    entries.push_back( "        /** Removes the actor's component of type T; true when there was one. */\n"
                                       "        template<typename T>\n"
                                       "        auto RemoveComponent() const -> bool {\n"
                                       "            return RemoveEngineComponent( T::kComponentType );\n"
                                       "        }\n" );
                }
            }

            for ( const auto &function: schema.GetFunctions() ) {
                if ( function.mOwner == &type ) {
                    entries.push_back( "        /** " + function.mMember->mDoc + " */\n        " + Declaration( schema, function, true, false ) + ";\n" );
                }
            }

            for ( std::size_t index{}; index < entries.size(); ++index ) {
                out << ( index > 0 ? "\n" : "" ) << entries[index];
            }

            if ( type.mInheritable ) {
                out << "\n";
                WriteMessages( schema, type, out );
            }

            out << "    };\n\n";
        }

        out << "    inline auto Component::GetActor() const -> Actor {\n"
            << "        return Actor{ ActorRef{ .mWorld = mReference.mWorld, .mActor = mReference.mActor } };\n    }\n\n"
            << "    inline auto Component::GetTransform() const -> Transform {\n"
            << "        return Transform{ ActorRef{ .mWorld = mReference.mWorld, .mActor = mReference.mActor } };\n    }\n\n";

        out << "    inline Resource::Resource( std::uint64_t handle ) {\n"
            << "        if ( handle != 0 ) {\n"
            << "            mHandle = std::shared_ptr<const std::uint64_t>{ new std::uint64_t{ handle }, []( const std::uint64_t *held ) {\n"
            << "                gScriptApi->mGraphicsRelease( *held );\n                delete held;\n            } };\n"
            << "        }\n    }\n\n";

        for ( const auto *type: schema.GetInheritableTypes() ) {
            WriteAccess( schema, *type, out );
        }

        for ( const auto &function: schema.GetFunctions() ) {
            out << "    " << Declaration( schema, function, false, true ) << " {\n";
            WriteBody( schema, function, out );
            out << "    }\n\n";
        }

        out << "}// namespace mikoto::script\n\n#endif// MIKOTO_SCRIPT_API_G_HH\n";
    }

}// namespace mikoto::scriptgen
