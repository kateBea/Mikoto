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

#ifndef MIKOTO_SCENE_SCENE_SETTINGS_SERIALIZER_HH
#define MIKOTO_SCENE_SCENE_SETTINGS_SERIALIZER_HH

// The settings a scene document keeps beside its actors. Readers accept a missing node, from files
// written before the setting existed, and give its defaults.

#include <Core/Core.hh>
#include <Core/YamlParser.hh>

#include <Physics/PhysicsWorldDescription.hh>

#include <Renderer/ForwardRenderer/Passes/AtmosphereModule.hh>

#include <Scene/World.hh>

namespace mikoto::scene {

    /** Writes the GameMode and GameState keys, each only when the scene names one. */
    auto SerializeGameRules( yaml::Emitter &output, const SceneGameRules &rules ) -> void;

    auto SerializeAtmosphere( yaml::Emitter &output, const renderer::AtmosphereSettings &settings ) -> void;
    auto SerializePhysicsSettings( yaml::Emitter &output, const physics::PhysicsSceneSettings &settings ) -> void;

    /** From the document itself, which holds both keys. */
    MKT_NODISCARD auto DeserializeGameRules( const yaml::Node &document ) -> SceneGameRules;

    MKT_NODISCARD auto DeserializeAtmosphere( const yaml::Node &node ) -> renderer::AtmosphereSettings;
    MKT_NODISCARD auto DeserializePhysicsSettings( const yaml::Node &node ) -> physics::PhysicsSceneSettings;
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SCENE_SETTINGS_SERIALIZER_HH
