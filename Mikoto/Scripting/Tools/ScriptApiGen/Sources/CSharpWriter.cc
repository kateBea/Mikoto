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

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    // Strings come back through a stack buffer of this size first, and a heap buffer of the
    // reported length when they do not fit.
    static constexpr std::size_t kStringStackBytes{ 256 };

    // Lists come back through a stack buffer of this many references first.
    static constexpr std::size_t kListStackCount{ 64 };

    static auto Indent( std::size_t level ) -> std::string {
        return std::string( level * 4, ' ' );
    }

    static auto Join( const std::vector<std::string> &parts ) -> std::string {
        std::string joined{};

        for ( std::size_t index{}; index < parts.size(); ++index ) {
            joined += ( index > 0 ? ", " : "" ) + parts[index];
        }

        return joined;
    }

    /** The type a script sees: objects are nullable references. */
    static auto PublicType( const Schema &schema, const std::string &name ) -> std::string {
        if ( name.empty() ) {
            return "void";
        }

        const auto &type{ schema.Find( name ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eBool: return "bool";
                    case Primitive::eI32: return "int";
                    case Primitive::eU32: return "uint";
                    case Primitive::eF32: return "float";
                    case Primitive::eF64: return "double";
                    case Primitive::eU64: return "ulong";
                    case Primitive::eBytes: return "ReadOnlySpan<byte>";
                    case Primitive::eString: return "string";
                    default: return {};
                }
            case TypeKind::eObject:
            case TypeKind::eResource: return name + "?";
            default: return name;
        }
    }

    /** The type in the function-pointer signature. */
    static auto AbiType( const Schema &schema, const std::string &name ) -> std::string {
        const auto &type{ schema.Find( name ) };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eBool: return "byte";
                    case Primitive::eString: return "byte*";
                    case Primitive::eBytes: return "byte*, uint";
                    default: return PublicType( schema, name );
                }
            case TypeKind::eValue: return name + "*";
            case TypeKind::eEnum: return "uint";
            case TypeKind::eObject: return "ActorRef*";
            case TypeKind::eResource: return "ulong";
            default: return {};
        }
    }

    static auto IsList( const Function &function ) -> bool {
        return function.mMember->mKind == MemberKind::eMethod && function.mMember->mList;
    }

    static auto FunctionPointer( const Schema &schema, const Function &function ) -> std::string {
        std::vector<std::string> types{};

        if ( function.HasSelf() ) {
            types.push_back( function.mOwner->mKind == TypeKind::eResource ? "ulong" : "ActorRef*" );
        }

        for ( const auto &parameter: function.GetParameters() ) {
            types.push_back( AbiType( schema, parameter.mType ) );
        }

        if ( const auto result{ function.GetResult() }; !result.empty() ) {
            const auto &type{ schema.Find( result ) };

            if ( IsList( function ) ) {
                types.insert( types.end(), { ( type.mKind == TypeKind::eValue ? PublicType( schema, result ) : std::string{ "ActorRef" } ) + "*", "uint", "uint*" } );
            }
            else if ( type.mPrimitive == Primitive::eString || type.mPrimitive == Primitive::eBytes ) {
                types.insert( types.end(), { "byte*", "uint", "uint*" } );
            }
            else if ( type.mKind == TypeKind::eEnum ) {
                types.push_back( "uint*" );
            }
            else if ( type.mKind == TypeKind::eObject ) {
                types.push_back( "ActorRef*" );
            }
            else if ( type.mKind == TypeKind::eResource ) {
                types.push_back( "ulong*" );
            }
            else {
                types.push_back( ( type.mPrimitive == Primitive::eBool ? std::string{ "byte" } : PublicType( schema, result ) ) + "*" );
            }
        }

        types.push_back( "int" );
        return "delegate* unmanaged[Cdecl]<" + Join( types ) + ">";
    }

    /** A method's return type: lists are arrays. */
    static auto ReturnType( const Schema &schema, const Member &member ) -> std::string {
        // A resource is made or refused with an exception, so it is never null.
        const bool isResource{ !member.mType.empty() && schema.Find( member.mType ).mKind == TypeKind::eResource };

        return member.mList ? member.mType + "[]" : member.mType == "bytes" ? "byte[]" : isResource ? member.mType : PublicType( schema, member.mType );
    }

    /** A default from ScriptApi.yaml as a C# expression. */
    static auto DefaultExpression( const Schema &schema, const Parameter &parameter ) -> std::string {
        const auto &type{ schema.Find( parameter.mType ) };
        const auto &value{ *parameter.mDefault };

        switch ( type.mKind ) {
            case TypeKind::ePrimitive:
                switch ( type.mPrimitive ) {
                    case Primitive::eF32: return value + "f";
                    case Primitive::eString: return "\"" + value + "\"";
                    default: return value;
                }
            case TypeKind::eEnum: return type.mName + "." + value;
            case TypeKind::eValue: {
                std::vector<std::string> components{};

                for ( const auto &component: SplitDefault( value ) ) {
                    components.push_back( component + "f" );
                }

                return "new " + type.mName + "(" + Join( components ) + ")";
            }
            case TypeKind::eObject:
            case TypeKind::eResource: return "null";
            default: return value;
        }
    }

    /** Writes the body that calls @p function's entry point and returns its result. */
    static auto WriteCall( const Schema &schema, const Function &function, std::ostream &out, std::size_t level ) -> void {
        const auto description{ function.mOwner->mName + "." + function.mMember->mName };
        std::vector<std::string> arguments{};
        std::vector<std::string> fixedStrings{};
        std::vector<std::string> fixedBytes{};
        std::vector<std::string> epilogue{};

        if ( function.HasSelf() ) {
            if ( function.mOwner->mKind == TypeKind::eResource ) {
                arguments.push_back( "Handle" );
            }
            else {
                out << Indent( level ) << "var self = Reference;\n";
                arguments.push_back( "&self" );
            }
        }

        for ( const auto &parameter: function.GetParameters() ) {
            const auto &type{ schema.Find( parameter.mType ) };
            const auto &name{ parameter.mName };

            switch ( type.mKind ) {
                case TypeKind::ePrimitive:
                    if ( type.mPrimitive == Primitive::eBool ) {
                        arguments.push_back( "(byte)(" + name + " ? 1 : 0)" );
                    }
                    else if ( type.mPrimitive == Primitive::eString ) {
                        fixedStrings.push_back( name );
                        arguments.push_back( name + "Utf8" );
                    }
                    else if ( type.mPrimitive == Primitive::eBytes ) {
                        fixedBytes.push_back( name );
                        arguments.push_back( name + "Pointer, (uint)" + name + ".Length" );
                    }
                    else {
                        arguments.push_back( name );
                    }

                    break;
                case TypeKind::eValue:
                    // An out parameter is filled through a local: an out argument has no fixed address.
                    if ( parameter.mOut ) {
                        out << Indent( level ) << type.mName << " " << name << "Value;\n";
                        epilogue.push_back( name + " = " + name + "Value;" );
                        arguments.push_back( "&" + name + "Value" );
                    }
                    else {
                        arguments.push_back( "&" + name );
                    }

                    break;
                case TypeKind::eEnum: arguments.push_back( "(uint)" + name ); break;
                case TypeKind::eObject:
                    out << Indent( level ) << "var " << name << "Reference = " << name << "?.Reference ?? default;\n";
                    arguments.push_back( "&" + name + "Reference" );
                    break;
                case TypeKind::eResource: arguments.push_back( name + "?.Handle ?? 0" ); break;
                default: break;
            }
        }

        for ( const auto &name: fixedStrings ) {
            out << Indent( level ) << "fixed (byte* " << name << "Utf8 = ScriptApi.Utf8(" << name << "))\n";
        }

        for ( const auto &name: fixedBytes ) {
            out << Indent( level ) << "fixed (byte* " << name << "Pointer = " << name << ")\n";
        }

        const bool isFixed{ !fixedStrings.empty() || !fixedBytes.empty() };

        if ( isFixed ) {
            out << Indent( level ) << "{\n";
            ++level;
        }

        const auto result{ function.GetResult() };
        const auto call{ [&]( const std::vector<std::string> &extra ) {
            auto all{ arguments };
            all.insert( all.end(), extra.begin(), extra.end() );
            return "ScriptApi.Check(ScriptApi.Table->" + function.mName + "(" + Join( all ) + "), \"" + description + "\");";
        } };

        const auto finish{ [&] {
            for ( const auto &statement: epilogue ) {
                out << Indent( level ) << statement << "\n";
            }
        } };

        if ( result.empty() ) {
            out << Indent( level ) << call( {} ) << "\n";
            finish();
        }
        else if ( IsList( function ) ) {
            // A stack buffer first; a list longer than it is read again into one that fits.
            const bool isValue{ schema.Find( result ).mKind == TypeKind::eValue };
            const auto element{ isValue ? PublicType( schema, result ) : std::string{ "ActorRef" } };
            out << Indent( level ) << std::format( "const uint capacity = {};\n", kListStackCount )
                << Indent( level ) << element << "* buffer = stackalloc " << element << "[(int)capacity];\n"
                << Indent( level ) << "uint count;\n"
                << Indent( level ) << call( { "buffer", "capacity", "&count" } ) << "\n"
                << Indent( level ) << "var references = new " << element << "[count];\n\n"
                << Indent( level ) << "if (count <= capacity)\n" << Indent( level ) << "{\n"
                << Indent( level + 1 ) << "new Span<" << element << ">(buffer, (int)count).CopyTo(references);\n" << Indent( level ) << "}\n"
                << Indent( level ) << "else\n" << Indent( level ) << "{\n"
                << Indent( level + 1 ) << "fixed (" << element << "* heap = references)\n" << Indent( level + 1 ) << "{\n"
                << Indent( level + 2 ) << call( { "heap", "count", "&count" } ) << "\n" << Indent( level + 1 ) << "}\n" << Indent( level ) << "}\n\n";
            finish();
            out << Indent( level ) << ( isValue ? "return references;\n" : "return Array.ConvertAll(references, reference => " + result + ".Wrap(reference)!);\n" );
        }
        else {
            const auto &type{ schema.Find( result ) };

            if ( type.mPrimitive == Primitive::eString ) {
                out << Indent( level ) << std::format( "const uint capacity = {};\n", kStringStackBytes )
                    << Indent( level ) << "byte* buffer = stackalloc byte[(int)capacity];\n"
                    << Indent( level ) << "uint length;\n"
                    << Indent( level ) << call( { "buffer", "capacity", "&length" } ) << "\n\n"
                    << Indent( level ) << "if (length < capacity)\n" << Indent( level ) << "{\n"
                    << Indent( level + 1 ) << "return Encoding.UTF8.GetString(buffer, (int)length);\n" << Indent( level ) << "}\n\n"
                    << Indent( level ) << "var heap = new byte[length + 1];\n\n"
                    << Indent( level ) << "fixed (byte* heapBuffer = heap)\n" << Indent( level ) << "{\n"
                    << Indent( level + 1 ) << call( { "heapBuffer", "(uint)heap.Length", "&length" } ) << "\n"
                    << Indent( level + 1 ) << "return Encoding.UTF8.GetString(heapBuffer, (int)length);\n" << Indent( level ) << "}\n";
            }
            else if ( type.mPrimitive == Primitive::eBytes ) {
                out << Indent( level ) << "uint length;\n"
                    << Indent( level ) << call( { "null", "0", "&length" } ) << "\n"
                    << Indent( level ) << "var bytes = new byte[length];\n\n"
                    << Indent( level ) << "fixed (byte* buffer = bytes)\n" << Indent( level ) << "{\n"
                    << Indent( level + 1 ) << call( { "buffer", "length", "&length" } ) << "\n" << Indent( level ) << "}\n\n"
                    << Indent( level ) << "return bytes;\n";
            }
            else {
                std::string local{};
                std::string returned{ "result" };

                switch ( type.mKind ) {
                    case TypeKind::ePrimitive:
                        local = type.mPrimitive == Primitive::eBool ? "byte" : PublicType( schema, result );
                        returned = type.mPrimitive == Primitive::eBool ? "result != 0" : "result";
                        break;
                    case TypeKind::eEnum:
                        local = "uint";
                        returned = "(" + result + ")result";
                        break;
                    case TypeKind::eObject:
                        local = "ActorRef";
                        returned = result + ".Wrap(result)";
                        break;
                    case TypeKind::eResource:
                        local = "ulong";
                        returned = "new " + result + "(result)";
                        break;
                    default: local = result; break;
                }

                out << Indent( level ) << local << " result;\n"
                    << Indent( level ) << call( { "&result" } ) << "\n";
                finish();
                out << Indent( level ) << "return " << returned << ";\n";
            }
        }

        if ( isFixed ) {
            --level;
            out << Indent( level ) << "}\n";
        }
    }

    static auto WriteSummary( const std::string &doc, std::ostream &out, std::size_t level ) -> void {
        out << Indent( level ) << "/// <summary>" << doc << "</summary>\n";
    }

    static auto WriteMembers( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        const auto staticType{ type.mKind == TypeKind::eStatic };

        for ( const auto &member: type.mMembers ) {
            const std::string access{ member.mInternal ? "internal " : "public " };
            const auto modifiers{ access + ( staticType || member.mStatic ? "static " : "" ) + "unsafe " };
            const auto find{ [&]( bool setter ) -> const Function * {
                for ( const auto &function: schema.GetFunctions() ) {
                    if ( function.mMember == &member && function.mSetter == setter ) {
                        return &function;
                    }
                }

                return nullptr;
            } };

            out << "\n";
            WriteSummary( member.mDoc, out, 1 );

            if ( member.mKind == MemberKind::eProperty ) {
                out << Indent( 1 ) << modifiers << PublicType( schema, member.mType ) << " " << member.mName << "\n" << Indent( 1 ) << "{\n"
                    << Indent( 2 ) << "get\n" << Indent( 2 ) << "{\n";
                WriteCall( schema, *find( false ), out, 3 );
                out << Indent( 2 ) << "}\n";

                if ( !member.mReadOnly ) {
                    out << Indent( 2 ) << "set\n" << Indent( 2 ) << "{\n";
                    WriteCall( schema, *find( true ), out, 3 );
                    out << Indent( 2 ) << "}\n";
                }

                out << Indent( 1 ) << "}\n";
                continue;
            }

            const auto &function{ *find( false ) };
            const auto &parameters{ member.mParameters };
            const auto declared{ [&]( std::size_t count ) {
                std::vector<std::string> list{};

                for ( std::size_t index{}; index < count; ++index ) {
                    list.push_back( ( parameters[index].mOut ? "out " : "" ) + PublicType( schema, parameters[index].mType ) + " " + parameters[index].mName );
                }

                return Join( list );
            } };

            out << Indent( 1 ) << modifiers << ReturnType( schema, member ) << " " << member.mName << "(" << declared( parameters.size() ) << ")\n"
                << Indent( 1 ) << "{\n";
            WriteCall( schema, function, out, 2 );
            out << Indent( 1 ) << "}\n";

            // Trailing defaults become overloads: struct defaults cannot be C# optional parameters.
            for ( const auto count: GetOverloadCounts( parameters ) ) {
                if ( count == parameters.size() ) {
                    continue;
                }

                std::vector<std::string> forwarded{};

                for ( std::size_t index{}; index < parameters.size(); ++index ) {
                    forwarded.push_back( index < count ? ( parameters[index].mOut ? "out " : "" ) + parameters[index].mName : DefaultExpression( schema, parameters[index] ) );
                }

                out << "\n";
                WriteSummary( member.mDoc, out, 1 );
                out << Indent( 1 ) << access << ( staticType || member.mStatic ? "static " : "" ) << ReturnType( schema, member ) << " "
                    << member.mName << "(" << declared( count ) << ") => " << member.mName << "(" << Join( forwarded ) << ");\n";
            }
        }
    }

    /** A message parameter's type: never null, so without the public type's question mark. */
    static auto MessageType( const Schema &schema, const Message &message ) -> std::string {
        const auto &type{ message.mParameters.front().mType };
        return schema.Find( type ).mKind == TypeKind::ePrimitive ? PublicType( schema, type ) : type;
    }

    // C# finds messages by name, as Unity does: a script declares only the methods it needs, at
    // any access level. The names are in the ABI's order, so an index here is the engine's.
    static auto WriteMessages( const Schema &schema, const Type &type, std::ostream &out ) -> void {
        out << "/// <summary>The messages the engine sends a " << type.mName << ", by ABI index.</summary>\n/// <remarks>\n";

        for ( const auto &message: type.mMessages ) {
            out << "/// " << message.mName << ( message.mParameters.empty() ? "()" : "(" + MessageType( schema, message ) + " " + message.mParameters.front().mName + ")" )
                << ": " << message.mDoc << "<br/>\n";
        }

        out << "/// </remarks>\ninternal static class " << type.mName << "Messages\n{\n"
            << Indent( 1 ) << "internal static readonly string[] Names =\n" << Indent( 1 ) << "{\n";

        for ( const auto &message: type.mMessages ) {
            out << Indent( 2 ) << "\"" << message.mName << "\",\n";
        }

        out << Indent( 1 ) << "};\n\n" << Indent( 1 ) << "/// <summary>The parameter type of each message, or null for none.</summary>\n"
            << Indent( 1 ) << "internal static readonly System.Type?[] Parameters =\n" << Indent( 1 ) << "{\n";

        for ( const auto &message: type.mMessages ) {
            out << Indent( 2 ) << ( message.mParameters.empty() ? std::string{ "null" } : "typeof(" + MessageType( schema, message ) + ")" ) << ",\n";
        }

        out << Indent( 1 ) << "};\n}\n";
    }

    auto WriteCSharp( const Schema &schema, std::ostream &out ) -> void {
        out << "// <auto-generated/>\n// " << kGeneratedNotice << "\n\n#nullable enable\n\n"
            << "using System.Runtime.InteropServices;\nusing System.Text;\n\nnamespace Mikoto;\n";

        for ( const auto &type: schema.GetTypes() ) {
            out << "\n";
            WriteSummary( type.mDoc, out, 0 );

            switch ( type.mKind ) {
                case TypeKind::eValue:
                    out << "[StructLayout(LayoutKind.Sequential)]\npublic partial struct " << type.mName << "\n{\n";

                    // Object fields hold the reference, in the ABI's layout, behind a typed property.
                    for ( const auto &field: type.mFields ) {
                        const auto &fieldType{ schema.Find( field.mType ) };

                        if ( fieldType.mKind == TypeKind::eObject ) {
                            out << Indent( 1 ) << "public ActorRef " << field.mName << "Reference;\n"
                                << Indent( 1 ) << "public readonly " << field.mType << "? " << field.mName << " => Mikoto." << field.mType << ".Wrap(" << field.mName << "Reference);\n";
                        }
                        else {
                            const auto declared{ field.mType == "f32" ? std::string{ "float" } : field.mType == "i32" ? std::string{ "int" } : field.mType };
                            out << Indent( 1 ) << "public " << declared << " " << field.mName << ";\n";
                        }
                    }

                    out << "}\n";
                    break;
                case TypeKind::eEnum:
                    out << "public enum " << type.mName << " : uint\n{\n";

                    for ( const auto &value: type.mValues ) {
                        out << Indent( 1 ) << value << ",\n";
                    }

                    out << "}\n";
                    break;
                case TypeKind::eStatic:
                    out << "public static partial class " << type.mName << "\n{";
                    WriteMembers( schema, type, out );
                    out << "}\n";
                    break;
                case TypeKind::eObject:
                    if ( type.mInheritable ) {
                        // Scripts derive from it; the runtime creates the instance and binds its
                        // reference before Awake.
                        out << "public abstract partial class " << type.mName << " : Component\n{\n"
                            << Indent( 1 ) << "protected " << type.mName << "() : base(default)\n" << Indent( 1 ) << "{\n" << Indent( 1 ) << "}\n";
                        WriteMembers( schema, type, out );
                        out << "}\n\n";
                        WriteMessages( schema, type, out );
                        break;
                    }

                    out << "public sealed partial class " << type.mName << " : " << ( type.mComponent ? "Component" : "Object" ) << "\n{\n"
                        << Indent( 1 ) << "internal " << type.mName << "(ActorRef reference) : base(reference)\n" << Indent( 1 ) << "{\n" << Indent( 1 ) << "}\n\n"
                        << Indent( 1 ) << "internal static " << type.mName << "? Wrap(ActorRef reference) => reference.IsNull ? null : new " << type.mName << "(reference);\n";
                    WriteMembers( schema, type, out );
                    out << "}\n";
                    break;
                case TypeKind::eResource:
                    out << ( type.mInternal ? "internal" : "public" ) << " sealed partial class " << type.mName << " : GraphicsResource\n{\n"
                        << Indent( 1 ) << "internal " << type.mName << "(ulong handle) : base(handle)\n" << Indent( 1 ) << "{\n" << Indent( 1 ) << "}\n";
                    WriteMembers( schema, type, out );
                    out << "}\n";
                    break;
                default: break;
            }
        }

        // GetComponent<T>: each engine component type, its ComponentType value and its wrapper.
        if ( const auto *components{ schema.FindComponentEnum() } ) {
            out << "\n/// <summary>The engine's component types, for GetComponent ( behaviours are found by BehaviourHost ).</summary>\n"
                << "internal static class ComponentTypes\n{\n"
                << Indent( 1 ) << "internal static bool TryGet(System.Type type, out " << components->mName << " kind, out Func<ActorRef, Component> wrap)\n"
                << Indent( 1 ) << "{\n";

            for ( const auto *component: schema.GetComponentTypes() ) {
                out << Indent( 2 ) << "if (type == typeof(" << component->mName << "))\n" << Indent( 2 ) << "{\n"
                    << Indent( 3 ) << "kind = " << components->mName << "." << component->mName << ";\n"
                    << Indent( 3 ) << "wrap = reference => new " << component->mName << "(reference);\n"
                    << Indent( 3 ) << "return true;\n" << Indent( 2 ) << "}\n\n";
            }

            out << Indent( 2 ) << "kind = default;\n" << Indent( 2 ) << "wrap = null!;\n" << Indent( 2 ) << "return false;\n"
                << Indent( 1 ) << "}\n}\n";
        }

        out << "\n/// <summary>The engine's entry points ( MikotoScriptAbi.g.hh's ScriptApi ), in its order.</summary>\n"
            << "[StructLayout(LayoutKind.Sequential)]\ninternal unsafe struct ScriptApiTable\n{\n"
            << std::format( "    internal const ulong ExpectedHash = 0x{:016x}UL;\n\n", schema.GetHash() )
            << "    public uint Size;\n    public ulong Hash;\n";

        for ( const auto &function: schema.GetFunctions() ) {
            out << "    public " << FunctionPointer( schema, function ) << " " << function.mName << ";\n";
        }

        out << "}\n";
    }

}// namespace mikoto::scriptgen
