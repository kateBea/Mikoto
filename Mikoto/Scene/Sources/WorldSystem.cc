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

#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/string.h>

#include <Scene/WorldSystem.hh>

namespace mikoto::scene {

    struct RegisteredSystem {
        eastl::string mName{};
        WorldSystemFactory mFactory{};
    };

    // Function-local statics: registration can run before main's static objects exist.
    static auto GetRegistryMutex() -> std::mutex & {
        static std::mutex mutex{};
        return mutex;
    }

    static auto GetRegisteredSystems() -> eastl::vector<RegisteredSystem> & {
        static eastl::vector<RegisteredSystem> systems{};
        return systems;
    }

    auto WorldSystemRegistry::Register( eastl::string_view name, WorldSystemFactory factory ) -> void {
        const std::lock_guard lock{ GetRegistryMutex() };
        auto &systems{ GetRegisteredSystems() };

        // Re-registering replaces the factory but keeps the system's place in the order.
        const auto found{ eastl::find_if( systems.begin(), systems.end(), [&]( const RegisteredSystem &system ) {
            return system.mName == name;
        } ) };

        if ( found != systems.end() ) {
            found->mFactory = eastl::move( factory );
            return;
        }

        systems.push_back( RegisteredSystem{ .mName = eastl::string{ name }, .mFactory = eastl::move( factory ) } );
    }

    auto WorldSystemRegistry::Unregister( eastl::string_view name ) -> void {
        const std::lock_guard lock{ GetRegistryMutex() };

        eastl::erase_if( GetRegisteredSystems(), [&]( const RegisteredSystem &system ) {
            return system.mName == name;
        } );
    }

    auto WorldSystemRegistry::CreateSystems() -> eastl::vector<eastl::unique_ptr<WorldSystem>> {
        const std::lock_guard lock{ GetRegistryMutex() };
        eastl::vector<eastl::unique_ptr<WorldSystem>> systems{};

        for ( const auto &registered: GetRegisteredSystems() ) {
            if ( auto system{ registered.mFactory() } ) {
                systems.push_back( eastl::move( system ) );
            }
        }

        return systems;
    }
}// namespace mikoto::scene
