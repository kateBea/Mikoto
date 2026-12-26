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


#include <sstream>

#include "../HeaderTool.hh"

namespace mikoto::headertool {

    // Multiline without a count: Unity's MultilineAttribute default.
    static constexpr int kDefaultMultilineLines{ 3 };

    static auto Escape( std::string_view text ) -> std::string {
        std::string escaped{};

        for ( const char character: text ) {
            switch ( character ) {
                case '"': escaped += "\\\""; break;
                case '\\': escaped += "\\\\"; break;
                case '\n': escaped += "\\n"; break;
                case '\t': escaped += "\\t"; break;
                default: escaped += character;
            }
        }

        return escaped;
    }

    /** A JSON object, written member by member. */
    class JsonObject {
    public:
        auto Add( std::string_view key, std::string_view jsonValue ) -> void {
            mText += ( mText.empty() ? "\"" : ",\"" ) + std::string{ key } + "\":" + std::string{ jsonValue };
        }

        auto AddString( std::string_view key, std::string_view value ) -> void {
            Add( key, "\"" + Escape( value ) + "\"" );
        }

        auto Text() const -> std::string {
            return "{" + mText + "}";
        }

    private:
        std::string mText{};
    };

    static auto SingleValue( const Specifier &specifier ) -> const Token & {
        if ( specifier.mValues.size() != 1 ) {
            throw HeaderError( specifier.mLine, specifier.mKey + " takes one value" );
        }

        return specifier.mValues.front();
    }

    static auto NumberValue( const Specifier &specifier ) -> std::string {
        const auto &value{ SingleValue( specifier ) };

        if ( value.mKind != TokenKind::eNumber ) {
            throw HeaderError( specifier.mLine, specifier.mKey + " takes a number" );
        }

        // C++ suffixes and digit separators are not JSON: 0.5f → 0.5, 1'000 → 1000.
        std::string number{};

        for ( const char character: value.mText ) {
            if ( character != '\'' && character != 'f' && character != 'F' && character != 'u' && character != 'U' && character != 'l' && character != 'L' ) {
                number += character;
            }
        }

        return number;
    }

    static auto StringValue( const Specifier &specifier ) -> std::string {
        const auto &value{ SingleValue( specifier ) };

        if ( value.mKind != TokenKind::eString ) {
            throw HeaderError( specifier.mLine, specifier.mKey + " takes a string" );
        }

        return value.mText;
    }

    static auto Flag( const Specifier &specifier ) -> void {
        if ( !specifier.mValues.empty() ) {
            throw HeaderError( specifier.mLine, specifier.mKey + " takes no value" );
        }
    }

    /** The one word after "Key =". */
    static auto SwitchValue( const Specifier &specifier ) -> std::string {
        const auto &value{ SingleValue( specifier ) };

        if ( value.mText != "true" && value.mText != "false" ) {
            throw HeaderError( specifier.mLine, specifier.mKey + " takes true or false" );
        }

        return value.mText;
    }

    // MKT_FUNCTION's specifiers.
    static auto FunctionMetadata( const FunctionInfo &function ) -> std::string {
        JsonObject metadata{};

        for ( const auto &specifier: function.mSpecifiers ) {
            const auto &key{ specifier.mKey };

            if ( key == "ServerCall" || key == "ClientCall" ) {
                Flag( specifier );
                metadata.Add( key == "ServerCall" ? "server" : "client", "true" );
            }
            else if ( key == "Unreliable" ) {
                Flag( specifier );
                metadata.Add( "reliable", "false" );
            }
            else if ( key == "RequiresOwner" ) {
                metadata.Add( "requiresOwner", SwitchValue( specifier ) );
            }
            else if ( key != "Callable" ) {
                throw HeaderError( specifier.mLine, "unknown function specifier " + key );
            }
        }

        return metadata.Text();
    }

    // MKT_CLASS's specifiers, as BehaviourSchema.hh's keys.
    static auto ClassMetadata( const ClassInfo &info ) -> std::string {
        JsonObject metadata{};

        for ( const auto &specifier: info.mSpecifiers ) {
            if ( specifier.mKey == "Menu" ) {
                metadata.AddString( "menu", StringValue( specifier ) );
            }
            else if ( specifier.mKey == "FileName" ) {
                metadata.AddString( "fileName", StringValue( specifier ) );
            }
            else if ( specifier.mKey == "ExecutionOrder" ) {
                metadata.Add( "executionOrder", NumberValue( specifier ) );
            }
            else if ( specifier.mKey == "ExecuteInEditMode" ) {
                Flag( specifier );
                metadata.Add( "executeInEditMode", "true" );
            }
            else if ( specifier.mKey == "DisallowMultiple" ) {
                Flag( specifier );
                metadata.Add( "disallowMultiple", "true" );
            }
            else if ( specifier.mKey == "RequireComponent" ) {
                std::string list{};

                for ( const auto &value: specifier.mValues ) {
                    if ( value.mKind != TokenKind::eString ) {
                        throw HeaderError( specifier.mLine, "RequireComponent takes component names as strings" );
                    }

                    list += ( list.empty() ? "\"" : ",\"" ) + Escape( value.mText ) + "\"";
                }

                metadata.Add( "requires", "[" + list + "]" );
            }
            else {
                throw HeaderError( specifier.mLine, "unknown class specifier " + specifier.mKey );
            }
        }

        if ( !info.mFunctions.empty() ) {
            std::string list{};

            for ( const auto &function: info.mFunctions ) {
                list += ( list.empty() ? "\"" : ",\"" ) + function.mName + "\"";
            }

            metadata.Add( "functions", "[" + list + "]" );
        }

        return metadata.Text();
    }

    // MKT_PROPERTY's specifiers ( Unreal's names, and Unity's where Unreal has none ).
    static auto PropertyMetadata( const PropertyInfo &property ) -> std::string {
        JsonObject metadata{};

        for ( const auto &specifier: property.mSpecifiers ) {
            const auto &key{ specifier.mKey };

            if ( key == "Category" || key == "Header" ) {
                metadata.AddString( "header", StringValue( specifier ) );
            }
            else if ( key == "Tooltip" ) {
                metadata.AddString( "tooltip", StringValue( specifier ) );
            }
            else if ( key == "Range" ) {
                if ( specifier.mValues.size() != 2 ) {
                    throw HeaderError( specifier.mLine, "Range takes ( min, max )" );
                }

                metadata.Add( "min", NumberValue( { .mKey = key, .mValues = { specifier.mValues[0] }, .mLine = specifier.mLine } ) );
                metadata.Add( "max", NumberValue( { .mKey = key, .mValues = { specifier.mValues[1] }, .mLine = specifier.mLine } ) );
            }
            else if ( key == "ClampMin" || key == "Min" ) {
                metadata.Add( "min", NumberValue( specifier ) );
            }
            else if ( key == "ClampMax" ) {
                metadata.Add( "max", NumberValue( specifier ) );
            }
            else if ( key == "Multiline" ) {
                metadata.Add( "lines", specifier.mValues.empty() ? std::to_string( kDefaultMultilineLines ) : NumberValue( specifier ) );
            }
            else if ( key == "HideInInspector" ) {
                Flag( specifier );
                metadata.Add( "hidden", "true" );
            }
            else if ( key == "Replicated" || key == "Predicted" ) {
                Flag( specifier );
                metadata.Add( "replicated", "true" );

                if ( key == "Predicted" ) {
                    metadata.Add( "predicted", "true" );
                }
            }
            else if ( key == "OnChanged" ) {
                metadata.AddString( "onChanged", StringValue( specifier ) );
            }
            else if ( key != "EditAnywhere" ) {
                throw HeaderError( specifier.mLine, "unknown property specifier " + key );
            }
        }

        return metadata.Text();
    }

    static auto FindClass( const HeaderContents &contents, std::string_view written ) -> const ClassInfo * {
        // A base as written may lack its namespace: compare the last name.
        const auto last{ written.substr( written.rfind( ':' ) == std::string_view::npos ? 0 : written.rfind( ':' ) + 1 ) };

        for ( const auto &info: contents.mClasses ) {
            const std::string_view name{ info.mName };
            const auto ownLast{ name.substr( name.rfind( ':' ) == std::string_view::npos ? 0 : name.rfind( ':' ) + 1 ) };

            if ( name == written || ownLast == last ) {
                return &info;
            }
        }

        return nullptr;
    }

    auto CheckSpecifiers( const HeaderContents &contents ) -> void {
        for ( const auto &info: contents.mClasses ) {
            ( void )ClassMetadata( info );

            for ( const auto &property: info.mProperties ) {
                ( void )PropertyMetadata( property );
            }

            for ( const auto &function: info.mFunctions ) {
                ( void )FunctionMetadata( function );
            }
        }
    }

    auto WriteReflection( const std::vector<std::filesystem::path> &headers, const HeaderContents &contents ) -> std::string {
        std::ostringstream out{};
        out << "// Generated by MikotoHeaderTool from the module's headers; do not edit.\n"
            << "// The MKT_ markers of each header are described here ( MikotoReflection.hh ).\n\n"
            << "#include <MikotoScript.hh>\n\n";

        for ( const auto &header: headers ) {
            out << "#include \"" << header.generic_string() << "\"\n";
        }

        out << "\nnamespace mikoto::script {\n";

        // Declared first: a class's description calls its base's, wherever the base is defined.
        for ( const auto &info: contents.mClasses ) {
            out << "\n    template<>\n    auto Reflection::Describe<::" << info.mName << ">() -> ClassInfo;\n";
        }

        for ( const auto &info: contents.mEnums ) {
            out << "\n    template<>\n    struct EnumInfo<::" << info.mName << "> {\n"
                << "        static constexpr const char *kName{ \"" << info.mName.substr( info.mName.rfind( ':' ) == std::string::npos ? 0 : info.mName.rfind( ':' ) + 1 ) << "\" };\n"
                << "        static constexpr std::array kNames{";

            for ( std::size_t index{}; index < info.mValues.size(); ++index ) {
                out << ( index > 0 ? ", " : " " ) << "\"" << info.mValues[index] << "\"";
            }

            out << " };\n        static constexpr std::array kValues{";

            for ( std::size_t index{}; index < info.mValues.size(); ++index ) {
                out << ( index > 0 ? ", " : " " ) << "::" << info.mName << "::" << info.mValues[index];
            }

            out << " };\n    };\n";
        }

        for ( const auto &info: contents.mClasses ) {
            const auto qualified{ "::" + info.mName };
            out << "\n    template<>\n    auto Reflection::Describe<" << qualified << ">() -> ClassInfo {\n"
                << "        auto info{ MakeClass<" << qualified << ">( \"" << info.mName << "\", R\"mkt(" << ClassMetadata( info ) << ")mkt\", 0x"
                << std::hex << info.mMessages << std::dec << "ull ) };\n";

            if ( const auto *base{ FindClass( contents, info.mBase ) } ) {
                out << "        Inherit<::" << base->mName << ">( info );\n";
            }

            for ( const auto &property: info.mProperties ) {
                out << "        info.mFields.push_back( MakeField( &" << qualified << "::" << property.mName << ", \"" << property.mName << "\", R\"mkt("
                    << PropertyMetadata( property ) << ")mkt\" ) );\n";
            }

            for ( const auto &function: info.mFunctions ) {
                out << "        info.mFunctions.push_back( MakeFunction( &" << qualified << "::" << function.mName << ", \"" << function.mName << "\", R\"mkt("
                    << FunctionMetadata( function ) << ")mkt\" ) );\n";
            }

            out << "        return info;\n    }\n";
        }

        out << "\n}// namespace mikoto::script\n\n";

        for ( std::size_t index{}; index < contents.mClasses.size(); ++index ) {
            out << "static const bool gMikotoReflected" << index << "{ ::mikoto::script::BehaviourRegistry::Add<::" << contents.mClasses[index].mName << ">() };\n";
        }

        out << "\nMKT_BEHAVIOUR_MODULE()\n";
        return out.str();
    }

}// namespace mikoto::headertool
