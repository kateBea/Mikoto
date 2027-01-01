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

#include <Graphics/Compatibility/CompatibilityFrameModule.hh>
#include <Graphics/Core/SceneRenderer.hh>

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
        graphics::ViewFeatureRegistry::Register( kViewFeatureName, []( rhi::RenderResolution resolution ) -> eastl::unique_ptr<graphics::IViewFeature> {
            return eastl::make_unique<ParticleSimulationModule>( resolution );
        } );
        graphics::CompatibilityFeatureRegistry::Register( kViewFeatureName, []() -> eastl::unique_ptr<graphics::ICompatibilityFeature> {
            return eastl::make_unique<CompatibilityParticleModule>();
        } );
    }

    auto UnregisterParticles() -> void {
        scene::WorldSystemRegistry::Unregister( kWorldSystemName );
        graphics::ViewFeatureRegistry::Unregister( kViewFeatureName );
        graphics::CompatibilityFeatureRegistry::Unregister( kViewFeatureName );
    }
}// namespace mikoto::particles
