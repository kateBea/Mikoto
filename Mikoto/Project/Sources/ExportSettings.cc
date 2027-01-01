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

#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/Platform.hh>

#include <Project/ExportSettings.hh>

namespace mikoto::project {

    namespace fs = std::filesystem;

    static constexpr eastl::array<core::cstr, kExportSystemCount> kSystemNames{ "windows", "linux", "android" };
    static constexpr eastl::array<core::cstr, kExportSystemCount> kSystemTitles{ "Windows", "Linux", "Android" };
    static constexpr eastl::array<core::cstr, 3> kKindNames{ "Game", "Server", "Host" };
    static constexpr eastl::array<core::cstr, 3> kQualityNames{ "Fast", "Balanced", "Best" };
    static constexpr eastl::array<core::cstr, 3> kOrientationNames{ "Landscape", "Portrait", "Both" };
    static constexpr core::cstr kNoName{ "Game" };

    static_assert( kKindNames.size() == static_cast<core::usize>( ExportKind::eCount ) );
    static_assert( kOrientationNames.size() == static_cast<core::usize>( ExportOrientation::eCount ) );

    auto GetExportSystemName( const ExportSystem system ) -> core::cstr {
        return kSystemNames[static_cast<core::usize>( system )];
    }

    auto GetExportSystemTitle( const ExportSystem system ) -> core::cstr {
        return kSystemTitles[static_cast<core::usize>( system )];
    }

    auto GetHostSystem() -> ExportSystem {
#if defined( MIKOTO_PLATFORM_WINDOWS )
        return ExportSystem::eWindows;
#else
        return ExportSystem::eLinux;
#endif
    }

    auto MakeProgramName( const eastl::string_view name ) -> eastl::string {
        // What Windows refuses, and what means something in the menu files of Linux desktops.
        static constexpr eastl::string_view kRefused{ "<>:\"/\\|?*$`%" };
        eastl::string result{};

        for ( const auto character: name ) {
            static constexpr unsigned char kFirstPrintable{ 0x20 };

            if ( static_cast<unsigned char>( character ) >= kFirstPrintable && kRefused.find( character ) == eastl::string_view::npos ) {
                result += character;
            }
        }

        while ( !result.empty() && ( result.back() == '.' || result.back() == ' ' ) ) {
            result.pop_back();
        }

        while ( !result.empty() && result.front() == ' ' ) {
            result.erase( result.begin() );
        }

        return result.empty() ? eastl::string{ kNoName } : result;
    }

    // ---------------------------------------------------------------- Phones

    auto GetOrientationName( const ExportOrientation orientation ) -> core::cstr {
        return kOrientationNames[static_cast<core::usize>( orientation )];
    }

    auto ReadOrientation( const eastl::string_view name ) -> ExportOrientation {
        const auto found{ eastl::find_if( kOrientationNames.begin(), kOrientationNames.end(), [name]( const core::cstr known ) { return name == known; } ) };
        return found != kOrientationNames.end() ? static_cast<ExportOrientation>( found - kOrientationNames.begin() ) : ExportOrientation::eLandscape;
    }

    static auto IsLetter( const char character ) -> bool {
        return ( character >= 'a' && character <= 'z' ) || ( character >= 'A' && character <= 'Z' );
    }

    static auto IsDigit( const char character ) -> bool {
        return character >= '0' && character <= '9';
    }

    auto IsAndroidId( const eastl::string_view id ) -> bool {
        // https://developer.android.com/build/configure-app-module
        core::u32 words{};
        bool isStart{ true };

        for ( const auto character: id ) {
            const bool isWell{ isStart ? IsLetter( character ) : IsLetter( character ) || IsDigit( character ) || character == '_' || character == '.' };

            if ( !isWell ) {
                return false;
            }

            words += isStart ? 1 : 0;
            isStart = character == '.';
        }

        return !isStart && words >= 2;
    }

    auto MakeAndroidId( const eastl::string_view name ) -> eastl::string {
        static constexpr core::cstr kStart{ "com.mikoto." };
        static constexpr char kToLower{ 'a' - 'A' };
        eastl::string word{};

        for ( const auto character: name ) {
            if ( IsLetter( character ) || ( IsDigit( character ) && !word.empty() ) ) {
                word += character >= 'A' && character <= 'Z' ? static_cast<char>( character + kToLower ) : character;
            }
        }

        // A name without any letter that an ID can have.
        return kStart + ( word.empty() ? eastl::string{ "game" } : word );
    }

    auto ExportSettings::IsFor( const ExportSystem system ) const -> bool {
        switch ( system ) {
            case ExportSystem::eWindows:
                return mIsForWindows;
            case ExportSystem::eLinux:
                return mIsForLinux;
            case ExportSystem::eAndroid:
                return mIsForAndroid && mKind != ExportKind::eServer;
            default:
                return false;
        }
    }

    auto ExportSettings::SetFor( const ExportSystem system, const bool isWanted ) -> void {
        switch ( system ) {
            case ExportSystem::eWindows:
                mIsForWindows = isWanted;
                break;
            case ExportSystem::eLinux:
                mIsForLinux = isWanted;
                break;
            case ExportSystem::eAndroid:
                mIsForAndroid = isWanted;
                break;
            default:
                break;
        }
    }

    // ---------------------------------------------------------------- In the project's file

    static auto WriteFile( const filesystem::Path &file, const fs::path &folder ) -> std::string {
        const auto absolute{ file.GetPathTyped<fs::path>() };
        const auto relative{ absolute.lexically_relative( folder ) };
        const auto text{ ( relative.empty() ? absolute : relative ).generic_u8string() };
        return { reinterpret_cast<const char *>( text.data() ), text.size() };
    }

    static auto ReadFile( const yaml::Node &node, const fs::path &folder ) -> filesystem::Path {
        const auto text{ node.as<std::string>( "" ) };
        return text.empty() ? filesystem::Path{} : filesystem::Path{ ( folder / fs::u8path( text ) ).lexically_normal() };
    }

    template<core::usize Count>
    static auto ReadChoice( const yaml::Node &node, const eastl::array<core::cstr, Count> &names, const core::usize fallback ) -> core::usize {
        const auto text{ node.as<std::string>( "" ) };
        const auto found{ eastl::find_if( names.begin(), names.end(), [&text]( const core::cstr name ) { return text == name; } ) };
        return found != names.end() ? static_cast<core::usize>( found - names.begin() ) : fallback;
    }

    auto ExportSettings::Serialize( yaml::Emitter &out, const fs::path &folder ) const -> void {
        const ExportSettings standard{};
        out << yaml::kBeginMap;

        if ( !mName.empty() ) {
            out << yaml::kKey << "Name" << yaml::kValue << mName.c_str();
        }

        out << yaml::kKey << "Version" << yaml::kValue << mVersion.c_str();

        if ( !mIcon.IsEmpty() ) {
            out << yaml::kKey << "Icon" << yaml::kValue << WriteFile( mIcon, folder );
        }

        if ( !mFirstScene.IsEmpty() ) {
            out << yaml::kKey << "FirstScene" << yaml::kValue << WriteFile( mFirstScene, folder );
        }

        out << yaml::kKey << "Kind" << yaml::kValue << kKindNames[static_cast<core::usize>( mKind )];
        out << yaml::kKey << "TextureQuality" << yaml::kValue << kQualityNames[static_cast<core::usize>( mTextureQuality )];
        out << yaml::kKey << "Windows" << yaml::kValue << mIsForWindows;
        out << yaml::kKey << "Linux" << yaml::kValue << mIsForLinux;
        out << yaml::kKey << "Android" << yaml::kValue << mIsForAndroid;
        out << yaml::kKey << "Orientation" << yaml::kValue << GetOrientationName( mOrientation );

        if ( !mAndroidId.empty() ) {
            out << yaml::kKey << "AndroidId" << yaml::kValue << mAndroidId.c_str();
        }

        if ( !mAndroidKey.IsEmpty() ) {
            out << yaml::kKey << "AndroidKey" << yaml::kValue << WriteFile( mAndroidKey, folder );
        }

        if ( !mFolder.IsEmpty() ) {
            out << yaml::kKey << "Folder" << yaml::kValue << WriteFile( mFolder, folder );
        }

        out << yaml::kKey << "Packed" << yaml::kValue << mIsPacked;

        if ( !mLeftOut.empty() ) {
            out << yaml::kKey << "LeftOut" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &scene: mLeftOut ) {
                out << WriteFile( scene, folder );
            }

            out << yaml::kEndSequence;
        }

        out << yaml::kEndMap;
    }

    auto ExportSettings::Deserialize( const yaml::Node &node, const fs::path &folder ) -> ExportSettings {
        ExportSettings settings{};

        if ( !node || !node.IsMap() ) {
            return settings;
        }

        settings.mName = node["Name"].as<std::string>( "" ).c_str();
        settings.mVersion = node["Version"].as<std::string>( settings.mVersion.c_str() ).c_str();
        settings.mIcon = ReadFile( node["Icon"], folder );
        settings.mFirstScene = ReadFile( node["FirstScene"], folder );
        settings.mKind = static_cast<ExportKind>( ReadChoice( node["Kind"], kKindNames, static_cast<core::usize>( settings.mKind ) ) );
        settings.mTextureQuality = static_cast<asset::EncodeQuality>( ReadChoice( node["TextureQuality"], kQualityNames, static_cast<core::usize>( settings.mTextureQuality ) ) );
        settings.mIsForWindows = node["Windows"].as<bool>( settings.mIsForWindows );
        settings.mIsForLinux = node["Linux"].as<bool>( settings.mIsForLinux );
        settings.mIsForAndroid = node["Android"].as<bool>( settings.mIsForAndroid );
        settings.mOrientation = ReadOrientation( node["Orientation"].as<std::string>( "" ).c_str() );
        settings.mAndroidId = node["AndroidId"].as<std::string>( "" ).c_str();
        settings.mAndroidKey = ReadFile( node["AndroidKey"], folder );
        settings.mFolder = ReadFile( node["Folder"], folder );
        settings.mIsPacked = node["Packed"].as<bool>( settings.mIsPacked );

        if ( const auto scenes{ node["LeftOut"] }; scenes && scenes.IsSequence() ) {
            for ( const auto &scene: scenes ) {
                if ( auto file{ ReadFile( scene, folder ) }; !file.IsEmpty() ) {
                    settings.mLeftOut.push_back( eastl::move( file ) );
                }
            }
        }

        return settings;
    }
}// namespace mikoto::project
