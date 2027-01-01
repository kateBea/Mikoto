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

#include <string>
#include <filesystem>

#include <EASTL/array.h>
#include <EASTL/string_view.h>

#include <nlohmann/json.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Text/LocalizationService.hh>

#include <Logging/Logger.hh>

#include <Filesystem/FileService.hh>

namespace mikoto::text {

    using namespace mikoto::filesystem;

    // Noto Sans JP lacks many characters of simplified Chinese.
    static constexpr eastl::string_view kChinese{ "zh" };
    static constexpr core::cstr kChineseFonts[]{
        "C:/Windows/Fonts/msyh.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
    };

    auto GetCurrentLanguageCode() -> eastl::string_view {
        const auto *service{ LocalizationService::GetPtr() };
        return GetLanguageCode( service ? service->GetCurrentLanguage() : ISOLanguage::EN_US );
    }

    auto FindSystemFont() -> filesystem::Path {
        if ( GetCurrentLanguageCode() != kChinese ) {
            return {};
        }

        std::error_code error{};

        for ( const auto *path: kChineseFonts ) {
            if ( std::filesystem::is_regular_file( path, error ) ) {
                return filesystem::Path{ path };
            }
        }

        return {};
    }

    LocalizationService::LocalizationService( const LocalizationServiceCreateInfo &createInfo )
        : m_DefaultLanguage{ createInfo.mDefaultLanguage },
          mCurrentLanguage{ m_DefaultLanguage },
          mLocDefaultPath{ createInfo.mLocalizationBasePath } {
    }

    auto LocalizationService::Initialize() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        MKT_CORE_LOGGER_INFO( "Initializing LocalizationService..." );

        LoadAllLanguages();

        mIsInitialized = true;
    }

    auto LocalizationService::Shutdown() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mIsInitialized ) {
            return;
        }

        // The Log comes after so we know the service was
        // initialized before attempting to shut it down
        MKT_CORE_LOGGER_INFO( "Shutting down LocalizationService..." );

        mTranslations.clear();

        mIsInitialized = false;
    }

    auto LocalizationService::SetLanguage( ISOLanguage language ) -> void {
        MKT_BEGIN_PROFILER();
        mCurrentLanguage = language;
    }

    auto LocalizationService::SetLanguage( const eastl::string &language ) -> void {
        SetLanguage( InferIso( language ) );
    }

    auto LocalizationService::GetCurrentLanguage() const -> ISOLanguage {
        return mCurrentLanguage;
    }

    auto LocalizationService::IsCurrentLanguage( const ISOLanguage language ) const -> bool {
        return mCurrentLanguage == language;
    }

    auto LocalizationService::IsDefaultLanguage( const ISOLanguage language ) const -> bool {
        return m_DefaultLanguage == language;
    }

    auto LocalizationService::GetDefaultLanguage() const -> ISOLanguage {
        return m_DefaultLanguage;
    }

    auto LocalizationService::HasKey( const eastl::string &key, ISOLanguage language ) const -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mTranslations.contains( language ) ) {
            MKT_CORE_LOGGER_ERROR( "LocalizationService::HasKey - No entries for {}", GetIsoName( language ) );
            return false;
        }

        const TranslationMap &map{ mTranslations.at( language ) };

        return map.contains( eastl::string{ key } );
    }

    auto LocalizationService::TranslateBack( const eastl::string_view text ) const -> eastl::string {
        const auto current{ mTranslations.find( mCurrentLanguage ) };
        const auto original{ mTranslations.find( m_DefaultLanguage ) };
        eastl::string result{ text };

        if ( mCurrentLanguage == m_DefaultLanguage || current == mTranslations.end() || original == mTranslations.end() ) {
            return result;
        }

        if ( mBackLanguage != mCurrentLanguage || mBackTranslations.empty() ) {
            mBackTranslations.clear();
            mBackLanguage = mCurrentLanguage;

            for ( const auto &[key, translation]: current->second ) {
                if ( const auto found{ original->second.find( key ) }; found != original->second.end() ) {
                    mBackTranslations.try_emplace( translation, found->second );
                }
            }
        }

        const auto found{ mBackTranslations.find( result ) };
        return found == mBackTranslations.end() ? result : found->second;
    }

    auto LocalizationService::Translate( const eastl::string &key ) const -> const eastl::string & {
        MKT_BEGIN_PROFILER();
        // Current language
        if ( auto langIt{ mTranslations.find( mCurrentLanguage ) };
            langIt != mTranslations.end() ) {
            if ( auto it{ langIt->second.find( key ) };
                it != langIt->second.end() ) {
                return it->second;
            }
        }

        // Default language
        if ( auto defIt{ mTranslations.find( m_DefaultLanguage ) };
            defIt != mTranslations.end() ) {
            if ( auto it{ defIt->second.find( key ) };
                it != defIt->second.end() ) {
                return it->second;
            }
        }

        // Fallback to key itself
        return key;
    }

    auto LocalizationService::ParseLocalizationEntries( const filesystem::Path &file ) -> void {
        MKT_BEGIN_PROFILER();
        LoadDefaultLanguageFile( file );
    }

    auto LocalizationService::LoadAllLanguages() -> void {
        MKT_BEGIN_PROFILER();
        namespace fs = std::filesystem;

        constexpr std::string_view kLocalizationExtension{ ".json" };

        for ( const auto &entry: fs::directory_iterator( mLocDefaultPath.GetPathTyped<std::filesystem::path>() ) ) {
            // Only JSON files hold localization entries.
            if ( !entry.is_regular_file() || entry.path().extension() != kLocalizationExtension ) {
                continue;
            }

            LoadDefaultLanguageFile( filesystem::Path{ entry.path() } );
        }
    }

    auto LocalizationService::LoadDefaultLanguageFile( const filesystem::Path &path ) -> void {
        MKT_BEGIN_PROFILER();
        filesystem::FileHandle file{ filesystem::FileService::Get()->LoadFile( path ) };

        if ( file.IsEmpty() || !file->HasContents() ) {
            return;
        }

        nlohmann::json data = nlohmann::json::parse( file->GetContentsString().c_str() );

        const ISOLanguage language{ InferIso( path.GetFilename() ) };

        TranslationMap &map{ mTranslations[language] };
        map.reserve( data.size() );

        for ( auto &[key, value]: data.items() ) {
            if ( value.is_string() ) {
                map[string::ConvertToEastl( key )] = string::ConvertToEastl( value.get<std::string>() );
            }
        }
    }
}