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
#include <iterator>
#include <string_view>
#include <system_error>

#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Filesystem/CacheDirectories.hh>

#include <Application/ScriptClassCatalog.hh>

namespace mikoto::editor {
    using scripting::ProjectScripts;

    // Script files that are Lua classes: scripts and script graphs.
    static constexpr std::string_view kLuaExtensions[]{ ".lua", ".luau", ".mkscriptgraph" };

    // Folders of build output, never scripts.
    static constexpr std::string_view kSkippedFolders[]{ "bin", "obj" };

    auto ScriptClassCatalog::Get() -> ScriptClassCatalog & {
        static ScriptClassCatalog catalog{};
        return catalog;
    }

    auto ScriptClassCatalog::Refresh() -> void {
        const auto now{ std::chrono::steady_clock::now() };
        const auto &project{ ProjectScripts::GetDirectory() };
        const bool otherProject{ !( project == mScannedProject ) };

        if ( project.IsEmpty() || ( !otherProject && now - mScanned < kRescanInterval ) ) {
            return;
        }

        mScannedProject = project;
        mScanned = now;
        mClasses.clear();

        const auto add{ [this]( scripting::ScriptLanguage language, const filesystem::Path &source ) {
            auto *runtime{ scripting::BehaviourRuntimes::Find( language ) };

            if ( runtime == nullptr ) {
                return;
            }

            for ( auto &schema: runtime->ListClasses( source ) ) {
                mClasses.push_back( { .mLanguage = language, .mSource = filesystem::Path{ ProjectScripts::MakeRelative( source ).c_str() }, .mSchema = eastl::move( schema ) } );
            }
        } };

        if ( const auto csharp{ ProjectScripts::GetCSharpProject() }; csharp.Exists() ) {
            add( scripting::ScriptLanguage::eCSharp, csharp );
        }

        if ( ProjectScripts::GetNativeModule().Exists() ) {
            add( scripting::ScriptLanguage::eNative, ProjectScripts::GetNativeScriptsDirectory() );
        }

        std::error_code error{};
        const auto root{ ProjectScripts::GetAssetsDirectory().GetPathTyped<std::filesystem::path>() };

        for ( auto entry{ std::filesystem::recursive_directory_iterator{ root, error } }; !error && entry != std::filesystem::recursive_directory_iterator{}; entry.increment( error ) ) {
            const auto name{ entry->path().filename().string() };
            const auto extension{ entry->path().extension().string() };

            if ( entry->is_directory() && ( filesystem::CacheDirectories::IsReserved( entry->path().filename() ) ||
                                            std::find( std::begin( kSkippedFolders ), std::end( kSkippedFolders ), name ) != std::end( kSkippedFolders ) ) ) {
                entry.disable_recursion_pending();
                continue;
            }

            if ( entry->is_regular_file() && std::find( std::begin( kLuaExtensions ), std::end( kLuaExtensions ), extension ) != std::end( kLuaExtensions ) ) {
                add( scripting::ScriptLanguage::eLua, filesystem::Path{ entry->path() } );
            }
        }
    }

    auto ScriptClassCatalog::GetClasses() const -> eastl::span<const ScriptClassEntry> {
        return mClasses;
    }

    auto ScriptClassCatalog::Find( scripting::ScriptLanguage language, const filesystem::Path &source, eastl::string_view className ) const -> const ScriptClassEntry * {
        const auto wanted{ ProjectScripts::MakeRelative( source ) };

        for ( const auto &entry: mClasses ) {
            const bool sameClass{ className.empty() || entry.mSchema.mClassName == className };

            if ( entry.mLanguage == language && sameClass && entry.mSource.GetPath() == wanted ) {
                return &entry;
            }
        }

        return nullptr;
    }

}// namespace mikoto::editor
