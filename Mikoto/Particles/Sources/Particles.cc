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

#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>

#include <Renderer/CompatibilityRenderer/CompatibilityFeature.hh>
#include <Renderer/Core/ViewFeature.hh>

#include <Scene/WorldSystem.hh>

#include <Particles/CompatibilityParticleModule.hh>
#include <Particles/ParticleSimulationModule.hh>
#include <Particles/ParticleWorldSystem.hh>
#include <Particles/Particles.hh>

namespace mikoto::particles {

    static constexpr eastl::string_view kWorldSystemName{ "Scene.Particles" };
    static constexpr eastl::string_view kViewFeatureName{ "Particles" };

    auto RegisterParticles() -> void {
        scene::WorldSystemRegistry::Register( kWorldSystemName, [] { return eastl::make_unique<ParticleWorldSystem>(); } );
        renderer::ViewFeatureRegistry::Register( kViewFeatureName, []( renderer::rhi::RenderResolution resolution ) -> eastl::unique_ptr<renderer::IViewFeature> {
            return eastl::make_unique<ParticleSimulationModule>( resolution );
        } );
        renderer::CompatibilityFeatureRegistry::Register( kViewFeatureName, []() -> eastl::unique_ptr<renderer::ICompatibilityFeature> {
            return eastl::make_unique<CompatibilityParticleModule>();
        } );
    }

    auto UnregisterParticles() -> void {
        scene::WorldSystemRegistry::Unregister( kWorldSystemName );
        renderer::ViewFeatureRegistry::Unregister( kViewFeatureName );
        renderer::CompatibilityFeatureRegistry::Unregister( kViewFeatureName );
    }
}// namespace mikoto::particles
