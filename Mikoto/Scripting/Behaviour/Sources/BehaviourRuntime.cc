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

#include <EASTL/array.h>

#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::scripting {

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

    auto BehaviourRuntimes::GetAll() -> eastl::span<IBehaviourRuntime *const> {
        return { sRuntimes.data(), sRuntimes.size() };
    }

}// namespace mikoto::scripting
