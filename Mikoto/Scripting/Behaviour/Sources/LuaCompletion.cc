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
#include <iterator>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>

#include <fmt/format.h>

#include <Luau/Ast.h>
#include <Luau/Autocomplete.h>
#include <Luau/BuiltinDefinitions.h>
#include <Luau/Frontend.h>
#include <Luau/Parser.h>

#include <MikotoScriptAbi.g.hh>

#include <Core/Profiler.hh>

#include <Memory/Allocator.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Behaviour/LuaAnalysis.hh>
#include <Scripting/Behaviour/LuaCompletion.hh>

namespace mikoto::scripting {
    using namespace mikoto::core;

    // How long a look at a script may take, in seconds: it happens between two frames.
    static constexpr double kTimeLimit{ 0.2 };

    // The type of a value nothing is known about.
    static constexpr const char *kUnknownType{ "any" };

    // That of a behaviour's own functions.
    static constexpr const char *kMethodType{ "( self: any, ...any ) -> ...any" };

    // The types of a table's members, by their names.
    using MemberTypes = std::map<std::string, std::string>;

    // A change of a line that keeps the lines after it where they are.
    struct LineEdit {
        Luau::Position mPlace{ 0, 0 };
        u32 mRemoved{};
        std::string mInserted{};
    };

    /**
     * Learns what a behaviour's `self` holds, and writes it into the script for the analysis, which
     * would know nothing about it: `function Demon:Start()` becomes `function Demon.Start(self: ...)`.
     * Likewise the value of `GetComponent( "Light" )` becomes a Light.
     */
    class BehaviourReader final : public Luau::AstVisitor {
    public:
        explicit BehaviourReader( const Luau::GlobalTypes &globals )
            : mGlobals{ globals } {
        }

        auto visit( Luau::AstStatLocal *node ) -> bool override {
            for ( usize index{}; index < node->values.size; ++index ) {
                ReadValue( node->values.data[index] );

                if ( index < node->vars.size ) {
                    ReadProperties( node->values.data[index] );
                }
            }

            return true;
        }

        auto visit( Luau::AstStatAssign *node ) -> bool override {
            for ( usize index{}; index < node->values.size; ++index ) {
                const auto *value{ node->values.data[index] };
                ReadValue( value );

                if ( const auto *member{ index < node->vars.size ? node->vars.data[index]->as<Luau::AstExprIndexName>() : nullptr } ) {
                    if ( const auto *table{ member->expr->as<Luau::AstExprLocal>() }; table && std::string_view{ table->local->name.value } == "self" ) {
                        AddMember( member->index.value, GetTypeName( value ) );
                    }
                }
            }

            return true;
        }

        auto visit( Luau::AstStatFunction *node ) -> bool override {
            const auto *name{ node->name->as<Luau::AstExprIndexName>() };

            if ( name && name->op == ':' && node->func->argLocation ) {
                mMethods.push_back( { .mColon = name->opPosition, .mParameters = node->func->argLocation->begin, .mHasParameters = node->func->args.size > 0 || node->func->vararg } );
                AddMember( name->index.value, kMethodType );
            }

            return true;
        }

        MKT_NODISCARD auto GetEdits() const -> std::vector<LineEdit> {
            auto edits{ mEdits };
            std::string type{ "Behaviour" };

            if ( !mMembers.empty() ) {
                type += " & {";

                for ( const auto &[name, member]: mMembers ) {
                    type += fmt::format( "{}: {}, ", name, member );
                }

                type += "}";
            }

            for ( const auto &method: mMethods ) {
                edits.push_back( { .mPlace = method.mColon, .mRemoved = 1, .mInserted = "." } );
                edits.push_back( {
                    .mPlace = { method.mParameters.line, method.mParameters.column + 1 },
                    .mInserted = fmt::format( "self: {}{}", type, method.mHasParameters ? ", " : "" ),
                } );
            }

            return edits;
        }

    private:
        struct Method {
            Luau::Position mColon{ 0, 0 };
            Luau::Position mParameters{ 0, 0 }; /**< Where the parenthesis opens. */
            bool mHasParameters{};
        };

        MKT_NODISCARD auto IsType( const std::string &name ) const -> bool {
            return mGlobals.globalScope->exportedTypeBindings.contains( name );
        }

        // The name in `GetComponent( "Light" )`, when it is one of the engine's.
        MKT_NODISCARD auto GetComponentName( const Luau::AstExpr *value ) const -> std::string {
            const auto *call{ value->as<Luau::AstExprCall>() };
            const auto *function{ call ? call->func->as<Luau::AstExprIndexName>() : nullptr };

            if ( !function || call->args.size != 1 ) {
                return {};
            }

            const std::string_view name{ function->index.value };
            const auto *component{ call->args.data[0]->as<Luau::AstExprConstantString>() };

            if ( !component || !( name.starts_with( "GetComponent" ) || name == "AddComponent" ) || name.starts_with( "GetComponents" ) ) {
                return {};
            }

            const std::string type{ component->value.data, component->value.size };
            return IsType( type ) ? type : std::string{};
        }

        MKT_NODISCARD auto GetTypeName( const Luau::AstExpr *value ) const -> std::string {
            if ( value->is<Luau::AstExprConstantNumber>() ) {
                return "number";
            }

            if ( value->is<Luau::AstExprConstantBool>() ) {
                return "boolean";
            }

            if ( value->is<Luau::AstExprConstantString>() || value->is<Luau::AstExprInterpString>() ) {
                return "string";
            }

            if ( auto component{ GetComponentName( value ) }; !component.empty() ) {
                return component;
            }

            // Vector3( 0, 1, 0 )
            if ( const auto *call{ value->as<Luau::AstExprCall>() } ) {
                if ( const auto *type{ call->func->as<Luau::AstExprGlobal>() }; type && IsType( type->name.value ) ) {
                    return type->name.value;
                }
            }

            return kUnknownType;
        }

        auto AddMember( const char *name, const std::string &type ) -> void {
            // What an unfinished line has for a name isn't one.
            if ( !name || ( std::isalpha( static_cast<unsigned char>( *name ) ) == 0 && *name != '_' ) || std::string_view{ name }.starts_with( "%" ) ) {
                return;
            }

            if ( auto &known{ mMembers[name] }; known.empty() || known == kUnknownType ) {
                known = type;
            }
        }

        // The Properties of a behaviour's table.
        auto ReadProperties( const Luau::AstExpr *value ) -> void {
            const auto *behaviour{ value->as<Luau::AstExprTable>() };
            const auto properties{ behaviour ? behaviour->getRecord( "Properties" ) : std::nullopt };
            const auto *table{ properties ? ( *properties )->as<Luau::AstExprTable>() : nullptr };

            if ( !table ) {
                return;
            }

            for ( const auto &item: table->items ) {
                const auto *name{ item.key ? item.key->as<Luau::AstExprConstantString>() : nullptr };

                if ( name ) {
                    AddMember( std::string{ name->value.data, name->value.size }.c_str(), GetPropertyType( item.value ) );
                }
            }
        }

        // { Type = "Actor" }, { Default = 50 } or the value itself.
        MKT_NODISCARD auto GetPropertyType( const Luau::AstExpr *value ) const -> std::string {
            const auto *property{ value->as<Luau::AstExprTable>() };

            if ( !property ) {
                return GetTypeName( value );
            }

            if ( const auto type{ property->getRecord( "Type" ) } ) {
                if ( const auto *name{ ( *type )->as<Luau::AstExprConstantString>() } ) {
                    const std::string typeName{ name->value.data, name->value.size };
                    return IsType( typeName ) ? typeName : kUnknownType;
                }
            }

            const auto initial{ property->getRecord( "Default" ) };
            return initial ? GetTypeName( *initial ) : kUnknownType;
        }

        auto ReadValue( const Luau::AstExpr *value ) -> void {
            if ( const auto component{ GetComponentName( value ) }; !component.empty() ) {
                mEdits.push_back( { .mPlace = value->location.end, .mInserted = " :: " + component } );
            }
        }

    private:
        const Luau::GlobalTypes &mGlobals;

        MemberTypes mMembers{};
        std::vector<Method> mMethods{};
        std::vector<LineEdit> mEdits{};
    };

    // Whether it is a function for the object before it, to be called with a colon.
    static auto IsMethod( const Luau::AutocompleteEntry &entry ) -> bool {
        const auto *function{ entry.type ? Luau::get<Luau::FunctionType>( Luau::follow( *entry.type ) ) : nullptr };

        if ( !function ) {
            return false;
        }

        const auto &names{ function->argNames };
        return function->hasSelf || ( !names.empty() && names.front() && names.front()->name == "self" );
    }

    // Puts the edits into @p text, and moves @p cursor along with the text before it.
    static auto Apply( std::vector<LineEdit> edits, std::string &text, Luau::Position &cursor ) -> void {
        std::sort( edits.begin(), edits.end(), []( const LineEdit &left, const LineEdit &right ) {
            return right.mPlace < left.mPlace;
        } );

        std::vector<usize> lines{ 0 };

        for ( usize index{}; index < text.size(); ++index ) {
            if ( text[index] == '\n' ) {
                lines.push_back( index + 1 );
            }
        }

        const auto written{ cursor };

        for ( const auto &edit: edits ) {
            text.replace( lines[edit.mPlace.line] + edit.mPlace.column, edit.mRemoved, edit.mInserted );

            if ( edit.mPlace.line == written.line && edit.mPlace.column < written.column ) {
                cursor.column += static_cast<u32>( edit.mInserted.size() ) - edit.mRemoved;
            }
        }
    }

    // The line up to the word that is being written at its end.
    static auto WithoutLastWord( std::string_view line ) -> std::string_view {
        while ( !line.empty() && ( std::isalnum( static_cast<unsigned char>( line.back() ) ) != 0 || line.back() == '_' ) ) {
            line.remove_suffix( 1 );
        }

        return line;
    }

    // Whether the line up to a word is `function Demon:`.
    static auto IsNamingMethod( const std::string_view line ) -> bool {
        const auto start{ line.find_first_not_of( " \t" ) };
        return line.ends_with( ':' ) && start != std::string_view::npos && line.substr( start ).starts_with( "function " );
    }

    static auto GetLineStart( const std::string &text, const u32 line, const u32 column ) -> std::string_view {
        usize begin{};

        for ( u32 number{}; number < line; ++number ) {
            const auto end{ text.find( '\n', begin ) };

            if ( end == std::string::npos ) {
                return {};
            }

            begin = end + 1;
        }

        return std::string_view{ text }.substr( begin, column );
    }

    struct LuaCompletion::Analysis {
        Analysis()
            // The older solver, as the checker has it.
            : mFrontend{ Luau::SolverMode::Old, MKT_ADDRESSOF( mFiles ), MKT_ADDRESSOF( mSettings ) } {
            auto &globals{ mFrontend.globalsForAutocomplete };
            Luau::registerBuiltinGlobals( mFrontend, globals, true );
            mFrontend.loadDefinitionFile( globals, globals.globalScope, api::GetLuaTypeDefinitions(), "@mikoto", false, true );
            Luau::freeze( globals.globalTypes );
        }

        ScriptFiles mFiles{};
        CheckSettings mSettings{};
        Luau::Frontend mFrontend;
    };

    LuaCompletion::LuaCompletion() = default;
    LuaCompletion::~LuaCompletion() = default;

    auto LuaCompletion::Complete( const std::filesystem::path &path, const std::string &text, const u32 line, const u32 column ) -> std::vector<std::string> {
        MKT_BEGIN_PROFILER();

        const auto before{ WithoutLastWord( GetLineStart( text, line, column ) ) };

        if ( IsNamingMethod( before ) ) {
            return { std::begin( abi::kBehaviourMessageNames ), std::end( abi::kBehaviourMessageNames ) };
        }

        if ( !mAnalysis ) {
            mAnalysis = std::make_unique<Analysis>();
        }

        auto &frontend{ mAnalysis->mFrontend };
        auto edited{ text };
        Luau::Position cursor{ line, column };

        {
            Luau::Allocator allocator{};
            Luau::AstNameTable names{ allocator };
            BehaviourReader reader{ frontend.globalsForAutocomplete };

            // A script that is being written has errors: the parser still tells what it understood, unless it gave up.
            if ( auto *root{ Luau::Parser::parse( text.c_str(), text.size(), names, allocator, {} ).root } ) {
                root->visit( MKT_ADDRESSOF( reader ) );
                Apply( reader.GetEdits(), edited, cursor );
            }
        }

        const auto name{ GetModuleName( path ) };
        mAnalysis->mFiles.SetEdited( name, std::move( edited ) );
        frontend.markDirty( name );

        Luau::FrontendOptions options{};
        options.retainFullTypeGraphs = true;
        options.forAutocomplete = true;
        options.moduleTimeLimitSec = kTimeLimit;
        frontend.check( name, options );

        const auto result{ Luau::autocomplete( frontend, name, cursor, []( const std::string &, std::optional<const Luau::ExternType *>, std::optional<std::string> ) -> std::optional<Luau::AutocompleteEntryMap> {
            return std::nullopt;
        } ) };

        // After a point, the functions that need a colon would fail.
        const bool followsPoint{ before.ends_with( '.' ) };

        // What fits the type that is wanted there, then what belongs to the value or the script, then the language's words.
        using Order = std::tuple<bool, bool, std::string>;
        std::vector<Order> entries{};

        for ( const auto &[word, entry]: result.entryMap ) {
            if ( !entry.wrongIndexType && !( followsPoint && IsMethod( entry ) ) && !entry.insertText && word != Luau::kGeneratedAnonymousFunctionEntryName ) {
                entries.emplace_back( entry.typeCorrect == Luau::TypeCorrectKind::None, entry.kind == Luau::AutocompleteEntryKind::Keyword, word );
            }
        }

        std::sort( entries.begin(), entries.end() );

        std::vector<std::string> words{};
        words.reserve( entries.size() );

        for ( auto &entry: entries ) {
            words.push_back( std::move( std::get<std::string>( entry ) ) );
        }

        return words;
    }

}// namespace mikoto::scripting
