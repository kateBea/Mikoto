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

#include <Renderer/CompatibilityRenderer/CompatibilityFeature.hh>

namespace mikoto::renderer {

    struct RegisteredCompatibilityFeature {
        eastl::string mName{};
        CompatibilityFeatureFactory mFactory{};
    };

    struct CompatibilityFeatures {
        std::mutex mMutex{};
        eastl::vector<RegisteredCompatibilityFeature> mFeatures{};
    };

    // Function-local: registration can run before main's static objects exist.
    static auto GetFeatures() -> CompatibilityFeatures & {
        static CompatibilityFeatures features{};
        return features;
    }

    auto CompatibilityFeatureRegistry::Unregister( const eastl::string_view name ) -> void {
        auto &[mutex, features]{ GetFeatures() };
        const std::lock_guard lock{ mutex };
        eastl::erase_if( features, [name]( const RegisteredCompatibilityFeature &feature ) { return feature.mName == name; } );
    }

    auto CompatibilityFeatureRegistry::Register( const eastl::string_view name, CompatibilityFeatureFactory factory ) -> void {
        Unregister( name );

        auto &[mutex, features]{ GetFeatures() };
        const std::lock_guard lock{ mutex };
        features.push_back( { .mName = eastl::string{ name }, .mFactory = eastl::move( factory ) } );
    }

    auto CompatibilityFeatureRegistry::Create() -> eastl::vector<eastl::unique_ptr<ICompatibilityFeature>> {
        auto &[mutex, registered]{ GetFeatures() };
        const std::lock_guard lock{ mutex };
        eastl::vector<eastl::unique_ptr<ICompatibilityFeature>> features{};
        features.reserve( registered.size() );

        for ( const auto &feature: registered ) {
            features.push_back( feature.mFactory() );
        }

        return features;
    }
}// namespace mikoto::renderer
