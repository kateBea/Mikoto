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

#ifndef MIKOTO_CORE_YAML_PARSER_HH
#define MIKOTO_CORE_YAML_PARSER_HH

// Everything that reads or writes YAML goes through here. rapidyaml reads the text, and only YamlParser.cc knows of it;
// a small writer of our own writes, so that a file that is saved unchanged keeps its bytes.
// https://github.com/biojppm/rapidyaml

#include <concepts>
#include <filesystem>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::yaml {

    /** A document that can't be read, or a node that isn't what was asked for. */
    class Exception : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
    };

    enum class NodeType : core::u8 {
        eUndefined, /**< Nothing has this key. */
        eNull,
        eScalar,
        eSequence,
        eMap,
    };

    /** How a sequence or a map is written: over several lines, or in brackets on one. */
    enum class NodeStyle : core::u8 {
        eDefault,
        eBlock,
        eFlow,
    };

    /** Bytes, which a document holds as Base64. */
    class Binary {
    public:
        Binary() = default;

        /** Only looks at the bytes, which have to outlive it. */
        Binary( const unsigned char *data, core::usize size );
        explicit Binary( std::vector<unsigned char> bytes );

        MKT_NODISCARD auto data() const -> const unsigned char *;
        MKT_NODISCARD auto size() const -> core::usize;

    private:
        std::vector<unsigned char> mBytes{};
        const unsigned char *mView{};
        core::usize mViewSize{};
    };

    MKT_NODISCARD auto EncodeBase64( const unsigned char *data, core::usize size ) -> std::string;

    /** Empty when it isn't Base64. */
    MKT_NODISCARD auto DecodeBase64( std::string_view text ) -> std::vector<unsigned char>;

    // [Scalars]
    // Text to values and back. Each returns false for text that isn't such a value.

    MKT_NODISCARD auto ParseScalar( std::string_view text, bool &value ) -> bool;
    MKT_NODISCARD auto ParseScalar( std::string_view text, core::f32 &value ) -> bool;
    MKT_NODISCARD auto ParseScalar( std::string_view text, core::f64 &value ) -> bool;
    MKT_NODISCARD auto ParseSigned( std::string_view text, long long &value ) -> bool;
    MKT_NODISCARD auto ParseUnsigned( std::string_view text, unsigned long long &value ) -> bool;

    template<std::integral T>
    MKT_NODISCARD auto ParseInteger( const std::string_view text, T &value ) -> bool {
        std::conditional_t<std::is_signed_v<T>, long long, unsigned long long> number{};
        bool isNumber{};

        if constexpr ( std::is_signed_v<T> ) {
            isNumber = ParseSigned( text, number );
        }
        else {
            isNumber = ParseUnsigned( text, number );
        }

        if ( !isNumber || !std::in_range<T>( number ) ) {
            return false;
        }

        value = static_cast<T>( number );
        return true;
    }

    template<std::integral T>
    MKT_NODISCARD auto ParseScalar( const std::string_view text, T &value ) -> bool {
        if constexpr ( std::same_as<T, char> ) {
            value = text.empty() ? '\0' : text.front();
            return text.size() == 1;
        }
        else {
            return ParseInteger( text, value );
        }
    }

    MKT_NODISCARD inline auto ParseScalar( const std::string_view text, std::string &value ) -> bool {
        value = text;
        return true;
    }

    MKT_NODISCARD inline auto ParseScalar( const std::string_view text, eastl::string &value ) -> bool {
        value.assign( text.data(), text.size() );
        return true;
    }

    /** With as few digits as it takes to read the same number again. */
    MKT_NODISCARD auto FormatScalar( core::f32 value ) -> std::string;
    MKT_NODISCARD auto FormatScalar( core::f64 value ) -> std::string;

    template<typename T>
    concept Text = std::convertible_to<const T &, std::string_view> || std::convertible_to<const T &, eastl::string_view>;

    template<typename T>
    concept Number = std::is_arithmetic_v<T> && !std::same_as<T, bool>;

    template<Text T>
    MKT_NODISCARD auto ToView( const T &text ) -> std::string_view {
        if constexpr ( std::convertible_to<const T &, std::string_view> ) {
            return text;
        }
        else {
            const eastl::string_view view{ text };
            return { view.data(), view.size() };
        }
    }

    class Node;

    /** Specialize it for a type of your own: Encode( const T & ) -> Node, and Decode( const Node &, T & ) -> bool. */
    template<typename T>
    struct Convert;

    /**
     * A value of a document. Copies are the same value: a change through one shows in all of them, and assigning to a
     * node that belongs to a document changes the document.
     *
     * Looking up a key that isn't there gives an undefined node, which becomes part of the map once it gets a value.
     */
    class Node {
    public:
        struct Entry;
        class Iterator;

        /** Null. */
        Node();
        explicit Node( NodeType type );

        template<typename T>
            requires( !std::derived_from<T, Node> )
        explicit Node( const T &value ) : Node{} {
            SetValue( value );
        }

        Node( const Node & ) = default;

        /** Puts @p other in the place of this node, wherever this one is part of. */
        auto operator=( const Node &other ) -> Node &;

        template<typename T>
            requires( !std::derived_from<T, Node> )
        auto operator=( const T &value ) -> Node & {
            SetValue( value );
            return *this;
        }

        ~Node() = default;

        /** Lets go of this node, which stays as it is, and stands for @p other from now on. */
        auto reset( const Node &other = Node{} ) -> void;

        auto SetStyle( NodeStyle style ) -> void;

        MKT_NODISCARD auto Type() const -> NodeType;
        MKT_NODISCARD auto IsDefined() const -> bool;
        MKT_NODISCARD auto IsNull() const -> bool;
        MKT_NODISCARD auto IsScalar() const -> bool;
        MKT_NODISCARD auto IsSequence() const -> bool;
        MKT_NODISCARD auto IsMap() const -> bool;

        explicit operator bool() const {
            return IsDefined();
        }

        auto operator!() const -> bool {
            return !IsDefined();
        }

        /** The text of a scalar, empty for anything else. */
        MKT_NODISCARD auto Scalar() const -> const std::string &;

        /** Throws when the node isn't a T. */
        template<typename T>
        MKT_NODISCARD auto as() const -> T {
            T value{};

            if ( !Read( value ) ) {
                ThrowUnexpected();
            }

            return value;
        }

        /** @p fallback when the node isn't a T, or there is none. */
        template<typename T, typename S>
        MKT_NODISCARD auto as( const S &fallback ) const -> T {
            T value{};
            return Read( value ) ? value : static_cast<T>( fallback );
        }

        // [Sequences and maps]

        MKT_NODISCARD auto size() const -> core::usize;
        MKT_NODISCARD auto begin() const -> Iterator;
        MKT_NODISCARD auto end() const -> Iterator;

        template<Text T>
        MKT_NODISCARD auto operator[]( const T &key ) const -> const Node {
            return Find( ToView( key ) );
        }

        template<Text T>
        MKT_NODISCARD auto operator[]( const T &key ) -> Node {
            return FindOrAdd( ToView( key ) );
        }

        /** The value at a place of a sequence, or with this number as its key. */
        template<std::integral T>
        MKT_NODISCARD auto operator[]( const T place ) const -> const Node {
            return IsSequence() ? FindPlace( static_cast<core::usize>( place ) ) : Find( std::to_string( place ) );
        }

        template<std::integral T>
        MKT_NODISCARD auto operator[]( const T place ) -> Node {
            return IsSequence() ? FindPlace( static_cast<core::usize>( place ) ) : FindOrAdd( std::to_string( place ) );
        }

        auto push_back( const Node &value ) -> void;

        template<typename T>
            requires( !std::derived_from<T, Node> )
        auto push_back( const T &value ) -> void {
            push_back( Node{ value } );
        }

        template<Text T>
        auto remove( const T &key ) -> bool {
            return Remove( ToView( key ) );
        }

    private:
        // [Internal types]
        struct Value;
        struct Cell;

        friend class Emitter;
        friend auto Clone( const Node &node ) -> Node;
        friend struct DocumentReader;

    private:
        // [Internal usage]
        explicit Node( eastl::shared_ptr<Cell> cell );

        template<typename T>
        auto SetValue( const T &value ) -> void {
            if constexpr ( std::same_as<T, NodeType> ) {
                *this = Node{ value };
            }
            else if constexpr ( std::same_as<T, bool> ) {
                SetScalar( value ? "true" : "false" );
            }
            else if constexpr ( std::floating_point<T> ) {
                SetScalar( FormatScalar( value ) );
            }
            else if constexpr ( std::same_as<T, char> ) {
                SetScalar( std::string_view{ &value, 1 } );
            }
            else if constexpr ( std::integral<T> ) {
                static_assert( sizeof( T ) > 1, "Say that it is a number: cast it to u32." );
                SetScalar( std::to_string( value ) );
            }
            else if constexpr ( Text<T> ) {
                SetScalar( ToView( value ) );
            }
            else if constexpr ( std::same_as<T, Binary> ) {
                SetScalar( EncodeBase64( value.data(), value.size() ) );
            }
            else {
                TakeContents( Convert<T>::Encode( value ) );
            }
        }

        template<typename T>
        MKT_NODISCARD auto Read( T &value ) const -> bool {
            if constexpr ( std::same_as<T, std::string> || std::same_as<T, eastl::string> ) {
                return IsNull() ? ParseScalar( "null", value ) : IsScalar() && ParseScalar( Scalar(), value );
            }
            else if constexpr ( std::is_arithmetic_v<T> ) {
                return IsScalar() && ParseScalar( Scalar(), value );
            }
            else if constexpr ( std::same_as<T, Binary> ) {
                return ReadBinary( value );
            }
            else if constexpr ( std::same_as<T, Node> ) {
                value.reset( *this );
                return true;
            }
            else {
                return IsDefined() && Convert<T>::Decode( *this, value );
            }
        }

        auto SetScalar( std::string_view text ) -> void;
        auto TakeContents( const Node &other ) -> void;
        auto Remove( std::string_view key ) -> bool;

        /** Makes a map or a sequence of an empty node. Throws for one that is something else. */
        auto BecomeContainer( NodeType type ) -> Value &;

        MKT_NODISCARD auto Find( std::string_view key ) const -> Node;
        MKT_NODISCARD auto FindOrAdd( std::string_view key ) -> Node;
        MKT_NODISCARD auto FindPlace( core::usize place ) const -> Node;
        MKT_NODISCARD auto ReadBinary( Binary &value ) const -> bool;

        /** The node's own cell, which nodes without contents don't have yet. */
        auto EnsureCell() const -> Cell &;

        MKT_NODISCARD auto GetValue() const -> const Value *;
        MKT_NODISCARD static auto MakeUndefined() -> Node;
        [[noreturn]] auto ThrowUnexpected() const -> void;

    private:
        // Null until somebody needs it, which can be a look at a constant node.
        mutable eastl::shared_ptr<Cell> mCell{};
    };

    /** The key of a map's entry. */
    class EntryKey {
    public:
        EntryKey() = default;
        explicit EntryKey( std::string text );

        MKT_NODISCARD auto Scalar() const -> const std::string &;

        template<typename T>
        MKT_NODISCARD auto as() const -> T {
            T value{};

            if ( !ParseScalar( Scalar(), value ) ) {
                throw Exception{ "The key '" + Scalar() + "' isn't what was expected." };
            }

            return value;
        }

        template<typename T, typename S>
        MKT_NODISCARD auto as( const S &fallback ) const -> T {
            T value{};
            return ParseScalar( Scalar(), value ) ? value : static_cast<T>( fallback );
        }

    private:
        std::string mText{};
    };

    /** What iterating gives: a sequence's node itself, or a map's key and value. */
    struct Node::Entry : Node {
        EntryKey first{};
        Node second{};
    };

    class Node::Iterator {
    public:
        using value_type = Entry;
        using difference_type = std::ptrdiff_t;
        using reference = Entry;
        using pointer = const Entry *;
        using iterator_category = std::input_iterator_tag;

        Iterator() = default;
        Iterator( eastl::shared_ptr<Cell> cell, core::usize place );

        MKT_NODISCARD auto operator*() const -> const Entry &;
        MKT_NODISCARD auto operator->() const -> const Entry *;

        auto operator++() -> Iterator &;
        auto operator++( int ) -> Iterator;

        MKT_NODISCARD auto operator==( const Iterator &other ) const -> bool;

    private:
        /** Goes on to the next defined value, and takes a look at it. */
        auto Settle() -> void;

    private:
        eastl::shared_ptr<Cell> mCell{};
        core::usize mPlace{};
        Entry mEntry{};
    };

    template<typename T>
    struct Convert<std::vector<T>> {
        static auto Encode( const std::vector<T> &values ) -> Node {
            Node node{ NodeType::eSequence };

            for ( const auto &value: values ) {
                node.push_back( static_cast<const T &>( value ) );
            }

            return node;
        }

        static auto Decode( const Node &node, std::vector<T> &values ) -> bool {
            if ( !node.IsSequence() ) {
                return false;
            }

            values.clear();

            for ( const auto &entry: node ) {
                values.push_back( entry.template as<T>() );
            }

            return true;
        }
    };

    /** The same values as a document of its own. */
    MKT_NODISCARD auto Clone( const Node &node ) -> Node;

    /** What can be written besides values. */
    enum class Token : core::u8 {
        eBeginMap,
        eEndMap,
        eBeginSequence,
        eEndSequence,

        // They only make the code easier to read: the writer knows which is next.
        eKey,
        eValue,

        eNull,
        eFlow,         /**< The next sequence or map goes on one line, with all in it. */
        eDoubleQuoted, /**< The next text is in quotes. */
    };

    inline constexpr auto kBeginMap{ Token::eBeginMap };
    inline constexpr auto kEndMap{ Token::eEndMap };
    inline constexpr auto kBeginSequence{ Token::eBeginSequence };
    inline constexpr auto kEndSequence{ Token::eEndSequence };
    inline constexpr auto kKey{ Token::eKey };
    inline constexpr auto kValue{ Token::eValue };
    inline constexpr auto kNull{ Token::eNull };
    inline constexpr auto kFlow{ Token::eFlow };
    inline constexpr auto kDoubleQuoted{ Token::eDoubleQuoted };

    /** Writes a document piece by piece, without holding it as nodes. */
    class Emitter {
    public:
        Emitter() = default;

        auto Write( Token token ) -> Emitter &;
        auto Write( std::string_view text ) -> Emitter &;
        auto Write( const Node &node ) -> Emitter &;
        auto Write( const Binary &binary ) -> Emitter &;

        /** A number, or something else that never needs quotes. */
        auto WritePlain( std::string_view text ) -> Emitter &;

        MKT_NODISCARD auto c_str() const -> const char *;
        MKT_NODISCARD auto size() const -> core::usize;
        MKT_NODISCARD auto good() const -> bool;
        MKT_NODISCARD auto GetLastError() const -> const std::string &;

    private:
        // [Internal types]
        enum class Kind : core::u8 {
            eInline, /**< on the line of its key or dash */
            eBlockSequence,
            eBlockMap,
        };

        /** A sequence or a map that isn't finished yet. */
        struct Group {
            bool mIsMap{};
            bool mIsFlow{};
            core::usize mCount{}; /**< Of values, and of keys. */
        };

    private:
        // [Internal usage]
        auto Begin( bool isMap ) -> void;
        auto End( bool isMap ) -> void;
        auto WriteTag( std::string_view tag ) -> void;

        // Everything between the last value and this one: line breaks, dashes, colons and commas.
        auto Prepare( Kind kind ) -> void;
        auto PrepareInFlow() -> void;
        auto PrepareInSequence( Kind kind ) -> void;
        auto PrepareInMap( Kind kind ) -> void;
        auto FinishValue() -> void;

        auto BreakLine() -> void;
        auto IndentTo( core::usize column ) -> void;
        auto SpaceOrIndentTo( bool needsSpace, core::usize column ) -> void;

        /** Where values stand in the innermost group, or some levels further out. */
        MKT_NODISCARD auto GetIndent( core::usize levelsUp ) const -> core::usize;

        MKT_NODISCARD auto GetColumn() const -> core::usize;
        MKT_NODISCARD auto IsInFlow() const -> bool;

    private:
        std::string mText{};
        core::usize mLineStart{};

        eastl::vector<Group> mGroups{};
        core::usize mDocumentCount{};
        bool mIsFlowAsked{};
        bool mIsQuoteAsked{};
        bool mHasTag{}; /**< The value's tag is there, and the value follows. */

        std::string mError{};
    };

    template<typename T>
        requires( Text<T> || Number<T> || std::same_as<T, bool> || std::same_as<T, Token> || std::same_as<T, Binary> || std::derived_from<T, Node> )
    auto operator<<( Emitter &emitter, const T &value ) -> Emitter & {
        if constexpr ( std::same_as<T, bool> ) {
            return emitter.WritePlain( value ? "true" : "false" );
        }
        else if constexpr ( std::floating_point<T> ) {
            return emitter.WritePlain( FormatScalar( value ) );
        }
        else if constexpr ( std::integral<T> ) {
            static_assert( sizeof( T ) > 1, "Say whether it is a number or a letter: cast it to u32, or make it text." );
            return emitter.WritePlain( std::to_string( value ) );
        }
        else if constexpr ( Text<T> ) {
            return emitter.Write( ToView( value ) );
        }
        else {
            return emitter.Write( value );
        }
    }
}// namespace mikoto::yaml

namespace mikoto::core {

    /** The one place that reads YAML files, and writes them again. */
    class YamlParser {
    public:
        /** Of several documents, the first. Throws a yaml::Exception with line and column when the text isn't YAML. */
        MKT_NODISCARD static auto Parse( std::string_view text ) -> yaml::Node;

        template<yaml::Text T>
        MKT_NODISCARD static auto Parse( const T &text ) -> yaml::Node {
            return Parse( yaml::ToView( text ) );
        }

        MKT_NODISCARD static auto ParseFile( const std::filesystem::path &path ) -> yaml::Node;

        /** The text of a document. */
        MKT_NODISCARD static auto Write( const yaml::Node &node ) -> std::string;
    };
}// namespace mikoto::core

#endif// MIKOTO_CORE_YAML_PARSER_HH
