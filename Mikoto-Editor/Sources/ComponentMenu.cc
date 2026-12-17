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

#include <imgui.h>

#include <Core/Profiler.hh>
#include <Text/LocalizationService.hh>

#include <Physics/PhysicsComponentCapabilities.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Utility.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Panels/ComponentMenu.hh>

#include <Application/BehaviourInspector.hh>
#include <Application/EditorState.hh>
#include <Application/ScriptClassCatalog.hh>
#include <Application/SceneUndo.hh>

namespace mikoto::editor {
    template<typename Component>
    static auto ComponentMenuItem( EditorState& state, scene::Actor& entity, const ImGuiTextFilter& filter, core::cstr label, core::cstr translation = nullptr ) -> void {
        const eastl::string text{ translation ? MKT_LOC( translation ) : eastl::string{ label } };

        if ( !filter.PassFilter( text.c_str() ) ) {
            return;
        }

        bool available{ !entity.HasComponent<Component>() };

        if constexpr ( eastl::is_base_of_v<scene::JointComponent, Component> ) {
            scene::ForEachJointComponent( [&]<typename T>( const char* ) {
                available &= !entity.HasComponent<T>();
            } );
        }

        // Physics components the scene's engine cannot simulate are greyed out.
        if constexpr ( static_cast<bool>( physics::GetComponentCapability<Component>() ) ) {
            const auto *bridge{ state.mActiveScene ? state.mActiveScene->GetPhysics() : nullptr };
            available &= !bridge || physics::IsComponentSupported<Component>( bridge->GetCapabilities() );
        }

        ImGui::PushID( label );

        if ( ImGui::MenuItem( text.c_str(), nullptr, false, available ) ) {
            eastl::string undoLabel{ MKT_LOC( "undo_add_component" ) };
            undoLabel += " ";
            undoLabel += text;

            const core::u64 id{ entity.GetComponent<scene::TagComponent>().GetGuid() };
            const ScopedActorEdit edit{ state, undoLabel, eastl::span<const core::u64>{ &id, 1 } };
            auto& component{ entity.AddComponent<Component>() };

            if constexpr ( eastl::is_same_v<Component, scene::TextComponent> ) {
                component.SetSize( 12 );
                component.SetContents( "Example" );
                component.SetSpacing( 1 );
            }

            ImGui::CloseCurrentPopup();
        }

        ImGui::PopID();
    }

    auto DrawAddComponentMenu( EditorState& state, scene::Actor* entity ) -> void {
        if ( !entity ) {
            return;
        }

        static ImGuiTextFilter filter{};
        imgui::widget::SearchFilter( "##ComponentSearch", filter,
            MKT_LOC( "hierarchy_search_filter" ), 220.0f );

        if ( filter.IsActive() || ImGui::BeginMenu( "Core" ) ) {
            ComponentMenuItem<scene::TransformComponent>( state, *entity, filter, "Transform" );

            if ( !filter.IsActive() ) {
                ImGui::EndMenu();
            }
        }

        if ( filter.IsActive() || ImGui::BeginMenu( "Rendering" ) ) {
            ComponentMenuItem<scene::MeshComponent>( state, *entity, filter, "Mesh", "component_menu_mesh" );
            ComponentMenuItem<scene::VideoComponent>( state, *entity, filter, "Video" );
            ComponentMenuItem<scene::MaterialComponent>( state, *entity, filter, "Physical Material", "component_menu_physical_material" );
            ComponentMenuItem<scene::SkyboxMaterialComponent>( state, *entity, filter, "Skybox Material", "component_menu_skybox_material" );
            ComponentMenuItem<scene::PostProcessMaterialComponent>( state, *entity, filter, "Post-Process Material", "component_menu_post_process_material" );
            ComponentMenuItem<scene::CameraComponent>( state, *entity, filter, "Camera", "component_menu_camera" );
            ComponentMenuItem<scene::SpringArmComponent>( state, *entity, filter, "Spring arm", "inspector_spring_arm" );
            ComponentMenuItem<scene::LightComponent>( state, *entity, filter, "Lighting", "component_menu_lighting" );
            ComponentMenuItem<scene::SkyLightComponent>( state, *entity, filter, "Sky Light", "hierarchy_sky_light" );
            ComponentMenuItem<scene::AnimatorComponent>( state, *entity, filter, "Animator", "component_menu_animator" );
            ComponentMenuItem<scene::SkinnedMeshRenderer>( state, *entity, filter, "Skinned Mesh Renderer", "component_menu_skinned_mesh_renderer" );
            ComponentMenuItem<scene::FogComponent>( state, *entity, filter, "Fog", "component_menu_fog" );
            ComponentMenuItem<scene::CloudComponent>( state, *entity, filter, "Cloud", "volume_cloud" );
            ComponentMenuItem<scene::WaterRenderComponent>( state, *entity, filter, "Water", "component_menu_water" );
            ComponentMenuItem<scene::WaterInteractorComponent>( state, *entity, filter, "Water interactor" );
            ComponentMenuItem<scene::WaterSimulationComponent>( state, *entity, filter, "Water simulation", "water_simulation" );
            ComponentMenuItem<scene::TextureRenderComponent>( state, *entity, filter, "Texture Render", "component_menu_texture_render" );
            ComponentMenuItem<scene::ParticleSimulatorComponent>( state, *entity, filter, "Particle effect", "particle_effect_asset" );
            ComponentMenuItem<scene::GroomComponent>( state, *entity, filter, "Hair and fur", "component_menu_groom" );
            ComponentMenuItem<scene::SpriteRendererComponent>( state, *entity, filter, "Sprite renderer", "inspector_sprite_renderer" );
            ComponentMenuItem<scene::TilemapComponent>( state, *entity, filter, "Tilemap", "inspector_tilemap" );
            ComponentMenuItem<scene::DecalComponent>( state, *entity, filter, "Decal", "inspector_decal" );
            ComponentMenuItem<scene::ReflectionProbeComponent>( state, *entity, filter, "Reflection probe", "inspector_reflection_probe" );

            if ( !filter.IsActive() ) {
                ImGui::EndMenu();
            }
        }

        if ( filter.IsActive() || ImGui::BeginMenu( "Physics" ) ) {
            ComponentMenuItem<scene::RigidBodyComponent>( state, *entity, filter, "Rigid body", "component_menu_rigid_body" );
            ComponentMenuItem<scene::BoxColliderComponent>( state, *entity, filter, "Box collider" );
            ComponentMenuItem<scene::SphereColliderComponent>( state, *entity, filter, "Sphere collider" );
            ComponentMenuItem<scene::CapsuleColliderComponent>( state, *entity, filter, "Capsule collider" );
            ComponentMenuItem<scene::MeshColliderComponent>( state, *entity, filter, "Mesh collider" );
            ComponentMenuItem<scene::VehicleComponent>( state, *entity, filter, "Vehicle" );
            ComponentMenuItem<scene::VehicleWheelComponent>( state, *entity, filter, "Vehicle wheel" );
            scene::ForEachExtendedPhysicsComponent( [&]<typename T>( const char* name ) {
                eastl::string label{ name };
                label.erase( label.size() - eastl::string_view{ "Component" }.size() );
                ComponentMenuItem<T>( state, *entity, filter, label.c_str() );
            } );

            if ( !filter.IsActive() ) {
                ImGui::EndMenu();
            }
        }

        if ( filter.IsActive() || ImGui::BeginMenu( "Audio" ) ) {
            ComponentMenuItem<scene::AudioSourceComponent>( state, *entity, filter, "Audio", "component_menu_audio" );
            ComponentMenuItem<scene::AudioListenerComponent>( state, *entity, filter, "Audio listener", "component_menu_audio_listener" );

            if ( !filter.IsActive() ) {
                ImGui::EndMenu();
            }
        }

        // The project's behaviour classes ( Unity lists scripts with the components ).
        if ( filter.IsActive() || ImGui::BeginMenu( "Scripting" ) ) {
            if ( const auto* entry{ BehaviourInspector::DrawAddMenu( *entity, filter ) } ) {
                eastl::string undoLabel{ MKT_LOC( "undo_add_component" ) };
                undoLabel += " ";
                undoLabel += entry->mSchema.mClassName;

                const core::u64 id{ entity->GetComponent<scene::TagComponent>().GetGuid() };
                const ScopedActorEdit edit{ state, undoLabel, eastl::span<const core::u64>{ &id, 1 } };
                BehaviourInspector::AddBehaviour( *entity, *entry );
                ImGui::CloseCurrentPopup();
            }

            if ( !filter.IsActive() ) {
                ImGui::EndMenu();
            }
        }

        if ( filter.IsActive() || ImGui::BeginMenu( "UI" ) ) {
            ComponentMenuItem<scene::TextComponent>( state, *entity, filter, "Text", "component_menu_text" );
            ComponentMenuItem<scene::CanvasComponent>( state, *entity, filter, "Canvas", "component_menu_canvas" );
            ComponentMenuItem<scene::UiDocumentComponent>( state, *entity, filter, "UI Document", "ui_document_component" );

            if ( !filter.IsActive() ) {
                ImGui::EndMenu();
            }
        }
    }
}// namespace mikoto::editor
