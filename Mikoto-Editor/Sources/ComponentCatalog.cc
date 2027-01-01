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


#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <Physics/PhysicsComponentCapabilities.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Utility.hh>
#include <Scene/World.hh>

#include <Application/ComponentCatalog.hh>

namespace mikoto::editor {

    static constexpr eastl::string_view kComponentSuffix{ "Component" };

    template<typename Component>
    static auto IsAvailable( const scene::World *world, const scene::Actor &actor ) -> bool {
        bool available{ !actor.HasComponent<Component>() };

        // An actor holds one joint.
        if constexpr ( eastl::is_base_of_v<scene::JointComponent, Component> ) {
            scene::ForEachJointComponent( [&]<typename Joint>( const char * ) {
                available &= !actor.HasComponent<Joint>();
            } );
        }

        // Physics components the scene's engine cannot simulate are not offered.
        if constexpr ( static_cast<bool>( physics::GetComponentCapability<Component>() ) ) {
            const auto *bridge{ world ? world->GetPhysics() : nullptr };
            available &= !bridge || physics::IsComponentSupported<Component>( bridge->GetCapabilities() );
        }

        return available;
    }

    template<typename Component>
    static auto AddComponent( scene::Actor &actor ) -> void {
        ( void )scene::AddDefaultComponent<Component>( actor );
    }

    template<typename Component>
    static auto MakeEntry( const ComponentCategory category, const eastl::string_view typeName, const core::cstr label, const core::cstr translation = nullptr ) -> ComponentEntry {
        return ComponentEntry{
            .mTypeName = typeName,
            .mCategory = category,
            .mLabel = label,
            .mTranslation = translation,
            .mHas = []( const scene::Actor &actor ) -> bool { return actor.HasComponent<Component>(); },
            .mIsAvailable = &IsAvailable<Component>,
            .mAdd = &AddComponent<Component>,
        };
    }

    static auto BuildCatalog() -> eastl::vector<ComponentEntry> {
        using enum ComponentCategory;
        eastl::vector<ComponentEntry> entries{
            MakeEntry<scene::TransformComponent>( eCore, "TransformComponent", "Transform" ),
            MakeEntry<scene::NetworkActorComponent>( eCore, "NetworkActorComponent", "Network actor", "inspector_network_actor" ),

            MakeEntry<scene::MeshComponent>( eRendering, "MeshComponent", "Mesh", "component_menu_mesh" ),
            MakeEntry<scene::VideoComponent>( eRendering, "VideoComponent", "Video" ),
            MakeEntry<scene::MaterialComponent>( eRendering, "MaterialComponent", "Physical Material", "component_menu_physical_material" ),
            MakeEntry<scene::PostProcessMaterialComponent>( eRendering, "PostProcessMaterialComponent", "Post-Process Material", "component_menu_post_process_material" ),
            MakeEntry<scene::CameraComponent>( eRendering, "CameraComponent", "Camera", "component_menu_camera" ),
            MakeEntry<scene::SpringArmComponent>( eRendering, "SpringArmComponent", "Spring arm", "inspector_spring_arm" ),
            MakeEntry<scene::KeepInViewComponent>( eRendering, "KeepInViewComponent", "Keep in view", "inspector_keep_in_view" ),
            MakeEntry<scene::CameraShakeSourceComponent>( eRendering, "CameraShakeSourceComponent", "Camera shake source", "camera_shake_source" ),
            MakeEntry<scene::OutlineComponent>( eRendering, "OutlineComponent", "Outline", "outline_component" ),
            MakeEntry<scene::LightComponent>( eRendering, "LightComponent", "Lighting", "component_menu_lighting" ),
            MakeEntry<scene::SkyLightComponent>( eRendering, "SkyLightComponent", "Sky Light", "hierarchy_sky_light" ),
            MakeEntry<scene::AnimatorComponent>( eRendering, "AnimatorComponent", "Animator", "component_menu_animator" ),
            MakeEntry<scene::SequencePlayerComponent>( eRendering, "SequencePlayerComponent", "Sequence player", "inspector_sequence_player" ),
            MakeEntry<scene::SkinnedMeshRenderer>( eRendering, "SkinnedMeshRenderer", "Skinned Mesh Renderer", "component_menu_skinned_mesh_renderer" ),
            MakeEntry<scene::MorphTargetsComponent>( eRendering, "MorphTargetsComponent", "Morph targets", "inspector_morph_targets" ),
            MakeEntry<scene::BlinkComponent>( eRendering, "BlinkComponent", "Blinking", "inspector_blink" ),
            MakeEntry<scene::LipSyncComponent>( eRendering, "LipSyncComponent", "Lip sync", "inspector_lip_sync" ),
            MakeEntry<scene::FogComponent>( eRendering, "FogComponent", "Fog", "component_menu_fog" ),
            MakeEntry<scene::CloudComponent>( eRendering, "CloudComponent", "Cloud", "volume_cloud" ),
            MakeEntry<scene::WaterRenderComponent>( eRendering, "WaterRenderComponent", "Water", "component_menu_water" ),
            MakeEntry<scene::WaterInteractorComponent>( eRendering, "WaterInteractorComponent", "Water interactor", "component_menu_water_interactor" ),
            MakeEntry<scene::WaterSimulationComponent>( eRendering, "WaterSimulationComponent", "Water simulation", "water_simulation" ),
            MakeEntry<scene::RiverComponent>( eRendering, "RiverComponent", "River", "inspector_river" ),
            MakeEntry<scene::DryAreaComponent>( eRendering, "DryAreaComponent", "Dry area", "inspector_dry_area" ),
            MakeEntry<scene::TextureRenderComponent>( eRendering, "TextureRenderComponent", "Texture Render", "component_menu_texture_render" ),
            MakeEntry<particles::ParticleSimulatorComponent>( eRendering, "ParticleSimulatorComponent", "Particle effect", "particle_effect_asset" ),
            MakeEntry<scene::GroomComponent>( eRendering, "GroomComponent", "Hair and fur", "component_menu_groom" ),
            MakeEntry<scene::SpriteRendererComponent>( eRendering, "SpriteRendererComponent", "Sprite renderer", "inspector_sprite_renderer" ),
            MakeEntry<scene::TilemapComponent>( eRendering, "TilemapComponent", "Tilemap", "inspector_tilemap" ),
            MakeEntry<scene::ShadowCaster2DComponent>( eRendering, "ShadowCaster2DComponent", "Shadow caster 2D", "inspector_shadow_caster_2d" ),
            MakeEntry<scene::DecalComponent>( eRendering, "DecalComponent", "Decal", "inspector_decal" ),
            MakeEntry<scene::ReflectionProbeComponent>( eRendering, "ReflectionProbeComponent", "Reflection probe", "inspector_reflection_probe" ),
            MakeEntry<scene::SmokeComponent>( eRendering, "SmokeComponent", "Smoke", "inspector_smoke" ),
            MakeEntry<scene::WeatherComponent>( eRendering, "WeatherComponent", "Weather", "inspector_weather" ),
            MakeEntry<scene::ProbeVolumeComponent>( eRendering, "ProbeVolumeComponent", "Probe volume", "inspector_probe_volume" ),
            MakeEntry<scene::SplineComponent>( eRendering, "SplineComponent", "Spline", "inspector_spline" ),

            MakeEntry<scene::RigidBodyComponent>( ePhysics, "RigidBodyComponent", "Rigid body", "component_menu_rigid_body" ),
            MakeEntry<scene::BoxColliderComponent>( ePhysics, "BoxColliderComponent", "Box collider" ),
            MakeEntry<scene::SphereColliderComponent>( ePhysics, "SphereColliderComponent", "Sphere collider" ),
            MakeEntry<scene::CapsuleColliderComponent>( ePhysics, "CapsuleColliderComponent", "Capsule collider" ),
            MakeEntry<scene::MeshColliderComponent>( ePhysics, "MeshColliderComponent", "Mesh collider" ),
            MakeEntry<scene::DestructibleComponent>( ePhysics, "DestructibleComponent", "Destructible", "inspector_destructible" ),
            MakeEntry<scene::NavigationSurfaceComponent>( ePhysics, "NavigationSurfaceComponent", "Navigation surface", "inspector_navigation_surface" ),
            MakeEntry<scene::NavigationAgentComponent>( ePhysics, "NavigationAgentComponent", "Navigation agent", "inspector_navigation_agent" ),
            MakeEntry<scene::VehicleComponent>( ePhysics, "VehicleComponent", "Vehicle" ),
            MakeEntry<scene::VehicleWheelComponent>( ePhysics, "VehicleWheelComponent", "Vehicle wheel" ),
        };

        // Labelled by their type name without the suffix ( "HingeJoint" ).
        scene::ForEachExtendedPhysicsComponent( [&]<typename Component>( const char *name ) {
            auto entry{ MakeEntry<Component>( ePhysics, name, name ) };
            entry.mLabel.erase( entry.mLabel.size() - kComponentSuffix.size() );
            entries.push_back( eastl::move( entry ) );
        } );

        entries.push_back( MakeEntry<scene::AudioSourceComponent>( eAudio, "AudioSourceComponent", "Audio", "component_menu_audio" ) );
        entries.push_back( MakeEntry<scene::AudioListenerComponent>( eAudio, "AudioListenerComponent", "Audio listener", "component_menu_audio_listener" ) );
        entries.push_back( MakeEntry<scene::MusicComponent>( eAudio, "MusicComponent", "Music", "inspector_music" ) );
        entries.push_back( MakeEntry<scene::EchoAreaComponent>( eAudio, "EchoAreaComponent", "Echo area", "inspector_echo_area" ) );

        entries.push_back( MakeEntry<scene::TextComponent>( eUi, "TextComponent", "Text", "component_menu_text" ) );
        entries.push_back( MakeEntry<scene::CanvasComponent>( eUi, "CanvasComponent", "Canvas", "component_menu_canvas" ) );
        entries.push_back( MakeEntry<scene::UiDocumentComponent>( eUi, "UiDocumentComponent", "UI Document", "ui_document_component" ) );

        return entries;
    }

    auto GetComponentCatalog() -> eastl::span<const ComponentEntry> {
        // Plain data and function pointers, built once.
        static const eastl::vector<ComponentEntry> kCatalog{ BuildCatalog() };
        return kCatalog;
    }

    auto FindComponentEntry( const eastl::string_view typeName ) -> const ComponentEntry * {
        const auto catalog{ GetComponentCatalog() };
        const auto entry{ eastl::find_if( catalog.begin(), catalog.end(), [typeName]( const ComponentEntry &candidate ) {
            return candidate.mTypeName == typeName;
        } ) };

        return entry == catalog.end() ? nullptr : &*entry;
    }

    auto GetCategoryName( const ComponentCategory category ) -> core::cstr {
        switch ( category ) {
            case ComponentCategory::eCore: return "Core";
            case ComponentCategory::eRendering: return "Rendering";
            case ComponentCategory::ePhysics: return "Physics";
            case ComponentCategory::eAudio: return "Audio";
            case ComponentCategory::eUi: return "UI";
        }

        return "";
    }
}// namespace mikoto::editor
