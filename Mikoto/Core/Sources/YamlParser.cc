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
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>

#include <c4/yml/yml.hpp>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

// What ryml.hpp does. Where that header is depends on who installed the library; this one is always in the same place.
namespace ryml {
    using namespace c4;
    using namespace c4::yml;
}// namespace ryml

namespace mikoto::yaml {
    using namespace core;

    static const std::string kNoText{};

    // [Nodes]

    /** What a node holds. Several cells can share it, after one was assigned to another. */
    struct Node::Value {
        NodeType mType{ NodeType::eUndefined };
        NodeStyle mStyle{ NodeStyle::eDefault };

        // A map or a sequence made by looking something up in it, which counts once something is in it.
        bool mIsDefined{};

        std::string mScalar{};
        std::string mTag{};

        // Cells instead of nodes: a node in a list would change its document when the list moves it.
        eastl::vector<eastl::shared_ptr<Cell>> mSequence{};
        eastl::vector<eastl::pair<std::string, eastl::shared_ptr<Cell>>> mMap{}; /**< in the order of the file */

        /** How many from the start of the sequence are known to be defined. */
        usize mDefinedCount{};

        auto Clear() -> void {
            mScalar.clear();
            mSequence.clear();
            mMap.clear();
            mDefinedCount = 0;
        }
    };

    /** A place in a document. */
    struct Node::Cell {
        eastl::shared_ptr<Value> mValue{ eastl::make_shared<Value>() };

        /** The maps and sequences that hold it while it is undefined: with its first value they are defined too. */
        eastl::vector<eastl::weak_ptr<Cell>> mHolders{};

        auto Define() -> void {
            if ( mValue->mIsDefined ) {
                return;
            }

            mValue->mIsDefined = true;
            mValue->mType = mValue->mType == NodeType::eUndefined ? NodeType::eNull : mValue->mType;

            for ( const auto &holder: eastl::exchange( mHolders, {} ) ) {
                if ( const auto cell{ holder.lock() } ) {
                    cell->Define();
                }
            }
        }

        static auto AddHolder( const eastl::shared_ptr<Cell> &cell, const eastl::shared_ptr<Cell> &holder ) -> void {
            if ( cell->mValue->mIsDefined ) {
                holder->Define();
            }
            else {
                cell->mHolders.push_back( holder );
            }
        }
    };

    Node::Node() = default;

    Node::Node( const NodeType type )
        : mCell{ eastl::make_shared<Cell>() } {
        mCell->mValue->mType = type;
        mCell->mValue->mIsDefined = type != NodeType::eUndefined;
    }

    Node::Node( eastl::shared_ptr<Cell> cell )
        : mCell{ eastl::move( cell ) } {
    }

    auto Node::MakeUndefined() -> Node {
        // Shared by all of them. Nobody writes to it: EnsureCell gives them one of their own first.
        static const Node kUndefined{ NodeType::eUndefined };
        return kUndefined;
    }

    auto Node::EnsureCell() const -> Cell & {
        static const Node kUndefined{ MakeUndefined() };

        if ( !mCell || mCell == kUndefined.mCell ) {
            mCell = Node{ mCell ? NodeType::eUndefined : NodeType::eNull }.mCell;
        }

        return *mCell;
    }

    auto Node::operator=( const Node &other ) -> Node & {
        other.EnsureCell();

        if ( !mCell || mCell == MakeUndefined().mCell ) {
            mCell = other.mCell;
            return *this;
        }

        if ( mCell == other.mCell ) {
            return *this;
        }

        if ( other.IsDefined() ) {
            mCell->Define();
        }

        // The document's place gets the other's contents, and this node goes on as the other.
        mCell->mValue = other.mCell->mValue;
        mCell = other.mCell;
        return *this;
    }

    auto Node::reset( const Node &other ) -> void {
        other.EnsureCell();
        mCell = other.mCell;
    }

    auto Node::SetStyle( const NodeStyle style ) -> void {
        EnsureCell().mValue->mStyle = style;
    }

    auto Node::GetValue() const -> const Value * {
        return mCell ? mCell->mValue.get() : nullptr;
    }

    auto Node::Type() const -> NodeType {
        const auto *value{ GetValue() };
        return !value ? NodeType::eNull : value->mIsDefined ? value->mType : NodeType::eUndefined;
    }

    auto Node::IsDefined() const -> bool {
        return Type() != NodeType::eUndefined;
    }

    auto Node::IsNull() const -> bool {
        return Type() == NodeType::eNull;
    }

    auto Node::IsScalar() const -> bool {
        return Type() == NodeType::eScalar;
    }

    auto Node::IsSequence() const -> bool {
        return Type() == NodeType::eSequence;
    }

    auto Node::IsMap() const -> bool {
        return Type() == NodeType::eMap;
    }

    auto Node::Scalar() const -> const std::string & {
        return IsScalar() ? GetValue()->mScalar : kNoText;
    }

    auto Node::SetScalar( const std::string_view text ) -> void {
        auto &cell{ EnsureCell() };
        cell.Define();
        cell.mValue->Clear();
        cell.mValue->mType = NodeType::eScalar;
        cell.mValue->mScalar = text;
    }

    auto Node::TakeContents( const Node &other ) -> void {
        auto &cell{ EnsureCell() };
        const auto contents{ other.EnsureCell().mValue };

        if ( contents->mIsDefined ) {
            cell.Define();
        }

        *cell.mValue = *contents;
    }

    auto Node::BecomeContainer( const NodeType type ) -> Value & {
        auto &value{ *EnsureCell().mValue };

        if ( value.mType == NodeType::eUndefined || value.mType == NodeType::eNull ) {
            value.mType = type;
        }

        if ( value.mType != type ) {
            throw Exception{ type == NodeType::eMap ? "Only a map has values by name." : "Only a sequence can be appended to." };
        }

        return value;
    }

    auto Node::push_back( const Node &value ) -> void {
        value.EnsureCell();
        BecomeContainer( NodeType::eSequence ).mSequence.push_back( value.mCell );
        Cell::AddHolder( value.mCell, mCell );
    }

    auto Node::Find( const std::string_view key ) const -> Node {
        if ( IsMap() ) {
            for ( const auto &[name, cell]: GetValue()->mMap ) {
                if ( name == key ) {
                    return Node{ cell };
                }
            }
        }

        return MakeUndefined();
    }

    auto Node::FindOrAdd( const std::string_view key ) -> Node {
        // A sequence has no names, and stays what it is.
        if ( IsSequence() ) {
            return MakeUndefined();
        }

        auto &value{ BecomeContainer( NodeType::eMap ) };

        for ( const auto &[name, cell]: value.mMap ) {
            if ( name == key ) {
                return Node{ cell };
            }
        }

        // In its place from now on, but nobody sees it before it has a value.
        const Node added{ NodeType::eUndefined };
        value.mMap.push_back( { std::string{ key }, added.mCell } );
        Cell::AddHolder( added.mCell, mCell );
        return added;
    }

    auto Node::FindPlace( const usize place ) const -> Node {
        return IsSequence() && place < GetValue()->mSequence.size() ? Node{ GetValue()->mSequence[place] } : MakeUndefined();
    }

    auto Node::Remove( const std::string_view key ) -> bool {
        if ( !IsMap() ) {
            return false;
        }

        auto &entries{ mCell->mValue->mMap };
        const auto found{ std::find_if( entries.begin(), entries.end(), [&]( const auto &entry ) { return entry.first == key; } ) };

        if ( found == entries.end() ) {
            return false;
        }

        entries.erase( found );
        return true;
    }

    auto Node::size() const -> usize {
        if ( IsMap() ) {
            const auto &entries{ GetValue()->mMap };
            return static_cast<usize>( std::count_if( entries.begin(), entries.end(), []( const auto &entry ) { return entry.second->mValue->mIsDefined; } ) );
        }

        if ( !IsSequence() ) {
            return 0;
        }

        auto &value{ *mCell->mValue };

        while ( value.mDefinedCount < value.mSequence.size() && value.mSequence[value.mDefinedCount]->mValue->mIsDefined ) {
            ++value.mDefinedCount;
        }

        return value.mDefinedCount;
    }

    auto Node::ReadBinary( Binary &value ) const -> bool {
        if ( !IsScalar() ) {
            return false;
        }

        auto bytes{ DecodeBase64( Scalar() ) };

        if ( bytes.empty() && !Scalar().empty() ) {
            return false;
        }

        value = Binary{ std::move( bytes ) };
        return true;
    }

    auto Node::ThrowUnexpected() const -> void {
        static constexpr cstr kFound[]{ "nothing", "an empty value", "text", "a sequence", "a map" };
        auto message{ std::string{ "A value isn't what was expected: there is " } + kFound[static_cast<usize>( Type() )] };
        throw Exception{ IsScalar() ? message + " '" + Scalar() + "'." : message + "." };
    }

    auto Node::begin() const -> Iterator {
        return Iterator{ IsMap() || IsSequence() ? mCell : nullptr, 0 };
    }

    auto Node::end() const -> Iterator {
        return Iterator{};
    }

    Node::Iterator::Iterator( eastl::shared_ptr<Cell> cell, const usize place )
        : mCell{ eastl::move( cell ) },
          mPlace{ place } {
        Settle();
    }

    auto Node::Iterator::Settle() -> void {
        if ( !mCell ) {
            return;
        }

        const auto &value{ *mCell->mValue };
        const bool isMap{ value.mType == NodeType::eMap };
        const auto count{ isMap ? value.mMap.size() : value.mSequence.size() };

        while ( mPlace < count && !( isMap ? value.mMap[mPlace].second : value.mSequence[mPlace] )->mValue->mIsDefined ) {
            ++mPlace;
        }

        // As the end.
        if ( mPlace >= count ) {
            mCell = nullptr;
            mPlace = 0;
            return;
        }

        if ( isMap ) {
            mEntry.first = EntryKey{ value.mMap[mPlace].first };
            mEntry.second.mCell = value.mMap[mPlace].second;
        }
        else {
            mEntry.mCell = value.mSequence[mPlace];
        }
    }

    auto Node::Iterator::operator*() const -> const Entry & {
        return mEntry;
    }

    auto Node::Iterator::operator->() const -> const Entry * {
        return &mEntry;
    }

    auto Node::Iterator::operator++() -> Iterator & {
        ++mPlace;
        Settle();
        return *this;
    }

    auto Node::Iterator::operator++( int ) -> Iterator {
        auto before{ *this };
        ++*this;
        return before;
    }

    auto Node::Iterator::operator==( const Iterator &other ) const -> bool {
        return mCell == other.mCell && mPlace == other.mPlace;
    }

    EntryKey::EntryKey( std::string text )
        : mText{ std::move( text ) } {
    }

    auto EntryKey::Scalar() const -> const std::string & {
        return mText;
    }

    auto Clone( const Node &node ) -> Node {
        const auto *value{ node.GetValue() };

        if ( !value ) {
            return Node{};
        }

        Node copy{ node.Type() };
        auto &contents{ *copy.mCell->mValue };
        contents.mStyle = value->mStyle;
        contents.mTag = value->mTag;
        contents.mScalar = value->mScalar;

        for ( const auto &entry: value->mSequence ) {
            if ( entry->mValue->mIsDefined ) {
                contents.mSequence.push_back( Clone( Node{ entry } ).mCell );
            }
        }

        for ( const auto &[key, entry]: value->mMap ) {
            if ( entry->mValue->mIsDefined ) {
                contents.mMap.push_back( { key, Clone( Node{ entry } ).mCell } );
            }
        }

        return copy;
    }

    // [Writing]
    // The writer itself is in YamlEmitter.cc.

    auto Emitter::Write( const Node &node ) -> Emitter & {
        const auto *value{ node.GetValue() };

        // One that never got a value isn't written at all.
        if ( !value || !node.IsDefined() ) {
            return *this;
        }

        if ( node.IsNull() ) {
            return Write( Token::eNull );
        }

        if ( !value->mTag.empty() ) {
            WriteTag( value->mTag );
        }

        if ( node.IsScalar() ) {
            return Write( std::string_view{ value->mScalar } );
        }

        if ( value->mStyle != NodeStyle::eDefault ) {
            mIsFlowAsked = value->mStyle == NodeStyle::eFlow;
        }

        Begin( node.IsMap() );

        for ( const auto &entry: value->mSequence ) {
            Write( Node{ entry } );
        }

        for ( const auto &[key, entry]: value->mMap ) {
            if ( entry->mValue->mIsDefined ) {
                Write( std::string_view{ key } );
                Write( Node{ entry } );
            }
        }

        End( node.IsMap() );
        return *this;
    }

    // [Reading]

    /** Makes nodes of rapidyaml's tree. */
    struct DocumentReader {
        const ryml::Tree &mTree;

        /** Values with an anchor, to be used again by its name. */
        eastl::vector<eastl::pair<ryml::csubstr, Node>> mAnchors{};

        static auto ToView( const ryml::csubstr text ) -> std::string_view {
            return { text.str, text.len };
        }

        static auto IsNullText( const std::string_view text ) -> bool {
            return text.empty() || text == "~" || text == "null" || text == "Null" || text == "NULL";
        }

        /** Short tags of YAML's own types stand for longer ones. */
        static auto ToTag( const std::string_view tag ) -> std::string {
            if ( tag.starts_with( "!!" ) ) {
                return "tag:yaml.org,2002:" + std::string{ tag.substr( 2 ) };
            }

            return std::string{ tag.starts_with( "!<" ) && tag.ends_with( '>' ) ? tag.substr( 2, tag.size() - 3 ) : tag };
        }

        MKT_NODISCARD auto FindAnchor( const ryml::csubstr name ) const -> Node {
            // The newest one of this name counts.
            for ( auto index{ mAnchors.size() }; index-- > 0; ) {
                if ( mAnchors[index].first == name ) {
                    return mAnchors[index].second;
                }
            }

            throw Exception{ "Nothing is called '" + std::string{ ToView( name ) } + "', which is used with a star." };
        }

        MKT_NODISCARD auto ReadKey( const ryml::id_type id ) const -> std::string {
            return std::string{ mTree.is_key_ref( id ) ? std::string_view{ FindAnchor( mTree.key_ref( id ) ).Scalar() } : ToView( mTree.key( id ) ) };
        }

        MKT_NODISCARD auto Read( const ryml::id_type id ) -> Node {
            if ( mTree.is_val_ref( id ) ) {
                return FindAnchor( mTree.val_ref( id ) );
            }

            const bool isMap{ mTree.is_map( id ) };
            const bool isContainer{ isMap || mTree.is_seq( id ) };
            const auto type{ mTree.type( id ) };
            Node node{ isMap ? NodeType::eMap : isContainer ? NodeType::eSequence : NodeType::eScalar };
            auto &value{ *node.mCell->mValue };

            // Before its contents: they can't use it, but what follows can.
            if ( mTree.has_val_anchor( id ) ) {
                mAnchors.push_back( { mTree.val_anchor( id ), node } );
            }

            if ( mTree.has_val_tag( id ) ) {
                value.mTag = ToTag( ToView( mTree.val_tag( id ) ) );
            }

            if ( !isContainer ) {
                const auto text{ mTree.has_val( id ) ? ToView( mTree.val( id ) ) : std::string_view{} };

                if ( value.mTag.empty() && !type.is_val_quoted() && IsNullText( text ) ) {
                    value.mType = NodeType::eNull;
                }
                else {
                    value.mScalar = text;
                }

                return node;
            }

            value.mStyle = type.is_flow() ? NodeStyle::eFlow : NodeStyle::eBlock;

            if ( isMap ) {
                value.mMap.reserve( mTree.num_children( id ) );
            }
            else {
                value.mSequence.reserve( mTree.num_children( id ) );
            }

            for ( auto child{ mTree.first_child( id ) }; child != ryml::NONE; child = mTree.next_sibling( child ) ) {
                if ( isMap ) {
                    value.mMap.push_back( { ReadKey( child ), Read( child ).mCell } );
                }
                else {
                    value.mSequence.push_back( Read( child ).mCell );
                }
            }

            return node;
        }
    };

    static auto ToText( const ryml::csubstr text ) -> std::string {
        return { text.str, text.len };
    }

    // rapidyaml reports through functions that must not return.
    static auto MakeCallbacks() -> ryml::Callbacks {
        ryml::Callbacks callbacks{};

        callbacks.set_error_basic( []( const ryml::csubstr message, const ryml::ErrorDataBasic &, void * ) {
            throw Exception{ ToText( message ) };
        } );
        callbacks.set_error_parse( []( const ryml::csubstr message, const ryml::ErrorDataParse &error, void * ) {
            throw Exception{ "Line " + std::to_string( error.ymlloc.line + 1 ) + ", column " + std::to_string( error.ymlloc.col + 1 ) + ": " + ToText( message ) };
        } );
        callbacks.set_error_visit( []( const ryml::csubstr message, const ryml::ErrorDataVisit &, void * ) {
            throw Exception{ ToText( message ) };
        } );

        return callbacks;
    }

    // [Scalars]

    static auto IsSpace( const char letter ) -> bool {
        return letter == ' ' || letter == '\t' || letter == '\n' || letter == '\r';
    }

    static auto TrimEnd( std::string_view text ) -> std::string_view {
        while ( !text.empty() && IsSpace( text.back() ) ) {
            text.remove_suffix( 1 );
        }

        return text;
    }

    auto ParseScalar( const std::string_view text, bool &value ) -> bool {
        static constexpr std::string_view kYes[]{ "true", "yes", "on", "y" };
        static constexpr std::string_view kNo[]{ "false", "no", "off", "n" };

        // All small, all large, or only the first one large.
        const auto isLarge{ []( const char letter ) { return letter >= 'A' && letter <= 'Z'; } };
        const auto largeCount{ static_cast<usize>( std::count_if( text.begin(), text.end(), isLarge ) ) };

        if ( text.empty() || ( largeCount != 0 && largeCount != text.size() && !( largeCount == 1 && isLarge( text.front() ) ) ) ) {
            return false;
        }

        std::string word{ text };
        std::transform( word.begin(), word.end(), word.begin(), [&]( const char letter ) { return isLarge( letter ) ? static_cast<char>( letter - 'A' + 'a' ) : letter; } );
        value = std::find( std::begin( kYes ), std::end( kYes ), word ) != std::end( kYes );
        return value || std::find( std::begin( kNo ), std::end( kNo ), word ) != std::end( kNo );
    }

    template<std::floating_point T>
    static auto ParseFloat( const std::string_view all, T &value ) -> bool {
        auto text{ TrimEnd( all ) };

        for ( const auto name: { ".inf", ".Inf", ".INF", "+.inf", "+.Inf", "+.INF" } ) {
            if ( text == name ) {
                value = std::numeric_limits<T>::infinity();
                return true;
            }
        }

        for ( const auto name: { "-.inf", "-.Inf", "-.INF" } ) {
            if ( text == name ) {
                value = -std::numeric_limits<T>::infinity();
                return true;
            }
        }

        for ( const auto name: { ".nan", ".NaN", ".NAN" } ) {
            if ( text == name ) {
                value = std::numeric_limits<T>::quiet_NaN();
                return true;
            }
        }

        if ( text.starts_with( '+' ) && !text.starts_with( "+-" ) ) {
            text.remove_prefix( 1 );
        }

        // from_chars would take words like "inf" and "nan" as well.
        const auto first{ text.starts_with( '-' ) ? text.substr( 1 ) : text };

        if ( first.empty() || ( first.front() != '.' && ( first.front() < '0' || first.front() > '9' ) ) ) {
            return false;
        }

        const auto *end{ text.data() + text.size() };
        const auto [read, error]{ std::from_chars( text.data(), end, value ) };

        if ( read != end ) {
            return false;
        }

        // Too small is as good as nothing, too large is an error.
        if ( error == std::errc::result_out_of_range ) {
            f64 wide{};

            if ( std::from_chars( text.data(), end, wide ).ec == std::errc{} && std::abs( wide ) < 1.0 ) {
                value = static_cast<T>( wide );
                return true;
            }
        }

        return error == std::errc{};
    }

    auto ParseScalar( const std::string_view text, f32 &value ) -> bool {
        return ParseFloat( text, value );
    }

    auto ParseScalar( const std::string_view text, f64 &value ) -> bool {
        return ParseFloat( text, value );
    }

    auto ParseUnsigned( const std::string_view all, unsigned long long &value ) -> bool {
        auto text{ TrimEnd( all ) };
        int base{ 10 };

        if ( text.starts_with( '+' ) ) {
            text.remove_prefix( 1 );
        }

        if ( text.starts_with( "0x" ) || text.starts_with( "0X" ) ) {
            text.remove_prefix( 2 );
            base = 16;
        }
        else if ( text.size() > 1 && text.front() == '0' ) {
            text.remove_prefix( 1 );
            base = 8;
        }

        const auto *end{ text.data() + text.size() };
        const auto [read, error]{ std::from_chars( text.data(), end, value, base ) };
        return error == std::errc{} && read == end;
    }

    auto ParseSigned( const std::string_view text, long long &value ) -> bool {
        const bool isNegative{ text.starts_with( '-' ) };
        const auto digits{ isNegative ? text.substr( 1 ) : text };
        const auto largest{ static_cast<unsigned long long>( std::numeric_limits<long long>::max() ) + ( isNegative ? 1u : 0u ) };
        unsigned long long number{};

        if ( ( isNegative && digits.starts_with( '+' ) ) || !ParseUnsigned( digits, number ) || number > largest ) {
            return false;
        }

        value = static_cast<long long>( isNegative ? 0ull - number : number );
        return true;
    }

    // Up to as many digits as a type can need they are written out, with an exponent beyond that.
    template<std::floating_point T>
    static auto FormatFloat( const T value ) -> std::string {
        static constexpr int kLeastExponent{ -5 };
        static constexpr int kMostExponent{ std::numeric_limits<T>::max_digits10 };
        static constexpr usize kLongest{ 64 };

        if ( std::isnan( value ) ) {
            return ".nan";
        }

        if ( std::isinf( value ) ) {
            return value < T{} ? "-.inf" : ".inf";
        }

        char buffer[kLongest]{};
        const auto end{ std::to_chars( buffer, buffer + kLongest, value, std::chars_format::scientific ).ptr };
        std::string_view text{ buffer, static_cast<usize>( end - buffer ) };
        std::string result{};

        if ( text.starts_with( '-' ) ) {
            result = "-";
            text.remove_prefix( 1 );
        }

        if ( value == T{} ) {
            return result + "0";
        }

        // As in "1.25e-07".
        const auto split{ text.find( 'e' ) };
        std::string digits{ text.substr( 0, split ) };
        std::erase( digits, '.' );
        const auto power{ text.substr( split + 2 ) };
        int exponent{};
        std::from_chars( power.data(), power.data() + power.size(), exponent );
        exponent = text[split + 1] == '-' ? -exponent : exponent;

        if ( exponent >= kMostExponent || exponent <= kLeastExponent ) {
            result += digits.substr( 0, 1 );

            if ( digits.size() > 1 ) {
                result += "." + digits.substr( 1 );
            }

            return result + std::string{ text.substr( split ) };
        }

        if ( exponent < 0 ) {
            return result + "0." + std::string( static_cast<usize>( -exponent - 1 ), '0' ) + digits;
        }

        const auto whole{ static_cast<usize>( exponent ) + 1 };

        if ( digits.size() <= whole ) {
            return result + digits + std::string( whole - digits.size(), '0' );
        }

        return result + digits.substr( 0, whole ) + "." + digits.substr( whole );
    }

    auto FormatScalar( const f32 value ) -> std::string {
        return FormatFloat( value );
    }

    auto FormatScalar( const f64 value ) -> std::string {
        return FormatFloat( value );
    }

    // [Bytes]

    static constexpr std::string_view kBase64{ "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };
    static constexpr u8 kNoLetter{ 255 };

    // The place of each letter in kBase64. The mark for missing bytes counts as nothing.
    static constexpr auto kPlaces{ [] {
        std::array<u8, 256> places{};
        places.fill( kNoLetter );
        places['='] = 0;

        for ( usize place{}; place < kBase64.size(); ++place ) {
            places[static_cast<unsigned char>( kBase64[place] )] = static_cast<u8>( place );
        }

        return places;
    }() };

    Binary::Binary( const unsigned char *data, const usize size )
        : mView{ data },
          mViewSize{ size } {
    }

    Binary::Binary( std::vector<unsigned char> bytes )
        : mBytes{ std::move( bytes ) } {
    }

    auto Binary::data() const -> const unsigned char * {
        return mView ? mView : mBytes.data();
    }

    auto Binary::size() const -> usize {
        return mView ? mViewSize : mBytes.size();
    }

    auto EncodeBase64( const unsigned char *data, const usize size ) -> std::string {
        std::string text{};
        text.reserve( ( size + 2 ) / 3 * 4 );

        // Three bytes are four letters. What is missing at the end is marked.
        for ( usize index{}; index < size; index += 3 ) {
            const auto count{ std::min<usize>( size - index, 3 ) };
            u32 bits{};

            for ( usize byte{}; byte < 3; ++byte ) {
                bits = bits << 8 | ( byte < count ? data[index + byte] : 0u );
            }

            for ( usize letter{}; letter < 4; ++letter ) {
                text += letter <= count ? kBase64[bits >> ( 18 - letter * 6 ) & 63] : '=';
            }
        }

        return text;
    }

    auto DecodeBase64( const std::string_view text ) -> std::vector<unsigned char> {
        std::vector<unsigned char> bytes{};
        bytes.reserve( text.size() / 4 * 3 );
        u32 bits{};
        usize letters{};
        usize padding{};

        for ( const auto letter: text ) {
            if ( IsSpace( letter ) ) {
                continue;
            }

            const auto place{ kPlaces[static_cast<unsigned char>( letter )] };

            if ( place == kNoLetter ) {
                return {};
            }

            padding += letter == '=' ? 1 : 0;
            bits = bits << 6 | place;

            if ( ++letters % 4 != 0 ) {
                continue;
            }

            for ( usize byte{}; byte < 3 && byte + padding < 3; ++byte ) {
                bytes.push_back( static_cast<unsigned char>( bits >> ( 16 - byte * 8 ) & 255 ) );
            }

            bits = 0;
            padding = 0;
        }

        return bytes;
    }
}// namespace mikoto::yaml

namespace mikoto::core {

    /** Every line break as one character, whoever wrote the file. */
    static auto UnifyLineBreaks( const std::string_view text ) -> std::string {
        std::string result{};
        result.reserve( text.size() );

        for ( usize place{}; place < text.size(); ++place ) {
            if ( text[place] != '\r' ) {
                result += text[place];
            }
            else if ( place + 1 == text.size() || text[place + 1] != '\n' ) {
                result += '\n';
            }
        }

        return result;
    }

    auto YamlParser::Parse( const std::string_view text ) -> yaml::Node {
        MKT_BEGIN_PROFILER();

        if ( text.find( '\r' ) != std::string_view::npos ) {
            return Parse( std::string_view{ UnifyLineBreaks( text ) } );
        }

        static const auto kCallbacks{ yaml::MakeCallbacks() };
        ryml::Tree tree{ kCallbacks };
        ryml::EventHandlerTree handler{ kCallbacks };
        ryml::Parser parser{ &handler };
        ryml::parse_in_arena( &parser, ryml::csubstr{ text.data(), text.size() }, &tree );

        if ( tree.empty() ) {
            return yaml::Node{};
        }

        const auto root{ tree.is_stream( tree.root_id() ) ? tree.first_child( tree.root_id() ) : tree.root_id() };

        if ( root == ryml::NONE || tree.type( root ).is_notype() ) {
            return yaml::Node{};
        }

        return yaml::DocumentReader{ .mTree = tree }.Read( root );
    }

    auto YamlParser::ParseFile( const std::filesystem::path &path ) -> yaml::Node {
        std::ifstream file{ path, std::ios::binary };

        if ( !file ) {
            throw yaml::Exception{ "A file can't be opened: " + path.string() };
        }

        return Parse( std::string{ std::istreambuf_iterator<char>{ file }, {} } );
    }

    auto YamlParser::Write( const yaml::Node &node ) -> std::string {
        MKT_BEGIN_PROFILER();
        yaml::Emitter emitter{};
        emitter.Write( node );
        return { emitter.c_str(), emitter.size() };
    }
}// namespace mikoto::core
