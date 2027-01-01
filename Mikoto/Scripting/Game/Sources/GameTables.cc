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
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <Core/Types.hh>

#include <Scripting/Game/GameTables.hh>

namespace mikoto::scripting {

    static constexpr std::string_view kByteOrderMark{ "\xEF\xBB\xBF" };
    static constexpr char kQuote{ '"' };
    static constexpr char kComment{ '#' };

    // Whole numbers up to here are exact in scripts' numbers.
    static constexpr core::f64 kLargestWhole{ 9007199254740992.0 };

    struct TableCell {
        std::string mText{};
        bool mIsQuoted{}; /**< a text, whatever it looks like */
    };

    struct TableRow {
        std::vector<TableCell> mCells{};
        core::usize mLine{};
    };

    // What the first row has most of outside of quotes.
    static auto FindSeparator( const std::string_view text ) -> char {
        static constexpr char kSeparators[]{ ',', ';', '\t' };
        core::usize counts[std::size( kSeparators )]{};
        bool isQuoted{};

        for ( const char character: text ) {
            if ( character == kQuote ) {
                isQuoted = !isQuoted;
            }

            if ( isQuoted ) {
                continue;
            }

            if ( character == '\n' ) {
                break;
            }

            if ( const auto *found{ std::ranges::find( kSeparators, character ) }; found != std::end( kSeparators ) ) {
                ++counts[found - kSeparators];
            }
        }

        return kSeparators[std::ranges::max_element( counts ) - counts];
    }

    // After RFC 4180: a quoted cell may hold separators, line breaks and, doubled, quotes.
    static auto SplitRows( const std::string_view text, const char separator ) -> std::vector<TableRow> {
        std::vector<TableRow> rows{};
        TableRow row{ .mLine = 1 };
        TableCell cell{};
        core::usize line{ 1 };
        bool isInQuotes{};

        const auto endCell{ [&] {
            row.mCells.push_back( std::exchange( cell, {} ) );
        } };

        const auto endRow{ [&] {
            endCell();
            rows.push_back( std::exchange( row, TableRow{ .mLine = line } ) );
        } };

        for ( core::usize index{}; index < text.size(); ++index ) {
            const char character{ text[index] };
            line += character == '\n' ? 1 : 0;

            if ( isInQuotes ) {
                if ( character != kQuote ) {
                    cell.mText += character;
                }
                else if ( index + 1 < text.size() && text[index + 1] == kQuote ) {
                    cell.mText += kQuote;
                    ++index;
                }
                else {
                    isInQuotes = false;
                }
            }
            else if ( character == kQuote && cell.mText.empty() ) {
                isInQuotes = true;
                cell.mIsQuoted = true;
            }
            else if ( character == separator ) {
                endCell();
            }
            else if ( character == '\n' ) {
                endRow();
            }
            else if ( character != '\r' ) {
                cell.mText += character;
            }
        }

        if ( isInQuotes ) {
            throw std::runtime_error{ fmt::format( "line {}: a quoted cell has no end", row.mLine ) };
        }

        if ( !cell.mText.empty() || cell.mIsQuoted || !row.mCells.empty() ) {
            endRow();
        }

        return rows;
    }

    static auto Trim( const std::string_view text ) -> std::string_view {
        const auto first{ text.find_first_not_of( " \t" ) };
        return first == std::string_view::npos ? std::string_view{} : text.substr( first, text.find_last_not_of( " \t" ) - first + 1 );
    }

    // One with zeros before it, such as 007, is a name.
    static auto ReadNumber( std::string text, const bool hasDecimalComma, core::f64 &number ) -> bool {
        if ( hasDecimalComma && std::ranges::count( text, ',' ) == 1 && !text.contains( '.' ) ) {
            std::ranges::replace( text, ',', '.' );
        }

        const std::string_view digits{ text.starts_with( '-' ) ? std::string_view{ text }.substr( 1 ) : std::string_view{ text } };

        if ( digits.empty() || ( digits.front() != '.' && ( digits.front() < '0' || digits.front() > '9' ) ) ||
             ( digits.size() > 1 && digits[0] == '0' && digits[1] >= '0' && digits[1] <= '9' ) ) {
            return false;
        }

        const auto [end, error]{ std::from_chars( text.data(), text.data() + text.size(), number ) };
        return error == std::errc{} && end == text.data() + text.size() && std::isfinite( number );
    }

    static auto MakeValue( const TableCell &cell, const bool hasDecimalComma ) -> nlohmann::json {
        const std::string text{ cell.mIsQuoted ? std::string_view{ cell.mText } : Trim( cell.mText ) };

        if ( cell.mIsQuoted ) {
            return text;
        }

        std::string lower{ text };
        std::ranges::transform( lower, lower.begin(), []( const char letter ) { return letter >= 'A' && letter <= 'Z' ? static_cast<char>( letter - 'A' + 'a' ) : letter; } );

        if ( lower == "true" || lower == "false" ) {
            return lower == "true";
        }

        if ( core::f64 number{}; ReadNumber( text, hasDecimalComma, number ) ) {
            const bool isWhole{ std::abs( number ) <= kLargestWhole && std::trunc( number ) == number };
            return isWhole ? nlohmann::json( static_cast<core::i64>( number ) ) : nlohmann::json( number );
        }

        return text;
    }

    static auto IsLeftOut( const TableRow &row ) -> bool {
        const auto &first{ row.mCells.front() };
        return ( !first.mIsQuoted && Trim( first.mText ).starts_with( kComment ) ) ||
               std::ranges::all_of( row.mCells, []( const TableCell &cell ) { return !cell.mIsQuoted && Trim( cell.mText ).empty(); } );
    }

    static auto ReadColumns( const TableRow &row ) -> std::vector<std::string> {
        std::vector<std::string> columns{};

        for ( const auto &cell: row.mCells ) {
            const std::string name{ Trim( cell.mText ) };

            if ( !name.empty() && std::ranges::contains( columns, name ) ) {
                throw std::runtime_error{ fmt::format( "line {}: two columns are called {}", row.mLine, name ) };
            }

            columns.push_back( name );
        }

        return columns;
    }

    auto GameTables::Parse( std::string_view text ) -> nlohmann::json {
        if ( text.starts_with( kByteOrderMark ) ) {
            text.remove_prefix( kByteOrderMark.size() );
        }

        const auto separator{ FindSeparator( text ) };
        const bool hasDecimalComma{ separator != ',' };
        std::vector<std::string> columns{};
        auto entries = nlohmann::json::array();

        for ( const auto &row: SplitRows( text, separator ) ) {
            if ( IsLeftOut( row ) ) {
                continue;
            }

            if ( columns.empty() ) {
                columns = ReadColumns( row );
                continue;
            }

            auto entry = nlohmann::json::object();

            for ( core::usize index{}; index < row.mCells.size(); ++index ) {
                const auto &cell{ row.mCells[index] };

                if ( !cell.mIsQuoted && Trim( cell.mText ).empty() ) {
                    continue;
                }

                // A column without a name is for notes, but a cell beyond the last one is a mistake.
                if ( index >= columns.size() ) {
                    throw std::runtime_error{ fmt::format( "line {}: more cells than columns", row.mLine ) };
                }

                if ( !columns[index].empty() ) {
                    entry[columns[index]] = MakeValue( cell, hasDecimalComma );
                }
            }

            entries.push_back( std::move( entry ) );
        }

        return entries;
    }

    auto GameTables::Read( const filesystem::Path &path ) -> nlohmann::json {
        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !file ) {
            throw std::runtime_error{ "it could not be opened" };
        }

        const std::string text{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
        return Parse( text );
    }
}// namespace mikoto::scripting
