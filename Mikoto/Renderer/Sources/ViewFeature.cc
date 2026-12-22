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

#include <Renderer/Core/ViewFeature.hh>

namespace mikoto::renderer {

    struct RegisteredViewFeature {
        eastl::string mName{};
        ViewFeatureFactory mFactory{};
    };

    // Function-local statics: registration can run before main's static objects exist.
    static auto GetRegistryMutex() -> std::mutex & {
        static std::mutex mutex{};
        return mutex;
    }

    static auto GetRegisteredFeatures() -> eastl::vector<RegisteredViewFeature> & {
        static eastl::vector<RegisteredViewFeature> features{};
        return features;
    }

    auto ViewFeatureRegistry::Register( eastl::string_view name, ViewFeatureFactory factory ) -> void {
        const std::lock_guard lock{ GetRegistryMutex() };
        auto &features{ GetRegisteredFeatures() };

        // Re-registering replaces the factory but keeps the feature's place in the order.
        const auto found{ eastl::find_if( features.begin(), features.end(), [&]( const RegisteredViewFeature &feature ) {
            return feature.mName == name;
        } ) };

        if ( found != features.end() ) {
            found->mFactory = eastl::move( factory );
            return;
        }

        features.push_back( RegisteredViewFeature{ .mName = eastl::string{ name }, .mFactory = eastl::move( factory ) } );
    }

    auto ViewFeatureRegistry::Unregister( eastl::string_view name ) -> void {
        const std::lock_guard lock{ GetRegistryMutex() };

        eastl::erase_if( GetRegisteredFeatures(), [&]( const RegisteredViewFeature &feature ) {
            return feature.mName == name;
        } );
    }

    auto ViewFeatureRegistry::Create( rhi::RenderResolution resolution ) -> eastl::vector<eastl::unique_ptr<IViewFeature>> {
        const std::lock_guard lock{ GetRegistryMutex() };
        eastl::vector<eastl::unique_ptr<IViewFeature>> features{};

        for ( const auto &registered: GetRegisteredFeatures() ) {
            if ( auto feature{ registered.mFactory( resolution ) } ) {
                features.push_back( eastl::move( feature ) );
            }
        }

        return features;
    }
}// namespace mikoto::renderer
