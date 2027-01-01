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
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

#include <c4/yml/yml.hpp>

#include "../ScriptApiSchema.hh"

// What ryml.hpp does. Where that header is depends on who installed the library; this one is always in the same place.
namespace ryml {
    using namespace c4;
    using namespace c4::yml;
}// namespace ryml

namespace mikoto::scriptgen {

    // FNV-1a over the schema text: the ABI hash every language checks at startup, so a
    // script layer built against another schema is refused instead of calling the wrong slot.
    static constexpr std::uint64_t kHashOffset{ 0xcbf29ce484222325ull };
    static constexpr std::uint64_t kHashPrime{ 0x100000001b3ull };

    static auto Fail( const std::string &message ) -> void {
        throw std::runtime_error( "ScriptApi.yaml: " + message );
    }

    static auto HashText( const std::string &text ) -> std::uint64_t {
        auto hash{ kHashOffset };

        for ( const auto character: text ) {
            hash ^= static_cast<std::uint8_t>( character );
            hash *= kHashPrime;
        }

        return hash;
    }

    using Node = ryml::ConstNodeRef;

    static auto ToText( const ryml::csubstr text ) -> std::string {
        return { text.str, text.len };
    }

    // rapidyaml reports through functions that must not return.
    static auto MakeCallbacks() -> ryml::Callbacks {
        ryml::Callbacks callbacks{};

        callbacks.set_error_basic( []( const ryml::csubstr message, const ryml::ErrorDataBasic &, void * ) {
            Fail( ToText( message ) );
        } );
        callbacks.set_error_parse( []( const ryml::csubstr message, const ryml::ErrorDataParse &error, void * ) {
            Fail( "line " + std::to_string( error.ymlloc.line + 1 ) + ": " + ToText( message ) );
        } );
        callbacks.set_error_visit( []( const ryml::csubstr message, const ryml::ErrorDataVisit &, void * ) {
            Fail( ToText( message ) );
        } );

        return callbacks;
    }

    static auto HasKey( const Node &node, const char *key ) -> bool {
        return node.is_map() && node.has_child( ryml::to_csubstr( key ) );
    }

    static auto ReadText( const Node &node ) -> std::string {
        if ( !node.has_val() ) {
            Fail( "a list or a map where text was expected" );
        }

        return ToText( node.val() );
    }

    static auto ReadString( const Node &node, const char *key, bool required = true ) -> std::string {
        if ( !HasKey( node, key ) ) {
            if ( required ) {
                Fail( std::string{ "missing '" } + key + "'" );
            }

            return {};
        }

        return ReadText( node[ryml::to_csubstr( key )] );
    }

    static auto ReadFlag( const Node &node, const char *key ) -> bool {
        const auto text{ ReadString( node, key, false ) };

        if ( !text.empty() && text != "true" && text != "false" ) {
            Fail( std::string{ "'" } + key + "' is neither true nor false" );
        }

        return text == "true";
    }

    /** The entries of a list, of which there are none when the key is missing. */
    static auto ReadList( const Node &node, const char *key ) -> std::vector<Node> {
        std::vector<Node> entries{};

        if ( HasKey( node, key ) ) {
            for ( const auto &entry: node[ryml::to_csubstr( key )].children() ) {
                entries.push_back( entry );
            }
        }

        return entries;
    }

    static auto ReadKind( const std::string &kind ) -> TypeKind {
        if ( kind == "value" ) {
            return TypeKind::eValue;
        }

        if ( kind == "enum" ) {
            return TypeKind::eEnum;
        }

        if ( kind == "static" ) {
            return TypeKind::eStatic;
        }

        if ( kind == "object" ) {
            return TypeKind::eObject;
        }

        if ( kind == "resource" ) {
            return TypeKind::eResource;
        }

        Fail( "unknown kind '" + kind + "'" );
        return {};
    }

    static auto ReadParameters( const Node &node ) -> std::vector<Parameter> {
        std::vector<Parameter> parameters{};

        for ( const auto &entry: ReadList( node, "params" ) ) {
            Parameter parameter{ .mName = ReadString( entry, "name" ), .mType = ReadString( entry, "type" ) };

            if ( HasKey( entry, "default" ) ) {
                parameter.mDefault = ReadString( entry, "default" );
            }

            parameter.mOut = ReadFlag( entry, "out" );

            parameters.push_back( parameter );
        }

        return parameters;
    }

    static auto ReadMember( const Node &node ) -> Member {
        Member member{ .mDoc = ReadString( node, "doc" ) };

        if ( HasKey( node, "property" ) ) {
            member.mKind = MemberKind::eProperty;
            member.mName = ReadString( node, "property" );
            member.mType = ReadString( node, "type" );
            member.mReadOnly = ReadFlag( node, "readonly" );
        }
        else if ( HasKey( node, "method" ) ) {
            member.mKind = MemberKind::eMethod;
            member.mName = ReadString( node, "method" );
            member.mType = ReadString( node, "returns", false );

            // "Actor[]": a list of the element type.
            if ( member.mType.ends_with( "[]" ) ) {
                member.mType.resize( member.mType.size() - 2 );
                member.mList = true;
            }
            member.mParameters = ReadParameters( node );
        }
        else {
            Fail( "a member needs 'property' or 'method'" );
        }

        member.mStatic = ReadFlag( node, "static" );
        member.mInternal = ReadFlag( node, "internal" );
        return member;
    }

    static auto ReadMessage( const Node &node ) -> Message {
        return { .mName = ReadString( node, "message" ), .mParameters = ReadParameters( node ), .mDoc = ReadString( node, "doc" ) };
    }

    auto Function::HasSelf() const -> bool {
        return ( mOwner->mKind == TypeKind::eObject || mOwner->mKind == TypeKind::eResource ) && !mMember->mStatic;
    }

    auto Function::GetParameters() const -> std::vector<Parameter> {
        if ( mMember->mKind == MemberKind::eProperty ) {
            return mSetter ? std::vector<Parameter>{ { .mName = "value", .mType = mMember->mType } } : std::vector<Parameter>{};
        }

        return mMember->mParameters;
    }

    auto Function::GetResult() const -> std::string {
        if ( mMember->mKind == MemberKind::eProperty ) {
            return mSetter ? std::string{} : mMember->mType;
        }

        return mMember->mType;
    }

    auto Schema::Load( const std::filesystem::path &path ) -> Schema {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            throw std::runtime_error( "cannot open " + path.string() );
        }

        std::stringstream text{};
        text << file.rdbuf();

        Schema schema{};
        schema.mHash = HashText( text.str() );

        static constexpr std::pair<const char *, Primitive> kPrimitives[]{
            { "bool", Primitive::eBool },
            { "i32", Primitive::eI32 },
            { "u32", Primitive::eU32 },
            { "f32", Primitive::eF32 },
            { "f64", Primitive::eF64 },
            { "u64", Primitive::eU64 },
            { "bytes", Primitive::eBytes },
            { "string", Primitive::eString },
        };

        for ( const auto &[name, primitive]: kPrimitives ) {
            schema.mPrimitives.push_back( { .mName = name, .mKind = TypeKind::ePrimitive, .mPrimitive = primitive } );
        }

        const auto callbacks{ MakeCallbacks() };
        ryml::Tree tree{ callbacks };
        ryml::EventHandlerTree handler{ callbacks };
        ryml::Parser parser{ &handler };
        const auto document{ text.str() };
        ryml::parse_in_arena( &parser, ryml::csubstr{ document.data(), document.size() }, &tree );

        for ( const auto &node: ReadList( tree.crootref(), "types" ) ) {
            Type type{ .mName = ReadString( node, "name" ), .mKind = ReadKind( ReadString( node, "kind" ) ), .mDoc = ReadString( node, "doc" ) };
            type.mComponent = ReadFlag( node, "component" );
            type.mInstanced = ReadFlag( node, "instanced" );
            type.mInheritable = ReadFlag( node, "inheritable" );
            type.mInternal = ReadFlag( node, "internal" );
            type.mGenerated = ReadString( node, "generated", false );

            for ( const auto &field: ReadList( node, "fields" ) ) {
                type.mFields.push_back( { .mName = ReadString( field, "name" ), .mType = ReadString( field, "type" ) } );
            }

            for ( const auto &value: ReadList( node, "values" ) ) {
                type.mValues.push_back( ReadText( value ) );
            }

            for ( const auto &member: ReadList( node, "members" ) ) {
                type.mMembers.push_back( ReadMember( member ) );
            }

            for ( const auto &message: ReadList( node, "messages" ) ) {
                type.mMessages.push_back( ReadMessage( message ) );
            }

            schema.mTypes.push_back( std::move( type ) );
        }

        // A generated enum lists the component types, in their order, so every language numbers
        // them the same way.
        for ( auto &type: schema.mTypes ) {
            if ( type.mGenerated == "components" ) {
                for ( const auto *component: schema.GetComponentTypes() ) {
                    type.mValues.push_back( component->mName );
                }
            }
            else if ( !type.mGenerated.empty() ) {
                Fail( type.mName + ": unknown generated list '" + type.mGenerated + "'" );
            }
        }

        schema.Check();
        schema.BuildFunctions();
        return schema;
    }

    auto Schema::Find( const std::string &name ) const -> const Type & {
        for ( const auto *list: { &mPrimitives, &mTypes } ) {
            const auto found{ std::ranges::find( *list, name, &Type::mName ) };

            if ( found != list->end() ) {
                return *found;
            }
        }

        throw std::runtime_error( "ScriptApi.yaml: unknown type '" + name + "'" );
    }

    auto Schema::GetComponentTypes() const -> std::vector<const Type *> {
        std::vector<const Type *> types{};

        for ( const auto &type: mTypes ) {
            if ( type.mComponent && !type.mInstanced && !type.mInheritable ) {
                types.push_back( &type );
            }
        }

        return types;
    }

    auto Schema::FindComponentEnum() const -> const Type * {
        const auto found{ std::ranges::find( mTypes, std::string{ "components" }, &Type::mGenerated ) };
        return found != mTypes.end() ? &*found : nullptr;
    }

    auto IsArithmetic( const Type &type ) -> bool {
        return std::ranges::all_of( type.mFields, []( const Field &field ) { return field.mType == "f32"; } );
    }

    auto Schema::GetInheritableTypes() const -> std::vector<const Type *> {
        std::vector<const Type *> types{};

        for ( const auto &type: mTypes ) {
            if ( type.mInheritable ) {
                types.push_back( &type );
            }
        }

        return types;
    }

    // An instanced object names one of several on its actor; only the script runtimes make
    // those references, so no member may take or return one.
    auto Schema::CheckReference( const std::string &owner, const std::string &typeName ) const -> void {
        if ( Find( typeName ).mInstanced ) {
            Fail( owner + ": '" + typeName + "' is instanced and cannot cross the API as a value" );
        }
    }

    // Every type a member names must exist; values hold only f32 fields ( their layout is the
    // same in every language ); objects and statics only carry members. Inheritable types are
    // instanced components, and only they carry messages, each with at most one object.
    auto Schema::Check() -> void {
        std::unordered_set<std::string> names{};

        for ( const auto &type: mTypes ) {
            if ( !names.insert( type.mName ).second ) {
                Fail( "type '" + type.mName + "' is declared twice" );
            }

            if ( ( type.mInstanced || type.mInheritable ) && type.mKind != TypeKind::eObject ) {
                Fail( type.mName + ": only object types can be instanced or inheritable" );
            }

            if ( type.mInheritable && !( type.mInstanced && type.mComponent ) ) {
                Fail( type.mName + ": an inheritable type is an instanced component" );
            }

            if ( !type.mMessages.empty() && !type.mInheritable ) {
                Fail( type.mName + ": only inheritable types receive messages" );
            }

            for ( const auto &message: type.mMessages ) {
                if ( message.mParameters.size() > 1 ) {
                    Fail( type.mName + "." + message.mName + ": a message takes at most one parameter" );
                }

                for ( const auto &parameter: message.mParameters ) {
                    const auto &parameterType{ Find( parameter.mType ) };
                    const auto allowed{ parameterType.mKind == TypeKind::eObject || parameterType.mKind == TypeKind::eValue || parameterType.mPrimitive == Primitive::eBool ||
                                        parameterType.mPrimitive == Primitive::eI32 || parameterType.mPrimitive == Primitive::eF32 || parameterType.mPrimitive == Primitive::eString };

                    if ( !allowed ) {
                        Fail( type.mName + "." + message.mName + ": message parameters are objects, value types, bool, i32, f32 or string" );
                    }

                    CheckReference( type.mName + "." + message.mName, parameter.mType );
                }
            }

            for ( const auto &field: type.mFields ) {
                // Fields are numbers, enums, other value types, or objects ( an ActorRef in the struct ).
                const auto &fieldType{ Find( field.mType ) };
                const auto allowed{ field.mType == "f32" || field.mType == "i32" || fieldType.mKind == TypeKind::eEnum || fieldType.mKind == TypeKind::eValue || fieldType.mKind == TypeKind::eObject };

                if ( !allowed || field.mType == type.mName ) {
                    Fail( type.mName + "." + field.mName + ": value fields are f32, i32, enums, value types or objects" );
                }

                CheckReference( type.mName + "." + field.mName, field.mType );
            }

            for ( const auto &member: type.mMembers ) {
                if ( !member.mType.empty() ) {
                    CheckReference( type.mName + "." + member.mName, member.mType );
                }

                for ( const auto &parameter: member.mParameters ) {
                    CheckReference( type.mName + "." + member.mName, parameter.mType );

                    if ( parameter.mOut && ( Find( parameter.mType ).mKind != TypeKind::eValue || parameter.mDefault ) ) {
                        Fail( type.mName + "." + member.mName + ": out parameters are value types without defaults" );
                    }
                }

                if ( member.mList && Find( member.mType ).mKind != TypeKind::eObject && Find( member.mType ).mKind != TypeKind::eValue ) {
                    Fail( type.mName + "." + member.mName + ": lists hold object or value types" );
                }

                if ( member.mStatic && type.mKind != TypeKind::eObject && type.mKind != TypeKind::eResource ) {
                    Fail( type.mName + "." + member.mName + ": static only applies to object and resource types" );
                }
            }
        }
    }

    auto Schema::BuildFunctions() -> void {
        std::unordered_set<std::string> names{};

        const auto add{ [&]( const Type &type, const Member &member, const std::string &name, bool setter ) {
            if ( !names.insert( name ).second ) {
                Fail( "two members produce the entry point '" + name + "'" );
            }

            mFunctions.push_back( { .mOwner = &type, .mMember = &member, .mName = name, .mSetter = setter } );
        } };

        for ( const auto &type: mTypes ) {
            for ( const auto &member: type.mMembers ) {
                if ( member.mKind == MemberKind::eMethod ) {
                    add( type, member, type.mName + member.mName, false );
                    continue;
                }

                add( type, member, type.mName + "Get" + member.mName, false );

                if ( !member.mReadOnly ) {
                    add( type, member, type.mName + "Set" + member.mName, true );
                }
            }
        }
    }

    auto SplitDefault( const std::string &value ) -> std::vector<std::string> {
        std::vector<std::string> parts{};
        std::stringstream stream{ value };

        for ( std::string part{}; std::getline( stream, part, ',' ); ) {
            const auto first{ part.find_first_not_of( ' ' ) };
            const auto last{ part.find_last_not_of( ' ' ) };
            parts.push_back( first == std::string::npos ? std::string{} : part.substr( first, last - first + 1 ) );
        }

        return parts;
    }

}// namespace mikoto::scriptgen
