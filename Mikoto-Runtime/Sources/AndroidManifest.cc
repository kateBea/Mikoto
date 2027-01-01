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
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include <Application/AndroidManifest.hh>
#include <Application/ByteWriter.hh>

// Every part of these files starts with its kind, the size of its head and its whole size ( ResChunk_header ).
// https://android.googlesource.com/platform/frameworks/base/+/main/libs/androidfw/include/androidfw/ResourceTypes.h

namespace mikoto::runtime {

    using namespace core;

    // The oldest Android that runs games is also in CMake/Android.cmake.
    static constexpr i32 kLeastAndroid{ 28 };

    // From 36 on, going back reaches only apps that ask for it in a new way, which SDL's activity doesn't do yet.
    static constexpr i32 kNewestAndroid{ 35 };
    static constexpr u32 kOpenGLEs32{ 0x0003'0002 };

    static constexpr std::string_view kAndroidNamespace{ "http://schemas.android.com/apk/res/android" };
    static constexpr u32 kNothing{ 0xFFFF'FFFF };
    static constexpr u32 kChunkHeadBytes{ 8 };

    enum class Chunk : u16 {
        eStrings = 0x0001,
        eTable = 0x0002,
        eXml = 0x0003,
        eStartNamespace = 0x0100,
        eEndNamespace = 0x0101,
        eStartElement = 0x0102,
        eEndElement = 0x0103,
        eResourceMap = 0x0180,
        ePackage = 0x0200,
        eType = 0x0201,
        eTypeSpec = 0x0202,
    };

    enum class ValueType : u8 {
        eReference = 0x01,
        eString = 0x03,
        eNumber = 0x10,
        eFlags = 0x11,
        eBoolean = 0x12,
    };

    // Attributes are known by their numbers, which never change.
    // https://android.googlesource.com/platform/frameworks/base/+/main/core/res/res/values/public-final.xml
    enum class Attribute : u32 {
        ePackage = 0, /**< the only one without a number */
        eTheme = 0x0101'0000,
        eLabel = 0x0101'0001,
        eIcon = 0x0101'0002,
        eName = 0x0101'0003,
        eExported = 0x0101'0010,
        eLaunchMode = 0x0101'001D,
        eScreenOrientation = 0x0101'001E,
        eConfigChanges = 0x0101'001F,
        eAlwaysRetainTaskState = 0x0101'0203,
        eMinSdkVersion = 0x0101'020C,
        eVersionCode = 0x0101'021B,
        eVersionName = 0x0101'021C,
        eTargetSdkVersion = 0x0101'0270,
        eAllowBackup = 0x0101'0280,
        eGlEsVersion = 0x0101'0281,
        eRequired = 0x0101'028E,
        eHardwareAccelerated = 0x0101'02D3,
        eIsGame = 0x0101'03F4,
        eExtractNativeLibs = 0x0101'04EA,
        eAppCategory = 0x0101'0545,
    };

    // android:style/Theme.Black.NoTitleBar.Fullscreen
    static constexpr u32 kTheme{ 0x0103'000A };
    // The first thing in the app's own list ( MakeAndroidResources ).
    static constexpr u32 kIcon{ 0x7F01'0000 };

    static constexpr i32 kSingleInstance{ 3 };
    static constexpr i32 kGameCategory{ 0 };

    // The screen turns, a keyboard comes, another language is chosen: the game goes on. Everything that Android would
    // start the activity again for, as in the manifest of SDL's example.
    static constexpr u32 kAllChanges{ 0x0004 | 0x0008 | 0x0010 | 0x0020 | 0x0040 | 0x0080 | 0x0100 | 0x0200 | 0x0400 | 0x0800 | 0x1000 | 0x2000 | 0x4000 | 0x8000 | 0x1000'0000 | 0x4000'0000 };

    static auto GetAttributeName( const Attribute attribute ) -> std::string_view {
        switch ( attribute ) {
            case Attribute::ePackage: return "package";
            case Attribute::eTheme: return "theme";
            case Attribute::eLabel: return "label";
            case Attribute::eIcon: return "icon";
            case Attribute::eName: return "name";
            case Attribute::eExported: return "exported";
            case Attribute::eLaunchMode: return "launchMode";
            case Attribute::eScreenOrientation: return "screenOrientation";
            case Attribute::eConfigChanges: return "configChanges";
            case Attribute::eAlwaysRetainTaskState: return "alwaysRetainTaskState";
            case Attribute::eMinSdkVersion: return "minSdkVersion";
            case Attribute::eVersionCode: return "versionCode";
            case Attribute::eVersionName: return "versionName";
            case Attribute::eTargetSdkVersion: return "targetSdkVersion";
            case Attribute::eAllowBackup: return "allowBackup";
            case Attribute::eGlEsVersion: return "glEsVersion";
            case Attribute::eRequired: return "required";
            case Attribute::eHardwareAccelerated: return "hardwareAccelerated";
            case Attribute::eIsGame: return "isGame";
            case Attribute::eExtractNativeLibs: return "extractNativeLibs";
            case Attribute::eAppCategory: return "appCategory";
        }

        return {};
    }

    // userLandscape, userPortrait and fullUser: turned around as well, unless the phone is told not to.
    static auto GetOrientation( const project::ExportOrientation orientation ) -> i32 {
        switch ( orientation ) {
            case project::ExportOrientation::eLandscape: return 11;
            case project::ExportOrientation::ePortrait: return 12;
            case project::ExportOrientation::eBoth: return 13;
        }

        return 13;
    }

    // ---------------------------------------------------------------- Parts

    static auto StartChunk( ByteWriter &out, const Chunk kind, const u32 headBytes, const u32 bytes ) -> void {
        out.Put( static_cast<u16>( kind ) ).Put( static_cast<u16>( headBytes ) ).Put( bytes );
    }

    // All texts of a file, named by their places.
    class StringPool final {
    public:
        auto Add( const std::string_view text ) -> u32 {
            const auto found{ std::ranges::find( mTexts, text ) };

            if ( found == mTexts.end() ) {
                mTexts.emplace_back( text );
                return static_cast<u32>( mTexts.size() - 1 );
            }

            return static_cast<u32>( found - mTexts.begin() );
        }

        MKT_NODISCARD auto Write() const -> std::vector<ubyte> {
            static constexpr u32 kHeadBytes{ 28 };
            ByteWriter places{};
            ByteWriter texts{};

            for ( const auto &text: mTexts ) {
                // In UTF-16, which is what paths can be turned into everywhere.
                const auto wide{ std::filesystem::u8path( text ).u16string() };
                places.Put( static_cast<u32>( texts.GetSize() ) );
                texts.Put( static_cast<u16>( wide.size() ) );

                for ( const auto unit: wide ) {
                    texts.Put( static_cast<u16>( unit ) );
                }

                texts.Put( u16{} );
            }

            texts.Align( sizeof( u32 ) );
            const auto start{ kHeadBytes + static_cast<u32>( places.GetSize() ) };
            ByteWriter out{};
            StartChunk( out, Chunk::eStrings, kHeadBytes, start + static_cast<u32>( texts.GetSize() ) );
            out.Put( static_cast<u32>( mTexts.size() ) ).Put( u32{} ).Put( u32{} ).Put( start ).Put( u32{} );
            out.Put( places.GetBytes() ).Put( texts.GetBytes() );
            return out.GetBytes();
        }

    private:
        std::vector<std::string> mTexts{};
    };

    struct AttributeValue {
        Attribute mAttribute{};
        ValueType mType{};
        u32 mData{};
        std::string mText{};
    };

    static auto Text( const Attribute attribute, const std::string_view text ) -> AttributeValue {
        return { .mAttribute = attribute, .mType = ValueType::eString, .mText = std::string{ text } };
    }

    static auto Number( const Attribute attribute, const i32 number ) -> AttributeValue {
        return { .mAttribute = attribute, .mType = ValueType::eNumber, .mData = static_cast<u32>( number ) };
    }

    static auto Flags( const Attribute attribute, const u32 flags ) -> AttributeValue {
        return { .mAttribute = attribute, .mType = ValueType::eFlags, .mData = flags };
    }

    static auto Boolean( const Attribute attribute, const bool value ) -> AttributeValue {
        return { .mAttribute = attribute, .mType = ValueType::eBoolean, .mData = value ? kNothing : 0 };
    }

    static auto Reference( const Attribute attribute, const u32 resource ) -> AttributeValue {
        return { .mAttribute = attribute, .mType = ValueType::eReference, .mData = resource };
    }

    // ---------------------------------------------------------------- The manifest

    class BinaryXml final {
    public:
        /** @param attributes All that the document has: their names are the first texts, beside their numbers. */
        explicit BinaryXml( const std::span<const Attribute> attributes ) {
            for ( const auto attribute: attributes ) {
                mTexts.Add( GetAttributeName( attribute ) );
                mNumbers.Put( static_cast<u32>( attribute ) );
            }

            PutNamespace( Chunk::eStartNamespace );
        }

        auto Open( const std::string_view name, std::vector<AttributeValue> attributes = {} ) -> void {
            static constexpr u16 kAttributeStart{ 20 };
            static constexpr u16 kAttributeBytes{ 20 };
            static constexpr u32 kFixedBytes{ 36 };

            // Android looks for them in this order.
            std::ranges::sort( attributes, {}, []( const AttributeValue &value ) { return value.mAttribute == Attribute::ePackage ? kNothing : static_cast<u32>( value.mAttribute ); } );

            StartNode( Chunk::eStartElement, kFixedBytes + static_cast<u32>( attributes.size() ) * kAttributeBytes );
            mNodes.Put( kNothing ).Put( mTexts.Add( name ) ).Put( kAttributeStart ).Put( kAttributeBytes ).Put( static_cast<u16>( attributes.size() ) );
            mNodes.Put( u16{} ).Put( u16{} ).Put( u16{} ); // no id, class or style

            for ( const auto &[attribute, type, data, text]: attributes ) {
                static constexpr u16 kValueBytes{ 8 };
                const bool isText{ type == ValueType::eString };
                const auto place{ isText ? mTexts.Add( text ) : kNothing };
                mNodes.Put( attribute == Attribute::ePackage ? kNothing : mTexts.Add( kAndroidNamespace ) ).Put( mTexts.Add( GetAttributeName( attribute ) ) ).Put( place );
                mNodes.Put( kValueBytes ).Put( u8{} ).Put( static_cast<u8>( type ) ).Put( isText ? place : data );
            }

            mOpen.emplace_back( name );
        }

        auto Close() -> void {
            static constexpr u32 kNodeBytes{ 24 };
            StartNode( Chunk::eEndElement, kNodeBytes );
            mNodes.Put( kNothing ).Put( mTexts.Add( mOpen.back() ) );
            mOpen.pop_back();
        }

        /** An element with nothing in it. */
        auto Add( const std::string_view name, std::vector<AttributeValue> attributes ) -> void {
            Open( name, std::move( attributes ) );
            Close();
        }

        MKT_NODISCARD auto Finish() -> std::vector<ubyte> {
            PutNamespace( Chunk::eEndNamespace );
            const auto texts{ mTexts.Write() };
            const auto numberBytes{ kChunkHeadBytes + static_cast<u32>( mNumbers.GetSize() ) };
            ByteWriter out{};
            StartChunk( out, Chunk::eXml, kChunkHeadBytes, kChunkHeadBytes + static_cast<u32>( texts.size() + mNodes.GetSize() ) + numberBytes );
            out.Put( texts );
            StartChunk( out, Chunk::eResourceMap, kChunkHeadBytes, numberBytes );
            out.Put( mNumbers.GetBytes() ).Put( mNodes.GetBytes() );
            return out.GetBytes();
        }

    private:
        auto StartNode( const Chunk kind, const u32 bytes ) -> void {
            static constexpr u32 kHeadBytes{ 16 };
            StartChunk( mNodes, kind, kHeadBytes, bytes );
            mNodes.Put( u32{ 1 } ).Put( kNothing ); // its line, and no comment
        }

        auto PutNamespace( const Chunk kind ) -> void {
            static constexpr u32 kNodeBytes{ 24 };
            StartNode( kind, kNodeBytes );
            mNodes.Put( mTexts.Add( "android" ) ).Put( mTexts.Add( kAndroidNamespace ) );
        }

    private:
        StringPool mTexts{};
        ByteWriter mNumbers{};
        ByteWriter mNodes{};
        std::vector<std::string> mOpen{};
    };

    auto MakeAndroidManifest( const AndroidApp &app ) -> std::vector<ubyte> {
        static constexpr Attribute kAttributes[]{
            Attribute::eTheme, Attribute::eLabel, Attribute::eIcon, Attribute::eName, Attribute::eExported, Attribute::eLaunchMode,
            Attribute::eScreenOrientation, Attribute::eConfigChanges, Attribute::eAlwaysRetainTaskState, Attribute::eMinSdkVersion,
            Attribute::eVersionCode, Attribute::eVersionName, Attribute::eTargetSdkVersion, Attribute::eAllowBackup, Attribute::eGlEsVersion,
            Attribute::eRequired, Attribute::eHardwareAccelerated, Attribute::eIsGame, Attribute::eExtractNativeLibs, Attribute::eAppCategory,
        };

        BinaryXml xml{ kAttributes };
        xml.Open( "manifest", {
            Text( Attribute::ePackage, app.mId ),
            Number( Attribute::eVersionCode, static_cast<i32>( app.mVersionCode ) ),
            Text( Attribute::eVersionName, app.mVersion ),
        } );
        xml.Add( "uses-sdk", { Number( Attribute::eMinSdkVersion, kLeastAndroid ), Number( Attribute::eTargetSdkVersion, kNewestAndroid ) } );
        xml.Add( "uses-feature", { Flags( Attribute::eGlEsVersion, kOpenGLEs32 ), Boolean( Attribute::eRequired, true ) } );

        // Nothing that a television or a computer with Android doesn't have.
        for ( const auto *feature: { "android.hardware.touchscreen", "android.hardware.bluetooth", "android.hardware.gamepad", "android.hardware.usb.host" } ) {
            xml.Add( "uses-feature", { Text( Attribute::eName, feature ), Boolean( Attribute::eRequired, false ) } );
        }

        for ( const auto *permission: { "android.permission.INTERNET", "android.permission.VIBRATE" } ) {
            xml.Add( "uses-permission", { Text( Attribute::eName, permission ) } );
        }

        std::vector application{
            Text( Attribute::eLabel, app.mName ),
            Reference( Attribute::eTheme, kTheme ),
            Boolean( Attribute::eAllowBackup, true ),
            Boolean( Attribute::eHardwareAccelerated, true ),
            Boolean( Attribute::eIsGame, true ),
            Number( Attribute::eAppCategory, kGameCategory ),
            // The libraries are used where they are in the package.
            Boolean( Attribute::eExtractNativeLibs, false ),
        };

        if ( !app.mIcon.empty() ) {
            application.push_back( Reference( Attribute::eIcon, kIcon ) );
        }

        xml.Open( "application", application );
        xml.Open( "activity", {
            Text( Attribute::eName, "org.libsdl.app.SDLActivity" ),
            Text( Attribute::eLabel, app.mName ),
            Boolean( Attribute::eExported, true ),
            Boolean( Attribute::eAlwaysRetainTaskState, true ),
            Number( Attribute::eLaunchMode, kSingleInstance ),
            Number( Attribute::eScreenOrientation, GetOrientation( app.mOrientation ) ),
            Flags( Attribute::eConfigChanges, kAllChanges ),
        } );
        xml.Open( "intent-filter" );
        xml.Add( "action", { Text( Attribute::eName, "android.intent.action.MAIN" ) } );
        xml.Add( "category", { Text( Attribute::eName, "android.intent.category.LAUNCHER" ) } );
        xml.Close();
        xml.Close();
        xml.Close();
        xml.Close();
        return xml.Finish();
    }

    // ---------------------------------------------------------------- The icon

    auto MakeAndroidResources( const AndroidApp &app ) -> std::vector<ubyte> {
        static constexpr u32 kTableHeadBytes{ 12 };
        static constexpr u32 kPackageHeadBytes{ 288 };
        static constexpr u32 kPackageId{ 0x7F };
        static constexpr usize kPackageNameUnits{ 128 };
        static constexpr u8 kTypeId{ 1 };

        StringPool values{};
        StringPool types{};
        StringPool names{};
        const auto file{ values.Add( kAndroidIconFile ) };
        types.Add( "mipmap" );
        const auto name{ names.Add( "icon" ) };
        const auto valueBytes{ values.Write() };
        const auto typeBytes{ types.Write() };
        const auto nameBytes{ names.Write() };

        ByteWriter spec{};
        StartChunk( spec, Chunk::eTypeSpec, 16, 20 );
        spec.Put( kTypeId ).Put( u8{} ).Put( u16{} ).Put( u32{ 1 } ).Put( u32{} ); // one thing, the same on every phone

        // For any screen, in any language: a configuration of zeros.
        static constexpr u32 kConfigurationBytes{ 64 };
        static constexpr u32 kTypeHeadBytes{ 20 + kConfigurationBytes };
        static constexpr u32 kEntryBytes{ 16 };
        ByteWriter type{};
        StartChunk( type, Chunk::eType, kTypeHeadBytes, kTypeHeadBytes + sizeof( u32 ) + kEntryBytes );
        type.Put( kTypeId ).Put( u8{} ).Put( u16{} ).Put( u32{ 1 } ).Put( static_cast<u32>( kTypeHeadBytes + sizeof( u32 ) ) );
        type.Put( kConfigurationBytes ).Put( std::vector<ubyte>( kConfigurationBytes - sizeof( u32 ) ) );
        type.Put( u32{} );                                                                                // where its entry is
        type.Put( u16{ 8 } ).Put( u16{} ).Put( name );                                                    // the entry
        type.Put( u16{ 8 } ).Put( u8{} ).Put( static_cast<u8>( ValueType::eString ) ).Put( file ); // and its value

        const auto namesStart{ kPackageHeadBytes + static_cast<u32>( typeBytes.size() ) };
        const auto packageBytes{ namesStart + static_cast<u32>( nameBytes.size() + spec.GetSize() + type.GetSize() ) };
        ByteWriter out{};
        StartChunk( out, Chunk::eTable, kTableHeadBytes, kTableHeadBytes + static_cast<u32>( valueBytes.size() ) + packageBytes );
        out.Put( u32{ 1 } ).Put( valueBytes );
        StartChunk( out, Chunk::ePackage, kPackageHeadBytes, packageBytes );
        out.Put( kPackageId );

        // The name has a fixed place, and ends with a zero. An ID has only letters, digits, points and underscores.
        for ( usize index{}; index < kPackageNameUnits; ++index ) {
            out.Put( static_cast<u16>( index < std::min( app.mId.size(), kPackageNameUnits - 1 ) ? app.mId[index] : 0 ) );
        }

        out.Put( kPackageHeadBytes ).Put( u32{ 1 } ).Put( namesStart ).Put( u32{ 1 } ).Put( u32{} );
        out.Put( typeBytes ).Put( nameBytes ).Put( spec.GetBytes() ).Put( type.GetBytes() );
        return out.GetBytes();
    }
}// namespace mikoto::runtime
