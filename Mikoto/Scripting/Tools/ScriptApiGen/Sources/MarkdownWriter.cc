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

#include "../ScriptApiWriters.hh"

namespace mikoto::scriptgen {

    static auto KindName( TypeKind kind ) -> const char * {
        switch ( kind ) {
            case TypeKind::eValue: return "value type";
            case TypeKind::eEnum: return "enum";
            case TypeKind::eStatic: return "static class";
            case TypeKind::eObject: return "class";
            case TypeKind::eResource: return "resource";
            default: return "";
        }
    }

    static auto Signature( const Member &member ) -> std::string {
        if ( member.mKind == MemberKind::eProperty ) {
            return "`" + member.mName + "`: " + member.mType + ( member.mReadOnly ? " ( read only )" : "" );
        }

        std::string parameters{};

        for ( std::size_t index{}; index < member.mParameters.size(); ++index ) {
            const auto &parameter{ member.mParameters[index] };
            parameters += ( index > 0 ? ", " : "" ) + std::string{ parameter.mOut ? "out " : "" } + parameter.mType + " " + parameter.mName +
                          ( parameter.mDefault ? " = " + *parameter.mDefault : "" );
        }

        const auto result{ member.mType + ( member.mList ? "[]" : "" ) };
        return "`" + std::string{ member.mStatic ? "static " : "" } + member.mName + ( parameters.empty() ? "()" : "( " + parameters + " )" ) + "`" +
               ( member.mType.empty() ? "" : " → " + result );
    }

    auto WriteMarkdown( const Schema &schema, std::ostream &out ) -> void {
        out << "<!-- " << kGeneratedNotice << " -->\n\n# Mikoto scripting API\n\n"
            << "The same API in C#, Lua and native C++. C# and Lua use these names as they are; native C++ "
            << "reads a property `Position` through `GetPosition()` and `SetPosition( value )`.\n";

        for ( const auto &type: schema.GetTypes() ) {
            if ( type.mInternal ) {
                continue;
            }

            out << "\n## " << type.mName << " ( " << KindName( type.mKind ) << " )\n\n" << type.mDoc << "\n";

            if ( !type.mFields.empty() ) {
                out << "\nFields:";

                for ( const auto &field: type.mFields ) {
                    out << " `" << field.mName << "`";
                }

                out << "\n";
            }

            if ( !type.mValues.empty() ) {
                out << "\nValues:";

                for ( const auto &value: type.mValues ) {
                    out << " `" << value << "`";
                }

                out << "\n";
            }

            if ( !type.mMembers.empty() ) {
                out << "\n";
            }

            for ( const auto &member: type.mMembers ) {
                if ( member.mInternal ) {
                    continue;
                }

                out << "- " << Signature( member ) << ": " << member.mDoc << "\n";
            }

            if ( !type.mMessages.empty() ) {
                out << "\nMessages ( declare the ones a script needs: C# and Lua by name, C++ as overrides ):\n\n";
            }

            for ( const auto &message: type.mMessages ) {
                const auto parameter{ message.mParameters.empty() ? std::string{}
                                                                  : message.mParameters.front().mType + " " + message.mParameters.front().mName };
                out << "- `" << message.mName << "(" << parameter << ")`: " << message.mDoc << "\n";
            }
        }
    }

}// namespace mikoto::scriptgen
