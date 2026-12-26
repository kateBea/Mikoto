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


#ifndef MIKOTO_HEADER_TOOL_HH
#define MIKOTO_HEADER_TOOL_HH

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mikoto::headertool {

    enum class TokenKind : std::uint8_t {
        eIdentifier,
        eNumber,
        eString,
        eCharacter,
        ePunctuation,
        eEnd,
    };

    struct Token {
        TokenKind mKind{ TokenKind::eEnd };
        std::string mText{};
        int mLine{};
    };

    /** A header's tokens, without comments and preprocessor lines. */
    auto Tokenize( std::string_view text ) -> std::vector<Token>;

    /** One MKT_ specifier: Key, Key = value, or Key = ( values ). Strings keep their quotes off. */
    struct Specifier {
        std::string mKey{};
        std::vector<Token> mValues{};
        int mLine{};
    };

    struct PropertyInfo {
        std::string mName{};
        std::vector<Specifier> mSpecifiers{};
        int mLine{};
    };

    struct FunctionInfo {
        std::string mName{};
        std::vector<Specifier> mSpecifiers{};
    };

    struct ClassInfo {
        /** Qualified, without the leading "::" ( "Game::Turret" ). */
        std::string mName{};

        /** The first base, as written. */
        std::string mBase{};

        std::vector<Specifier> mSpecifiers{};
        std::vector<PropertyInfo> mProperties{};
        std::vector<FunctionInfo> mFunctions{};

        /** Bit i: the class declares BehaviourMessage i. */
        std::uint64_t mMessages{};

        std::filesystem::path mHeader{};
        int mLine{};
    };

    struct EnumInfo {
        std::string mName{};
        std::vector<std::string> mValues{};
    };

    struct HeaderContents {
        std::vector<ClassInfo> mClasses{};
        std::vector<EnumInfo> mEnums{};
    };

    /** A marker the tool cannot read, reported as file(line): error: message. */
    class HeaderError : public std::runtime_error {
    public:
        HeaderError( int line, const std::string &message ) : std::runtime_error{ message }, mLine{ line } {
        }

    public:
        int mLine{};
    };

    /** The reflected classes and enums of one header. */
    auto ParseHeader( const std::filesystem::path &header, std::string_view text ) -> HeaderContents;

    /** Throws a HeaderError for a specifier the tool does not know or a value of the wrong kind. */
    auto CheckSpecifiers( const HeaderContents &contents ) -> void;

    /** The generated source: enum descriptions, class descriptions, registrations and the
     * module's export.
     */
    auto WriteReflection( const std::vector<std::filesystem::path> &headers, const HeaderContents &contents ) -> std::string;

}// namespace mikoto::headertool

#endif// MIKOTO_HEADER_TOOL_HH
