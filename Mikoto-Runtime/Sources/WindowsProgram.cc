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
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <Core/Exception.hh>
#include <Core/Types.hh>

#include <Application/WindowsProgram.hh>

namespace mikoto::runtime {

    using namespace core;

    // ---------------------------------------------------------------- Numbers of the format

    static constexpr usize kHeaderPlace{ 0x3C };
    static constexpr u32 kSignature{ 0x00004550 }; // "PE", 0, 0
    static constexpr u16 kIs64Bit{ 0x020B };

    // From the signature on.
    static constexpr usize kSectionCountPlace{ 6 };
    static constexpr usize kOptionalSizePlace{ 20 };
    static constexpr usize kOptionalPlace{ 24 };

    // Into the optional header.
    static constexpr usize kSectionAlignmentPlace{ 32 };
    static constexpr usize kFileAlignmentPlace{ 36 };
    static constexpr usize kImageSizePlace{ 56 };
    static constexpr usize kHeadersSizePlace{ 60 };
    static constexpr usize kCheckSumPlace{ 64 };
    static constexpr usize kSubsystemPlace{ 68 };
    static constexpr usize kResourcesPlace{ 112 + 2 * 8 };

    static constexpr u16 kConsole{ 3 };
    static constexpr u16 kWindowed{ 2 };

    static constexpr usize kSectionBytes{ 40 };
    static constexpr u32 kSectionIsReadData{ 0x40000040 };
    static constexpr std::string_view kSectionName{ ".rsrc2" };

    static constexpr u32 kIsFolderOrName{ 0x80000000 };
    static constexpr usize kFolderBytes{ 16 };
    static constexpr usize kEntryBytes{ 8 };

    static constexpr u32 kIconType{ 3 };
    static constexpr u32 kIconGroupType{ 14 };
    static constexpr u32 kVersionType{ 16 };
    static constexpr u32 kEnglish{ 0x0409 };
    static constexpr u32 kUnicode{ 1200 };

    using Bytes = std::vector<ubyte>;

    template<typename Value>
    static auto Read( const Bytes &bytes, const usize place ) -> Value {
        if ( place + sizeof( Value ) > bytes.size() ) {
            MKT_THROW_RUNTIME_ERROR( "The player for Windows is damaged." );
        }

        Value value{};
        std::memcpy( &value, bytes.data() + place, sizeof( value ) );
        return value;
    }

    template<typename Value>
    static auto Write( Bytes &bytes, const usize place, const Value value ) -> void {
        std::memcpy( bytes.data() + place, &value, sizeof( value ) );
    }

    template<typename Value>
    static auto Append( Bytes &bytes, const Value value ) -> void {
        const auto place{ bytes.size() };
        bytes.resize( place + sizeof( value ) );
        Write( bytes, place, value );
    }

    static auto AlignUp( const usize value, const usize step ) -> usize {
        return ( value + step - 1 ) / step * step;
    }

    static auto PadTo( Bytes &bytes, const usize step ) -> void {
        bytes.resize( AlignUp( bytes.size(), step ) );
    }

    static auto ReadProgram( const std::filesystem::path &program ) -> Bytes {
        std::ifstream file{ program, std::ios::binary };
        return { std::istreambuf_iterator<char>{ file }, {} };
    }

    // ---------------------------------------------------------------- Resources

    // A number, or a name that sorts before all numbers.
    struct ResourceName {
        std::u16string mText{};
        u32 mNumber{};

        auto operator<( const ResourceName &other ) const -> bool {
            if ( mText.empty() != other.mText.empty() ) {
                return !mText.empty();
            }

            return mText.empty() ? mNumber < other.mNumber : mText < other.mText;
        }
    };

    struct ResourceData {
        Bytes mBytes{};
        u32 mCodePage{};
    };

    // By type, name and language.
    using Languages = std::map<u32, ResourceData>;
    using Names = std::map<ResourceName, Languages>;
    using Resources = std::map<ResourceName, Names>;

    class ProgramFile {
    public:
        explicit ProgramFile( const std::filesystem::path &program )
            : mBytes{ ReadProgram( program ) } {
            mHeader = Read<u32>( mBytes, kHeaderPlace );

            if ( Read<u32>( mBytes, mHeader ) != kSignature || Read<u16>( mBytes, mHeader + kOptionalPlace ) != kIs64Bit ) {
                MKT_THROW_RUNTIME_ERROR( "The player for Windows isn't a 64-bit program." );
            }

            mOptional = mHeader + kOptionalPlace;
            mSections = mOptional + Read<u16>( mBytes, mHeader + kOptionalSizePlace );
            mSectionCount = Read<u16>( mBytes, mHeader + kSectionCountPlace );
        }

        auto ReadResources() const -> Resources {
            Resources resources{};
            const auto address{ Read<u32>( mBytes, mOptional + kResourcesPlace ) };

            if ( address == 0 ) {
                return resources;
            }

            const auto start{ FindPlace( address ) };

            VisitFolder( start, 0, [&]( const ResourceName &type, const u32 types ) {
                VisitFolder( start, types, [&]( const ResourceName &name, const u32 names ) {
                    VisitFolder( start, names, [&]( const ResourceName &language, const u32 place ) {
                        const auto entry{ start + place };
                        const auto from{ FindPlace( Read<u32>( mBytes, entry ) ) };
                        const auto size{ Read<u32>( mBytes, entry + 4 ) };

                        if ( from + size > mBytes.size() ) {
                            MKT_THROW_RUNTIME_ERROR( "The player for Windows is damaged." );
                        }

                        resources[type][name][language.mNumber] = {
                            .mBytes = { mBytes.begin() + static_cast<std::ptrdiff_t>( from ), mBytes.begin() + static_cast<std::ptrdiff_t>( from + size ) },
                            .mCodePage = Read<u32>( mBytes, entry + 8 ),
                        };
                    } );
                } );
            } );

            return resources;
        }

        auto WriteResources( const Resources &resources ) -> void {
            const auto header{ mSections + mSectionCount * kSectionBytes };

            if ( header + kSectionBytes > Read<u32>( mBytes, mOptional + kHeadersSizePlace ) ) {
                MKT_THROW_RUNTIME_ERROR( "The player for Windows has no room for an icon." );
            }

            usize end{};

            for ( usize section{}; section < mSectionCount; ++section ) {
                const auto place{ mSections + section * kSectionBytes };
                end = std::max<usize>( end, Read<u32>( mBytes, place + 12 ) + std::max( Read<u32>( mBytes, place + 8 ), Read<u32>( mBytes, place + 16 ) ) );
            }

            const auto fileStep{ Read<u32>( mBytes, mOptional + kFileAlignmentPlace ) };
            const auto memoryStep{ Read<u32>( mBytes, mOptional + kSectionAlignmentPlace ) };
            const auto address{ static_cast<u32>( AlignUp( end, memoryStep ) ) };
            auto section{ MakeSection( resources, address ) };
            const auto size{ static_cast<u32>( section.size() ) };

            PadTo( section, fileStep );
            PadTo( mBytes, fileStep );

            std::memset( mBytes.data() + header, 0, kSectionBytes );
            std::memcpy( mBytes.data() + header, kSectionName.data(), kSectionName.size() );
            Write( mBytes, header + 8, size );
            Write( mBytes, header + 12, address );
            Write( mBytes, header + 16, static_cast<u32>( section.size() ) );
            Write( mBytes, header + 20, static_cast<u32>( mBytes.size() ) );
            Write( mBytes, header + 36, kSectionIsReadData );

            Write( mBytes, mHeader + kSectionCountPlace, static_cast<u16>( mSectionCount + 1 ) );
            Write( mBytes, mOptional + kImageSizePlace, static_cast<u32>( AlignUp( address + size, memoryStep ) ) );
            Write( mBytes, mOptional + kCheckSumPlace, u32{} ); // only drivers need one
            Write( mBytes, mOptional + kResourcesPlace, address );
            Write( mBytes, mOptional + kResourcesPlace + 4, size );

            mBytes.insert( mBytes.end(), section.begin(), section.end() );
        }

        auto Save( const std::filesystem::path &program ) const -> void {
            std::ofstream file{ program, std::ios::binary | std::ios::trunc };
            file.write( reinterpret_cast<const char *>( mBytes.data() ), static_cast<std::streamsize>( mBytes.size() ) );

            if ( !file ) {
                MKT_THROW_RUNTIME_ERROR( "The program for Windows can't be written." );
            }
        }

    private:
        // Where in the file something is that has this address once the program runs.
        auto FindPlace( const u32 address ) const -> usize {
            for ( usize section{}; section < mSectionCount; ++section ) {
                const auto place{ mSections + section * kSectionBytes };
                const auto start{ Read<u32>( mBytes, place + 12 ) };

                if ( address >= start && address - start < Read<u32>( mBytes, place + 16 ) ) {
                    return Read<u32>( mBytes, place + 20 ) + ( address - start );
                }
            }

            MKT_THROW_RUNTIME_ERROR( "The player for Windows is damaged." );
        }

        template<typename Visitor>
        auto VisitFolder( const usize start, const u32 folder, const Visitor &visit ) const -> void {
            const auto place{ start + folder };
            const usize count{ static_cast<usize>( Read<u16>( mBytes, place + 12 ) ) + Read<u16>( mBytes, place + 14 ) };

            for ( usize entry{}; entry < count; ++entry ) {
                const auto name{ Read<u32>( mBytes, place + kFolderBytes + entry * kEntryBytes ) };
                const auto inside{ Read<u32>( mBytes, place + kFolderBytes + entry * kEntryBytes + 4 ) };
                ResourceName key{ .mNumber = name };

                if ( ( name & kIsFolderOrName ) != 0 ) {
                    const auto text{ start + ( name & ~kIsFolderOrName ) };
                    key.mNumber = 0;

                    for ( usize index{}; index < Read<u16>( mBytes, text ); ++index ) {
                        key.mText += static_cast<char16_t>( Read<u16>( mBytes, text + 2 + index * 2 ) );
                    }
                }

                visit( key, inside & ~kIsFolderOrName );
            }
        }

        // All folders, then the names, then what describes the data, then the data.
        static auto MakeSection( const Resources &resources, const u32 address ) -> Bytes {
            usize folders{ kFolderBytes + resources.size() * kEntryBytes };
            usize dataCount{};
            usize texts{};
            const auto getTextBytes{ []( const ResourceName &name ) { return name.mText.empty() ? 0 : 2 + name.mText.size() * 2; } };

            for ( const auto &[type, names]: resources ) {
                folders += kFolderBytes + names.size() * kEntryBytes;
                texts += getTextBytes( type );

                for ( const auto &[name, languages]: names ) {
                    folders += kFolderBytes + languages.size() * kEntryBytes;
                    texts += getTextBytes( name );
                    dataCount += languages.size();
                }
            }

            static constexpr usize kDataEntryBytes{ 16 };
            static constexpr usize kDataStep{ 8 };

            Bytes bytes( folders );
            usize nextFolder{};
            const auto dataEntries{ AlignUp( folders + texts, kDataStep ) };
            bytes.reserve( dataEntries );

            const auto startFolder{ [&]( const auto &entries ) {
                const auto place{ nextFolder };
                nextFolder += kFolderBytes + entries.size() * kEntryBytes;
                u16 named{};

                if constexpr ( requires { entries.begin()->first.mText; } ) {
                    named = static_cast<u16>( std::count_if( entries.begin(), entries.end(), []( const auto &entry ) { return !entry.first.mText.empty(); } ) );
                }

                Write( bytes, place + 12, named );
                Write( bytes, place + 14, static_cast<u16>( entries.size() - named ) );
                return place;
            } };
            const auto writeName{ [&]( const usize place, const ResourceName &name ) {
                if ( name.mText.empty() ) {
                    Write( bytes, place, name.mNumber );
                    return;
                }

                Write( bytes, place, static_cast<u32>( bytes.size() ) | kIsFolderOrName );
                Append( bytes, static_cast<u16>( name.mText.size() ) );

                for ( const auto character: name.mText ) {
                    Append( bytes, static_cast<u16>( character ) );
                }
            } };

            std::vector<const ResourceData *> data{};
            auto typeEntry{ startFolder( resources ) + kFolderBytes };

            for ( const auto &[type, names]: resources ) {
                const auto namesFolder{ startFolder( names ) };
                auto nameEntry{ namesFolder + kFolderBytes };
                writeName( typeEntry, type );
                Write( bytes, typeEntry + 4, static_cast<u32>( namesFolder ) | kIsFolderOrName );
                typeEntry += kEntryBytes;

                for ( const auto &[name, languages]: names ) {
                    const auto languagesFolder{ startFolder( languages ) };
                    auto languageEntry{ languagesFolder + kFolderBytes };
                    writeName( nameEntry, name );
                    Write( bytes, nameEntry + 4, static_cast<u32>( languagesFolder ) | kIsFolderOrName );
                    nameEntry += kEntryBytes;

                    for ( const auto &[language, resource]: languages ) {
                        Write( bytes, languageEntry, language );
                        Write( bytes, languageEntry + 4, static_cast<u32>( dataEntries + data.size() * kDataEntryBytes ) );
                        data.push_back( &resource );
                        languageEntry += kEntryBytes;
                    }
                }
            }

            bytes.resize( dataEntries + dataCount * kDataEntryBytes );

            for ( usize index{}; index < data.size(); ++index ) {
                PadTo( bytes, kDataStep );
                const auto entry{ dataEntries + index * kDataEntryBytes };
                Write( bytes, entry, address + static_cast<u32>( bytes.size() ) );
                Write( bytes, entry + 4, static_cast<u32>( data[index]->mBytes.size() ) );
                Write( bytes, entry + 8, data[index]->mCodePage );
                bytes.insert( bytes.end(), data[index]->mBytes.begin(), data[index]->mBytes.end() );
            }

            return bytes;
        }

    private:
        Bytes mBytes{};
        usize mHeader{};
        usize mOptional{};
        usize mSections{};
        usize mSectionCount{};
    };

    // ---------------------------------------------------------------- Icon

    // As in an .ico file: the largest as PNG, the others as the lower half of a bitmap, from the bottom up, whose upper
    // half says for programs of the past which pixels to leave out.
    static auto MakeIconData( const IconPicture &picture ) -> Bytes {
        static constexpr u32 kPngFrom{ 256 };
        static constexpr u32 kChannels{ 4 };

        if ( picture.mSize >= kPngFrom ) {
            const auto png{ MakePng( picture ) };
            return { png.begin(), png.end() };
        }

        const auto maskRow{ static_cast<u32>( AlignUp( ( picture.mSize + 7 ) / 8, 4 ) ) };
        Bytes bytes{};
        Append( bytes, u32{ 40 } );
        Append( bytes, picture.mSize );
        Append( bytes, picture.mSize * 2 );
        Append( bytes, u16{ 1 } );
        Append( bytes, u16{ 32 } );
        Append( bytes, u32{} );
        Append( bytes, picture.mSize * ( picture.mSize * kChannels + maskRow ) );
        bytes.resize( 40 );

        for ( u32 row{ picture.mSize }; row-- > 0; ) {
            for ( u32 column{}; column < picture.mSize; ++column ) {
                const auto *pixel{ picture.mPixels.data() + ( static_cast<usize>( row ) * picture.mSize + column ) * kChannels };
                bytes.insert( bytes.end(), { pixel[2], pixel[1], pixel[0], pixel[3] } );
            }
        }

        bytes.resize( bytes.size() + static_cast<usize>( picture.mSize ) * maskRow );
        return bytes;
    }

    static auto AddIcon( Resources &resources, const eastl::vector<IconPicture> &pictures ) -> void {
        resources.erase( ResourceName{ .mNumber = kIconType } );
        resources.erase( ResourceName{ .mNumber = kIconGroupType } );

        Bytes group{};
        Append( group, u16{} );
        Append( group, u16{ 1 } );
        Append( group, static_cast<u16>( pictures.size() ) );

        for ( u32 index{}; index < pictures.size(); ++index ) {
            const auto number{ index + 1 };
            auto data{ MakeIconData( pictures[index] ) };

            // A size of 256 is written as 0.
            group.push_back( static_cast<ubyte>( pictures[index].mSize ) );
            group.push_back( static_cast<ubyte>( pictures[index].mSize ) );
            Append( group, u16{} );
            Append( group, u16{ 1 } );
            Append( group, u16{ 32 } );
            Append( group, static_cast<u32>( data.size() ) );
            Append( group, static_cast<u16>( number ) );

            resources[{ .mNumber = kIconType }][{ .mNumber = number }][kEnglish] = { .mBytes = std::move( data ) };
        }

        resources[{ .mNumber = kIconGroupType }][{ .mNumber = 1 }][kEnglish] = { .mBytes = std::move( group ) };
    }

    // ---------------------------------------------------------------- Name and version

    static auto ToUtf16( const eastl::string &text ) -> std::u16string {
        return std::filesystem::path{ std::u8string{ reinterpret_cast<const char8_t *>( text.data() ), text.size() } }.u16string();
    }

    // "1.2.3-beta" is 1, 2, 3, 0.
    static auto ReadVersion( const eastl::string &text ) -> std::array<u16, 4> {
        std::array<u16, 4> numbers{};
        const auto *place{ text.data() };
        const auto *end{ text.data() + text.size() };

        for ( auto &number: numbers ) {
            const auto read{ std::from_chars( place, end, number ) };

            if ( read.ec != std::errc{} ) {
                break;
            }

            place = read.ptr;

            if ( place == end || *place != '.' ) {
                break;
            }

            ++place;
        }

        return numbers;
    }

    // A block of the version: its size, its value's, whether that is text, its key, its value and the blocks in it.
    static auto MakeVersionBlock( const std::u16string_view key, const Bytes &value, const bool isText, const std::vector<Bytes> &inside = {} ) -> Bytes {
        static constexpr usize kStep{ 4 };

        Bytes bytes{};
        Append( bytes, u16{} );
        Append( bytes, static_cast<u16>( isText ? value.size() / 2 : value.size() ) );
        Append( bytes, static_cast<u16>( isText ? 1 : 0 ) );

        for ( const auto character: key ) {
            Append( bytes, static_cast<u16>( character ) );
        }

        Append( bytes, u16{} );
        PadTo( bytes, kStep );
        bytes.insert( bytes.end(), value.begin(), value.end() );

        for ( const auto &block: inside ) {
            PadTo( bytes, kStep );
            bytes.insert( bytes.end(), block.begin(), block.end() );
        }

        Write( bytes, 0, static_cast<u16>( bytes.size() ) );
        return bytes;
    }

    static auto MakeVersionText( const std::u16string_view key, const eastl::string &text ) -> Bytes {
        Bytes value{};

        for ( const auto character: ToUtf16( text ) ) {
            Append( value, static_cast<u16>( character ) );
        }

        Append( value, u16{} );
        return MakeVersionBlock( key, value, true );
    }

    static auto MakeVersion( const ProgramDescription &description ) -> Bytes {
        const auto numbers{ ReadVersion( description.mVersion ) };
        const auto high{ static_cast<u32>( numbers[0] ) << 16 | numbers[1] };
        const auto low{ static_cast<u32>( numbers[2] ) << 16 | numbers[3] };

        Bytes fixed{};
        Append( fixed, u32{ 0xFEEF04BD } );
        Append( fixed, u32{ 0x00010000 } );

        for ( int twice{}; twice < 2; ++twice ) {
            Append( fixed, high );
            Append( fixed, low );
        }

        Append( fixed, u32{ 0x3F } );
        Append( fixed, u32{} );
        Append( fixed, u32{ 0x00040004 } ); // for Windows
        Append( fixed, u32{ 1 } );          // a program
        fixed.resize( 52 );

        Bytes language{};
        Append( language, static_cast<u16>( kEnglish ) );
        Append( language, static_cast<u16>( kUnicode ) );

        const auto texts{ MakeVersionBlock( u"040904B0", {}, true, {
            MakeVersionText( u"FileDescription", description.mName ),
            MakeVersionText( u"FileVersion", description.mVersion ),
            MakeVersionText( u"OriginalFilename", description.mFile ),
            MakeVersionText( u"ProductName", description.mName ),
            MakeVersionText( u"ProductVersion", description.mVersion ),
        } ) };

        return MakeVersionBlock( u"VS_VERSION_INFO", fixed, false, {
            MakeVersionBlock( u"StringFileInfo", {}, true, { texts } ),
            MakeVersionBlock( u"VarFileInfo", {}, true, { MakeVersionBlock( u"Translation", language, false ) } ),
        } );
    }

    auto DescribeWindowsProgram( const std::filesystem::path &program, const ProgramDescription &description ) -> void {
        ProgramFile file{ program };
        auto resources{ file.ReadResources() };

        if ( !description.mIcon.empty() ) {
            AddIcon( resources, description.mIcon );
        }

        resources.erase( ResourceName{ .mNumber = kVersionType } );
        resources[{ .mNumber = kVersionType }][{ .mNumber = 1 }][kEnglish] = { .mBytes = MakeVersion( description ) };
        file.WriteResources( resources );
        file.Save( program );
    }

    auto MarkAsWindowed( const std::filesystem::path &program ) -> void {
        std::fstream file{ program, std::ios::binary | std::ios::in | std::ios::out };
        const auto read{ [&file]( const usize place, auto value ) {
            file.seekg( static_cast<std::streamoff>( place ) );
            file.read( reinterpret_cast<char *>( &value ), sizeof( value ) );
            return file ? value : decltype( value ){};
        } };
        const usize header{ read( kHeaderPlace, u32{} ) };

        if ( read( header, u32{} ) != kSignature || read( header + kOptionalPlace + kSubsystemPlace, u16{} ) != kConsole ) {
            return;
        }

        file.seekp( static_cast<std::streamoff>( header + kOptionalPlace + kSubsystemPlace ) );
        file.write( reinterpret_cast<const char *>( &kWindowed ), sizeof( kWindowed ) );
    }
}// namespace mikoto::runtime
