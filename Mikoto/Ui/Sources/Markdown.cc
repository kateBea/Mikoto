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


#include <cctype>

#include <md4c.h>

#include <EASTL/vector.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Text/LocalizationService.hh>

#include <Ui/Markdown.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    static auto GetTag( const MD_BLOCKTYPE block ) -> core::cstr {
        switch ( block ) {
            case MD_BLOCK_P: return "p";
            case MD_BLOCK_UL: return "ul";
            case MD_BLOCK_OL: return "ol";
            case MD_BLOCK_LI: return "li";
            case MD_BLOCK_QUOTE: return "blockquote";
            case MD_BLOCK_CODE: return "pre";
            case MD_BLOCK_TABLE: return "table";
            case MD_BLOCK_THEAD: return "thead";
            case MD_BLOCK_TBODY: return "tbody";
            case MD_BLOCK_TR: return "tr";
            case MD_BLOCK_TH: return "th";
            case MD_BLOCK_TD: return "td";
            default: return nullptr;
        }
    }

    static auto GetTag( const MD_SPANTYPE span ) -> core::cstr {
        switch ( span ) {
            case MD_SPAN_EM: return "em";
            case MD_SPAN_STRONG: return "strong";
            case MD_SPAN_CODE: return "code";
            case MD_SPAN_A: return "a";
            default: return nullptr;
        }
    }

    // Collects the RML while MD4C goes through the text.
    class RmlWriter final {
    public:
        auto BeginBlock( const MD_BLOCKTYPE block, const void *detail ) -> void {
            if ( block == MD_BLOCK_HR ) {
                mRml += "<hr/>";
                return;
            }

            // The id of a heading needs its words, which come later.
            if ( block == MD_BLOCK_H ) {
                mHeadingLevel = static_cast<const MD_BLOCK_H_DETAIL *>( detail )->level;
                mHeadingStart = mRml.size();
                mHeading.clear();
                return;
            }

            if ( block == MD_BLOCK_UL || block == MD_BLOCK_OL ) {
                const bool isNumbered{ block == MD_BLOCK_OL };
                mLists.push_back( {
                    .mNext = isNumbered ? static_cast<const MD_BLOCK_OL_DETAIL *>( detail )->start : 0,
                    .mIsNumbered = isNumbered,
                } );
            }

            if ( const auto tag{ GetTag( block ) } ) {
                mRml += string::Format( "<{}>", tag );
            }

            if ( block == MD_BLOCK_LI ) {
                auto &list{ mLists.back() };
                mRml += list.mIsNumbered ? string::Format( "<span class=\"number\">{}.</span>", list.mNext++ ) : eastl::string{ "<span class=\"dot\"></span>" };
                mRml += "<div class=\"item\">";
            }
        }

        auto EndBlock( const MD_BLOCKTYPE block ) -> void {
            if ( block == MD_BLOCK_H ) {
                mRml.insert( mHeadingStart, string::Format( "<h{} id=\"{}\">", mHeadingLevel, GetMarkdownId( mHeading ).c_str() ) );
                mRml += string::Format( "</h{}>\n", mHeadingLevel );
                mHeadingLevel = 0;
                return;
            }

            if ( block == MD_BLOCK_UL || block == MD_BLOCK_OL ) {
                mLists.pop_back();
            }

            if ( block == MD_BLOCK_LI ) {
                mRml += "</div>";
            }

            if ( const auto tag{ GetTag( block ) } ) {
                mRml += string::Format( "</{}>\n", tag );
            }
        }

        auto BeginSpan( const MD_SPANTYPE span, const void *detail ) -> void {
            if ( span == MD_SPAN_IMG ) {
                mRml += "<img src=\"";
                AddAttribute( static_cast<const MD_SPAN_IMG_DETAIL *>( detail )->src );
                mRml += "\"/>";
                mIsInImage = true;
            }
            else if ( span == MD_SPAN_A ) {
                mRml += "<a href=\"";
                AddAttribute( static_cast<const MD_SPAN_A_DETAIL *>( detail )->href );
                mRml += "\">";
            }
            else if ( const auto tag{ GetTag( span ) } ) {
                mRml += string::Format( "<{}>", tag );
            }
        }

        auto EndSpan( const MD_SPANTYPE span ) -> void {
            if ( span == MD_SPAN_IMG ) {
                mIsInImage = false;
            }
            else if ( const auto tag{ GetTag( span ) } ) {
                mRml += string::Format( "</{}>", tag );
            }
        }

        auto AddText( const MD_TEXTTYPE type, const eastl::string_view text ) -> void {
            // What describes a picture isn't shown beside it.
            if ( mIsInImage || type == MD_TEXT_NULLCHAR ) {
                return;
            }

            if ( type == MD_TEXT_BR ) {
                mRml += "<br/>";
                return;
            }

            if ( mHeadingLevel != 0 ) {
                mHeading.append( text.begin(), text.end() );
            }

            // A line's end within a paragraph is a space. &amp; and the like are RML already.
            if ( type == MD_TEXT_SOFTBR ) {
                mRml += ' ';
            }
            else if ( type == MD_TEXT_ENTITY ) {
                mRml.append( text.begin(), text.end() );
            }
            else {
                Escape( text );
            }
        }

        MKT_NODISCARD auto GetRml() -> eastl::string & { return mRml; }

    private:
        // [Internal types]
        struct List {
            u32 mNext{};
            bool mIsNumbered{};
        };

    private:
        // [Internal usage]
        auto AddAttribute( const MD_ATTRIBUTE &attribute ) -> void {
            Escape( { attribute.text, attribute.size } );
        }

        auto Escape( const eastl::string_view text ) -> void {
            for ( const auto character: text ) {
                switch ( character ) {
                    case '<': mRml += "&lt;"; break;
                    case '>': mRml += "&gt;"; break;
                    case '&': mRml += "&amp;"; break;
                    case '"': mRml += "&quot;"; break;
                    // RmlUi reads double braces as a data binding.
                    case '{': mRml += "&#123;"; break;
                    case '}': mRml += "&#125;"; break;
                    default: mRml += character; break;
                }
            }
        }

    private:
        eastl::string mRml{};
        eastl::vector<List> mLists{};

        // The heading being read, where it starts, and its level: 0 outside of one.
        eastl::string mHeading{};
        usize mHeadingStart{};
        u32 mHeadingLevel{};
        bool mIsInImage{};
    };

    static auto GetWriter( void *data ) -> RmlWriter & {
        return *static_cast<RmlWriter *>( data );
    }

    auto GetMarkdownId( const eastl::string_view heading ) -> eastl::string {
        constexpr u32 kLastAscii{ 0x7F };
        eastl::string id{};

        for ( const auto character: heading ) {
            const auto code{ static_cast<unsigned char>( character ) };

            if ( code > kLastAscii ) {
                id.push_back( character );
            }
            else if ( std::isalnum( code ) != 0 ) {
                id.push_back( static_cast<char>( std::tolower( code ) ) );
            }
            else if ( !id.empty() && id.back() != '-' ) {
                id.push_back( '-' );
            }
        }

        if ( !id.empty() && id.back() == '-' ) {
            id.pop_back();
        }

        return id;
    }

    auto MarkdownToRml( const eastl::string_view markdown ) -> eastl::string {
        MKT_BEGIN_PROFILER();

        // A file may begin with a byte order mark.
        constexpr eastl::string_view kMark{ "\xEF\xBB\xBF" };
        const auto text{ markdown.starts_with( kMark ) ? markdown.substr( kMark.size() ) : markdown };

        MD_PARSER parser{};
        parser.flags = MD_FLAG_TABLES | MD_FLAG_NOHTML | MD_FLAG_PERMISSIVEURLAUTOLINKS;
        parser.enter_block = []( const MD_BLOCKTYPE block, void *detail, void *data ) -> int {
            GetWriter( data ).BeginBlock( block, detail );
            return 0;
        };
        parser.leave_block = []( const MD_BLOCKTYPE block, void *, void *data ) -> int {
            GetWriter( data ).EndBlock( block );
            return 0;
        };
        parser.enter_span = []( const MD_SPANTYPE span, void *detail, void *data ) -> int {
            GetWriter( data ).BeginSpan( span, detail );
            return 0;
        };
        parser.leave_span = []( const MD_SPANTYPE span, void *, void *data ) -> int {
            GetWriter( data ).EndSpan( span );
            return 0;
        };
        parser.text = []( const MD_TEXTTYPE type, const MD_CHAR *part, const MD_SIZE size, void *data ) -> int {
            GetWriter( data ).AddText( type, { part, size } );
            return 0;
        };

        RmlWriter writer{};

        if ( md_parse( text.data(), static_cast<MD_SIZE>( text.size() ), &parser, &writer ) != 0 ) {
            MKT_CORE_LOGGER_WARN( "Markdown: the text could not be read to its end." );
        }

        return eastl::move( writer.GetRml() );
    }

    auto FindTranslation( const std::filesystem::path &file ) -> std::filesystem::path {
        const auto language{ text::GetCurrentLanguageCode() };
        auto name{ file.stem() };
        name += ".";
        name += std::string_view{ language.data(), language.size() };
        name += file.extension();

        std::error_code error{};
        auto translation{ file.parent_path() / name };
        return std::filesystem::is_regular_file( translation, error ) ? translation : file;
    }
}// namespace mikoto::ui
