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
#include <string_view>

#include <EASTL/array.h>

#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::scripting {

    static constexpr std::string_view kLuaExtension{ ".lua" };

    // One slot per language, indexed by ScriptLanguage; the services register at Initialize,
    // before any world runs.
    static constexpr core::usize kLanguageCount{ static_cast<core::usize>( ScriptLanguage::eCSharp ) + 1 };
    static eastl::array<IBehaviourRuntime *, kLanguageCount> sRuntimes{};

    auto BehaviourRuntimes::Register( IBehaviourRuntime &runtime ) -> void {
        sRuntimes[static_cast<core::usize>( runtime.GetLanguage() )] = &runtime;
    }

    auto BehaviourRuntimes::Unregister( const IBehaviourRuntime &runtime ) -> void {
        auto &slot{ sRuntimes[static_cast<core::usize>( runtime.GetLanguage() )] };

        if ( slot == &runtime ) {
            slot = nullptr;
        }
    }

    auto BehaviourRuntimes::Find( ScriptLanguage language ) -> IBehaviourRuntime * {
        const auto index{ static_cast<core::usize>( language ) };
        return index < sRuntimes.size() ? sRuntimes[index] : nullptr;
    }

    auto BehaviourRuntimes::FindSchema( ScriptLanguage language, const filesystem::Path &source, eastl::string_view className ) -> eastl::optional<BehaviourSchema> {
        auto *runtime{ Find( language ) };

        if ( runtime == nullptr ) {
            return eastl::nullopt;
        }

        // A Lua file declares one class, named after the file.
        auto classes{ runtime->ListClasses( source ) };

        for ( auto &schema: classes ) {
            if ( className.empty() || schema.mClassName == className ) {
                return eastl::move( schema );
            }
        }

        return eastl::nullopt;
    }

    auto GetBehaviourClassName( const scene::BehaviourSlot &slot ) -> eastl::string {
        if ( !slot.mClassName.empty() ) {
            return slot.mClassName;
        }

        return eastl::string{ slot.mSource.GetStem() };
    }

    auto BehaviourRuntimes::ListProjectSources() -> eastl::vector<eastl::pair<ScriptLanguage, filesystem::Path>> {
        eastl::vector<eastl::pair<ScriptLanguage, filesystem::Path>> sources{};
        std::error_code error{};

        const auto add = [&]( const ScriptLanguage language, const filesystem::Path &source ) {
            if ( !source.IsEmpty() && std::filesystem::exists( source.GetPathTyped<std::filesystem::path>(), error ) ) {
                sources.emplace_back( language, source );
            }
        };

        add( ScriptLanguage::eCSharp, ProjectScripts::GetCSharpProject() );
        add( ScriptLanguage::eNative, ProjectScripts::GetNativeScriptsDirectory() );

        const auto lua{ ProjectScripts::GetLuaScriptsDirectory().GetPathTyped<std::filesystem::path>() };

        if ( std::filesystem::is_directory( lua, error ) ) {
            for ( const auto &entry: std::filesystem::recursive_directory_iterator{ lua, error } ) {
                if ( entry.is_regular_file() && entry.path().extension() == kLuaExtension ) {
                    sources.emplace_back( ScriptLanguage::eLua, filesystem::Path{ entry.path() } );
                }
            }
        }

        return sources;
    }

    auto BehaviourRuntimes::MakeSlot( const eastl::string_view className, const eastl::optional<ScriptLanguage> language ) -> eastl::optional<scene::BehaviourSlot> {
        eastl::optional<scene::BehaviourSlot> slot{};

        ForEachProjectClass( [&]( const ScriptLanguage found, const filesystem::Path &source, const BehaviourSchema &schema ) {
            // A Lua file is its class.
            const bool lua{ found == ScriptLanguage::eLua };
            const auto name{ lua ? eastl::string{ source.GetStem() } : schema.mClassName };

            if ( !slot && name == className && language.value_or( found ) == found && schema.mKind == BehaviourClassKind::eBehaviour ) {
                slot = scene::BehaviourSlot{
                    .mLanguage = found,
                    .mSource = filesystem::Path{ ProjectScripts::MakeRelative( source ) },
                    .mClassName = lua ? eastl::string{} : schema.mClassName,
                };
            }
        } );

        return slot;
    }

    auto BehaviourRuntimes::GetAll() -> eastl::span<IBehaviourRuntime *const> {
        return { sRuntimes.data(), sRuntimes.size() };
    }

}// namespace mikoto::scripting
