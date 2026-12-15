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


#include <fstream>
#include <iterator>
#include <string>

#include <nlohmann/json.hpp>

#include <Logging/Logger.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptableAssetFile.hh>

namespace mikoto::scripting {

    static constexpr const char *kFileType{ "MikotoScriptableAsset" };
    static constexpr core::i32 kFileVersion{ 1 };
    static constexpr core::i32 kJsonIndent{ 4 };

    static constexpr eastl::string_view kLuaName{ "Lua" };
    static constexpr eastl::string_view kCSharpName{ "CSharp" };
    static constexpr eastl::string_view kNativeName{ "Cpp" };

    auto GetScriptLanguageName( ScriptLanguage language ) -> eastl::string_view {
        switch ( language ) {
            case ScriptLanguage::eNative: return kNativeName;
            case ScriptLanguage::eCSharp: return kCSharpName;
            default: return kLuaName;
        }
    }

    auto ParseScriptLanguageName( eastl::string_view name ) -> eastl::optional<ScriptLanguage> {
        if ( name == kLuaName ) {
            return ScriptLanguage::eLua;
        }

        if ( name == kCSharpName ) {
            return ScriptLanguage::eCSharp;
        }

        if ( name == kNativeName ) {
            return ScriptLanguage::eNative;
        }

        return eastl::nullopt;
    }

    auto ScriptableAssetFile::Load( const filesystem::Path &path ) -> eastl::optional<ScriptableAssetFile> {
        // Fields save asset paths relative to the project.
        std::ifstream stream{ ProjectScripts::Resolve( path ).GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !stream ) {
            MKT_CORE_LOGGER_ERROR( "Scriptable asset {}: the file could not be opened.", path.GetC_Str() );
            return eastl::nullopt;
        }

        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        const auto document{ nlohmann::json::parse( text, nullptr, false ) };

        if ( !document.is_object() || document.value( "Type", std::string{} ) != kFileType ) {
            MKT_CORE_LOGGER_ERROR( "Scriptable asset {}: not a scriptable asset file.", path.GetC_Str() );
            return eastl::nullopt;
        }

        const auto language{ ParseScriptLanguageName( document.value( "Language", std::string{} ).c_str() ) };

        if ( !language ) {
            MKT_CORE_LOGGER_ERROR( "Scriptable asset {}: unknown language.", path.GetC_Str() );
            return eastl::nullopt;
        }

        const auto fields{ document.find( "Fields" ) };

        return ScriptableAssetFile{
            .mLanguage = *language,
            .mSource = ProjectScripts::Resolve( document.value( "Source", std::string{} ).c_str() ),
            .mClassName = document.value( "Class", std::string{} ).c_str(),
            .mFields = fields != document.end() && fields->is_object() ? fields->dump().c_str() : "{}",
        };
    }

    auto ScriptableAssetFile::Save( const filesystem::Path &path ) const -> bool {
        auto fields{ nlohmann::json::parse( mFields.c_str(), nullptr, false ) };

        const nlohmann::json document{
            { "Type", kFileType },
            { "Version", kFileVersion },
            { "Language", std::string{ GetScriptLanguageName( mLanguage ).data(), GetScriptLanguageName( mLanguage ).size() } },
            { "Source", ProjectScripts::MakeRelative( mSource ).c_str() },
            { "Class", mClassName.c_str() },
            { "Fields", fields.is_object() ? fields : nlohmann::json::object() },
        };

        std::ofstream stream{ ProjectScripts::Resolve( path ).GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };

        if ( !stream || !( stream << document.dump( kJsonIndent ) ) ) {
            MKT_CORE_LOGGER_ERROR( "Scriptable asset {}: the file could not be written.", path.GetC_Str() );
            return false;
        }

        return true;
    }

}// namespace mikoto::scripting
