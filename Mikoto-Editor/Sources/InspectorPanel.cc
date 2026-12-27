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

#include <array>
#include <cstring>
#include <exception>
#include <tuple>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/optional.h>
#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/type_traits.h>

#include <glm/gtc/type_ptr.hpp>

#include <nlohmann/json.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>
#include <Animation/Skeleton.hh>
#include <Animation/SkinnedAnimation.hh>

#include <Application/FogInspector.hh>
#include <Application/LightSourceWidgets.hh>
#include <Application/MaterialProperties.hh>
#include <Application/OpenPbrProperties.hh>
#include <Application/ParticleProperties.hh>
#include <Application/ProjectCreationDialog.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/ShaderProperties.hh>
#include <Application/RendererTools.hh>
#include <Application/TagsAndLayersEditor.hh>
#include <Application/VideoMaterialProperties.hh>
#include <Application/WaterInspector.hh>
#include <Application/TerrainProperties.hh>

#include <Assets/AssetModel.hh>
#include <Assets/AssetRegistryService.hh>

#include <Audio/AudioListener.hh>
#include <Audio/AudioService.hh>
#include <Audio/Utility.hh>

#include <Core/Core.hh>
#include <Text/LocalizationService.hh>
#include <Core/Platform.hh>
#include <Core/Profiler.hh>
#include <Engine/RuntimeConsole.hh>
#include <Core/Types.hh>

#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Application/AlembicImport.hh>
#include <Application/AnimationAssignment.hh>
#include <Application/AnimatorInspector.hh>
#include <Application/BehaviourInspector.hh>
#include <Application/SpriteInspector.hh>
#include <Application/TextInspector.hh>
#include <Application/DecalInspector.hh>
#include <Application/DestructibleInspector.hh>
#include <Application/WeatherInspector.hh>
#include <Application/ProbeVolumeInspector.hh>
#include <Application/ReflectionProbeInspector.hh>
#include <Application/SceneUndo.hh>
#include <Application/CameraShakeInspector.hh>
#include <Application/SequenceKeyMenu.hh>
#include <Application/SequencePlayerInspector.hh>
#include <Application/NetworkActorInspector.hh>
#include <Application/SpringArmInspector.hh>
#include <Application/UiDocumentInspector.hh>
#include <Application/EditorState.hh>

#include <Logging/Logger.hh>

#include <Material/Utility.hh>

#include <Math/Math.hh>

#include <Memory/Allocator.hh>

#include <Panels/AudioPanel.hh>
#include <Panels/ComponentMenu.hh>
#include <Panels/InspectorPanel.hh>

#include <Physics/PhysicsComponentCapabilities.hh>
#include <Physics/PhysicsSceneBridge.hh>

#include <Renderer/Core/AtmosphereParameters.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleWorldSystem.hh>
#include <Renderer/RayTracing/RayTracing.hh>

#include <Scene/Components/TextureCapture.hh>
#include <Scene/Components/VideoScreen.hh>
#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Component.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/TagsAndLayers.hh>
#include <Scene/Utility.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

#include <Threading/TaskService.hh>

#include <Material/VideoMaterial.hh>

namespace mikoto::editor {

    using namespace mikoto::imgui;
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer;
    using namespace mikoto::renderer::rhi;
    using namespace filesystem;


    // The scene's physics may be missing ( no engine could simulate it ): no error, nothing to refresh.
    static auto GetPhysicsError( const scene::World *scene, const scene::Actor &entity ) -> const char * {
        const auto *bridge{ scene ? scene->GetPhysics() : nullptr };
        return bridge ? bridge->GetColliderError( entity.Get() ) : "";
    }

    static auto RefreshPhysics( const scene::World *scene, scene::Actor &entity ) -> void {
        if ( auto *bridge{ scene ? scene->GetPhysics() : nullptr } ) {
            bridge->AddCollider( &entity );
        }
    }

    /** A physics component the scene's engine cannot simulate stays on its actor, with this
     * warning; the simulation skips it.
     */
    template<typename ComponentType>
    static auto DrawPhysicsSupportWarning( const scene::World *scene ) -> void {
        constexpr auto needed{ physics::GetComponentCapability<ComponentType>() };

        if constexpr ( static_cast<bool>( needed ) ) {
            const auto *bridge{ scene ? scene->GetPhysics() : nullptr };

            if ( !bridge || physics::IsComponentSupported<ComponentType>( bridge->GetCapabilities() ) ) {
                return;
            }

            // Name the first missing capability.
            const auto missing{ needed & ~bridge->GetCapabilities() };

            for ( const auto &entry: physics::kPhysicsCapabilityNames ) {
                if ( static_cast<bool>( missing & entry.mCapability ) ) {
                    ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
                    ImGui::TextWrapped( MKT_LOC( "inspector_physics_unsupported" ).c_str(), bridge->GetEngine().GetName().data(), entry.mName );
                    ImGui::PopStyleColor();
                    return;
                }
            }
        }
    }

    /** What a joint does differently in a 2D scene. */
    template<typename ComponentType>
    static auto DrawPhysics2DNote( const scene::World *scene ) -> void {
        constexpr bool isHinge{ eastl::is_same_v<ComponentType, scene::HingeJointComponent> };
        constexpr bool isSlider{ eastl::is_same_v<ComponentType, scene::SliderJointComponent> };

        if constexpr ( isHinge || isSlider ) {
            const auto *bridge{ scene ? scene->GetPhysics() : nullptr };

            if ( bridge && physics::HasCapabilities( bridge->GetCapabilities(), physics::PhysicsCapabilityFlagsBits::Simulation2D ) ) {
                ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                ImGui::TextWrapped( "%s", MKT_LOC( isHinge ? "inspector_physics_hinge_2d" : "inspector_physics_slider_2d" ).c_str() );
                ImGui::PopStyleColor();
            }
        }
    }

    template<typename ComponentType>
    static auto DrawComponent(
        InspectorPanel &panel,
        const eastl::string_view componentLabel,
        scene::Actor &entity,
        const InspectorPanel::ComponentUIFunc &uiFunc,
        const bool hasRemoveButton = true ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        constexpr ImGuiTreeNodeFlags treeNodeFlags{
            ImGuiTreeNodeFlags_DefaultOpen |
            ImGuiTreeNodeFlags_Framed |
            ImGuiTreeNodeFlags_SpanAvailWidth |
            ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen |
            ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_ClipLabelForTrailingButton
        };

        if ( entity.HasComponent<ComponentType>() ) {
            ImGui::PushID( static_cast<core::i32>( entt::type_hash<ComponentType>::value() ) );
            bool removeComponent{ false };

            ImGui::PushStyleColor( ImGuiCol_Header, ImGui::GetStyleColorVec4( ImGuiCol_TableHeaderBg ) );
            ImGui::PushStyleColor( ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4( ImGuiCol_ButtonHovered ) );

            const bool componentNodeOpen{ ImGui::TreeNodeEx( "##Component", treeNodeFlags, "%s", componentLabel.data() ) };
            const ImVec2 headerMin{ ImGui::GetItemRectMin() };
            const ImVec2 headerMax{ ImGui::GetItemRectMax() };

            imgui::SetCursorHandOnLastItemHovered();

            ImGui::PopStyleColor( 2 );

            if ( hasRemoveButton ) {
                constexpr float inset{ 2.0f };
                const float buttonSize{ headerMax.y - headerMin.y - inset * 2.0f };
                ImGui::SameLine();
                ImGui::SetCursorScreenPos( { eastl::min( headerMax.x, ImGui::GetWindowDrawList()->GetClipRectMax().x ) - buttonSize, headerMin.y + inset } );
                const bool openOptions{ imgui::widget::IconButton( "Options", ICON_MD_SETTINGS, { buttonSize, buttonSize } ) };

                if ( openOptions ) {
                    ImGui::OpenPopup( "##DrawComponent_ButtonPopUp" );
                }

                imgui::SetCursorHandOnLastItemHovered();

                if ( ImGui::BeginPopup( "##DrawComponent_ButtonPopUp" ) ) {
                    if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "inspector_remove_component", "Remove Component" ).c_str() ) ) {
                        removeComponent = true;
                        ImGui::CloseCurrentPopup();
                    }

                    ImGui::EndPopup();
                }
            }

            if ( componentNodeOpen ) {
                ImGui::PushStyleVar( ImGuiStyleVar_IndentSpacing, ImGui::GetFontSize() * 0.5f );
                ImGui::TreePush( "##Body" );
                DrawPhysicsSupportWarning<ComponentType>( panel.GetActiveScene() );
                DrawPhysics2DNote<ComponentType>( panel.GetActiveScene() );
                ( panel.*uiFunc )( entity );
                ImGui::TreePop();
                ImGui::PopStyleVar();
            }

            if ( removeComponent ) {
                entity.RemoveComponent<ComponentType>();
            }

            ImGui::PopID();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
        }
    }

    static auto DrawTextureProperties( const renderer::rhi::ITexture &texture ) -> void {
        // Auto-sized tooltip windows need content-sized columns, rather than
        // stretch columns whose width depends on the window being measured.
        if ( !ImGui::BeginTable( "TextureProperties", 2, ImGuiTableFlags_SizingFixedFit ) ) {
            return;
        }

        const auto row{ []( const char *label, const eastl::string &value ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", label );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( value.c_str() );
        } };
        const auto samples{ 1u << core::as<core::u32>( texture.GetSampleCount() ) };
        row( MKT_LOC( "inspector_dimensions" ).c_str(), string::Format( "{} x {}", texture.GetWidth(), texture.GetHeight() ) );
        row( MKT_LOC( "inspector_format" ).c_str(), renderer::rhi::GetFormatInfo( texture.GetFormat() ).mName );
        row( MKT_LOC( "inspector_mip_levels" ).c_str(), string::Format( "{}", texture.GetMipLevelCount() ) );
        // Storage counts compressed blocks, all mips and cube faces. Driver
        // allocation alignment is backend-dependent, so label this an estimate.
        row( MKT_LOC( "inspector_gpu_data_estimated" ).c_str(), string::Format( "{:.2f} MiB", texture.GetStorageSizeBytes() * core::as<core::f64>( samples ) / ( 1024.0 * 1024.0 ) ) );
        row( "MSAA", samples == 1 ? eastl::string{ MKT_LOC( "inspector_off" ).c_str() } : string::Format( "{}x", samples ) );
        ImGui::EndTable();
    }

    static auto ShowTextureHoverTooltip( const renderer::rhi::TextureHandle &texture ) -> void {
        MKT_BEGIN_PROFILER();
        // A tooltip can own an auto-sized platform viewport. Measure its parent
        // before BeginTooltip so the preview cannot resize its own size limit.
        const ImVec2 available{ ImGui::GetWindowViewport()->WorkSize };

        if ( !imgui::widget::BeginItemTooltip() ) {
            return;
        }

        if ( texture ) {
            // Fit the longest edge while preserving rectangular texture proportions.
            const core::f32 edge{ eastl::min( ImGui::GetFontSize() * 16.0f,
                eastl::min( available.x * 0.5f, available.y * 0.4f ) ) };
            const core::f32 longest{ core::as<core::f32>( eastl::max( texture->GetWidth(), texture->GetHeight() ) ) };

            if ( longest > 0.0f ) {
                imgui::widget::Image( texture,
                    { edge * texture->GetWidth() / longest, edge * texture->GetHeight() / longest } );
            }

            ImGui::Separator();
            DrawTextureProperties( *texture );
        }
        else {
            ImGui::TextUnformatted( MKT_LOC( "inspector_click_me_to_load_a_texture" ).c_str() );
        }

        imgui::widget::EndItemTooltip();
    }

    static auto UpdateMaterialTexture( material::SurfaceMaterial &standardMat, material::MapType mapType ) -> void {
        MKT_BEGIN_PROFILER();
        const std::initializer_list<filesystem::FileDialogPair> filters{
            { MKT_LOC( "inspector_textures" ).c_str(), "jpg,jpeg,png" },
            { "JPG", "jpg" },
            { "JPEG", "jpeg" },
            { "PNG", "png" }
        };

        const filesystem::Path path{ filesystem::OpenFileDialog( filters ) };

        if ( !path.IsEmpty() ) {
            auto texture{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( path, material::GetTextureKind( mapType ) ) };

            if ( texture.IsReady() ) {
                standardMat.SetTexture( mapType, texture );
            }
        }
    }

    static auto LoadMaterialTexture( material::SkyboxMaterial &skyboxMat, material::SkyboxFace face ) -> void {
        MKT_BEGIN_PROFILER();
        const std::initializer_list<filesystem::FileDialogPair> filters{
            { MKT_LOC( "inspector_textures" ).c_str(), "jpg,jpeg,png" },
            { "JPG", "jpg" },
            { "JPEG", "jpeg" },
            { "PNG", "png" }
        };

        const filesystem::Path path{ filesystem::OpenFileDialog( filters ) };

        if ( !path.IsEmpty() ) {
            auto textureHandle{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( path, renderer::rhi::TextureDimension::eTexture2D ) };

            if ( textureHandle.IsReady() ) {
                skyboxMat.SetFace( face, textureHandle );
            }
        }
    }

    static auto LoadMaterialTexture( material::SkyboxMaterial &skyboxMat ) -> void {
        MKT_BEGIN_PROFILER();
        const std::initializer_list<filesystem::FileDialogPair> filters{
            { MKT_LOC( "inspector_textures" ).c_str(), "jpg,jpeg,png,hdr,ktx2" },
            { "JPG", "jpg" },
            { "JPEG", "jpeg" },
            { "PNG", "png" },
            { "HDR", "hdr" }
        };

        const filesystem::Path path{ filesystem::OpenFileDialog( filters ) };

        if ( !path.IsEmpty() ) {
            auto textureHandle{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( path, renderer::rhi::TextureDimension::eTexture2D ) };

            if ( textureHandle.IsReady() ) {
                skyboxMat.SetEquirectangular( textureHandle );
            }
        }
    }

    static auto DrawMaterialTextureSlot( material::SurfaceMaterial &material, material::MapType type, const char *label ) -> void {
        ImGui::PushID( core::as<core::i32>( type ) );
        ImGui::TextUnformatted( label );
        imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 0.0f };
        imgui::ImGuiScopedStyleVar cellPadding{ ImGuiStyleVar_CellPadding, ImVec2{ 0.0f, 3.0f } };
        const float spacing{ ImGui::GetStyle().ItemSpacing.x };
        const float previewSize{ ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.y };

        // Keep texture actions in their own row; factors below can use the full panel width.
        if ( ImGui::BeginTable( "TextureSlot", 3, ImGuiTableFlags_SizingStretchProp ) ) {
            ImGui::TableSetupColumn( "Preview", ImGuiTableColumnFlags_WidthFixed, previewSize + spacing );
            ImGui::TableSetupColumn( "Texture", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Clear", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() + spacing );
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );

            auto texture{ material.GetTexture( type ) };
            const auto path{ material.GetTexturePath( type ) };
            const bool assigned{ texture || !path.IsEmpty() };
            const auto preview{ texture ? texture : asset::AssetRegistryService::Get()->GetDummyTexture() };
            bool choose{};
            {
                imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 2.0f, 2.0f } };
                choose = imgui::widget::PushImageButton( "Preview", imgui::ImGuiService::Get()->GetTextureID( preview ),
                    ImVec2{ previewSize - 4.0f, previewSize - 4.0f } );
            }

            const auto acceptTextureDrop{ [&]() {
                if ( ImGui::BeginDragDropTarget() ) {
                    if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                        const filesystem::Path droppedPath{ static_cast<cstr>( payload->Data ) };
                        auto loaded{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( droppedPath, material::GetTextureKind( type ) ) };

                        if ( loaded.IsReady() ) {
                            material.SetTexture( type, loaded );
                        }
                    }

                    ImGui::EndDragDropTarget();
                }
            } };
            acceptTextureDrop();
            ShowTextureHoverTooltip( texture );

            ImGui::TableSetColumnIndex( 1 );
            const eastl::string caption{ path.IsEmpty()
                                             ? MKT_LOC( assigned ? "material_editor_replace" : "material_editor_choose_texture" )
                                             : path.GetFilename() };
            const auto buttonLabel{ string::Format( "{}###Choose", caption ) };
            choose |= ImGui::Button( buttonLabel.c_str(), ImVec2{ -1.0f, 0.0f } );
            acceptTextureDrop();

            if ( !path.IsEmpty() ) {
                imgui::widget::ItemTooltip( "%s", path.GetC_Str() );
            }

            bool use{ material.IsTextureUsed( type ) };

            if ( DrawInlineSwitch( imgui::widget::LocalizedLabel( "inspector_use_texture", "UseTexture" ), use ) ) {
                material.UseTexture( type, use );
            }

            ImGui::TableSetColumnIndex( 2 );
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + spacing );
            ImGui::BeginDisabled( !assigned );

            if ( imgui::widget::IconButton( "Clear", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                material.RemoveTexture( type );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_remove_texture" ).c_str() );
            ImGui::EndDisabled();
            ImGui::EndTable();

            if ( choose ) {
                UpdateMaterialTexture( material, type );
            }
        }

        ImGui::PopID();
    }

    static auto EditMaterial( EditorState &state, core::u64 actor, scene::MaterialComponent &component, bool readOnly ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto *material{ core::checked_cast<material::SurfaceMaterial *>( component.GetMaterial().GetPtr() ) };

        if ( material == nullptr ) {
            return;
        }

        // Share a label column across the header and UV properties, including translated labels.
        const auto &style{ ImGui::GetStyle() };
        const float actionSize{ ImGui::GetFrameHeight() };
        const float rowWidth{ glm::max( 1.0f, ImGui::GetContentRegionAvail().x - style.ItemSpacing.x ) };
        const ImVec2 cellPadding{ style.ItemSpacing.x * 0.5f, style.CellPadding.y };
        float labelWidth{};

        for ( const char *label: { MKT_LOC( "inspector_material_name" ).c_str(), "UV tiling", "UV offset" } ) {
            labelWidth = glm::max( labelWidth, ImGui::CalcTextSize( label ).x );
        }

        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, cellPadding );

        if ( ImGui::BeginTable( "##MaterialHeader", 2,
                 ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX,
                 { rowWidth, 0.0f } ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthFixed, labelWidth );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "inspector_material_name" ).c_str() );

            ImGui::TableNextColumn();
            // The name yields space to both actions while preserving the right gutter.
            ImGui::SetNextItemWidth( glm::max( 1.0f, ImGui::GetContentRegionAvail().x - 2.0f * ( actionSize + style.ItemSpacing.x ) ) );
            ( void )imgui::widget::InputText( material->GetName(), true );

            ImGui::SameLine();

            if ( imgui::widget::IconButton( "MakeUniqueMaterial", ICON_MD_CONTENT_COPY, { actionSize, actionSize } ) ) {
                // Undoable: a material merged on import can be split off again and back.
                const ScopedActorEdit edit{ state, MKT_LOC( "undo_make_material_unique" ), eastl::span<const core::u64>{ &actor, 1 } };
                component.SetMaterial( material::SurfaceMaterialHandle::New( *material ) );
                component.SetIsInternal( false );
                material = core::checked_cast<material::SurfaceMaterial *>( component.GetMaterial().GetPtr() );
            }

            imgui::SetCursorHandOnLastItemHovered();
            imgui::widget::TooltipText( MKT_LOC( "inspector_create_an_independent_material_for_this_entity_otherwise_edits_affect" ) );

            ImGui::SameLine();
            // Imported materials become saveable after making an independent copy.
            ImGui::BeginDisabled( component.IsInternal() || readOnly );

            if ( imgui::widget::IconButton( "SaveMaterial", ICON_MD_SAVE_ALT, { actionSize, actionSize } ) ) {
                const std::initializer_list<filesystem::FileDialogPair> filters{
                    { MKT_LOC( "inspector_material" ).c_str(), filesystem::kMikotoMaterialExtension.data() }
                };
                filesystem::Path materialPath{ SaveFileDialog( material->GetName(), filters ) };

                if ( !materialPath.IsEmpty() ) {
                    ( void )asset::AssetRegistryService::Get()->SerializeMaterial( material::MaterialHandle::Create( material ), materialPath );
                }
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::EndDisabled();
            imgui::widget::TooltipText( MKT_LOC( "inspector_save_material" ) );

            ImGui::EndTable();
        }

        ImGui::PopStyleVar();

        // The shading model and UV transform sit straight under the name, without a heading.
        DrawSurfaceModel( *material );

        auto uvTransform{ material->GetUvTransform() };
        bool uvChanged{};
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, cellPadding );

        if ( ImGui::BeginTable( "##MaterialUV", 2,
                 ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX,
                 { rowWidth, 0.0f } ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthFixed, labelWidth );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( "UV tiling" );
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );
            uvChanged |= DrawFloatVectorProperty( "##UVTiling", &uvTransform.x, 2, { 0, 0 }, "%.3f", false );

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( "UV offset" );
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth( -1.0f );
            uvChanged |= DrawFloatVectorProperty( "##UVOffset", &uvTransform.z, 2, { 0, 0 }, "%.3f", false );

            ImGui::EndTable();
        }

        ImGui::PopStyleVar();

        if ( uvChanged ) {
            material->SetUvTransform( uvTransform );
        }

        auto decalChannels{ material->GetDecalChannels() };

        if ( DecalInspector::DrawDecalResponse( decalChannels ) ) {
            material->SetDecalChannels( decalChannels );
        }

        (void)WeatherInspector::DrawWeatherResponse( *material );

        DrawOpenPbrProperties( *material, [material]( material::MapType type, core::cstr label ) {
            DrawMaterialTextureSlot( *material, type, label );
        } );
        DrawSurfaceDetail( *material );
    }

    static auto DrawComponentButton( EditorState &state, scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( entity == nullptr ) {
            return;
        }

        imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, 1.0f };
        imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 11.0f, 11.0f } };
        imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 12.0f, 12.0f } };

        const ImVec2 buttonSize{ ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + 8.0f };

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_add_component", "Add component" ).c_str(), buttonSize ) ) {
            ImGui::OpenPopup( "AddComponentButtonPopup" );
        }

        if ( ImGui::BeginPopup( "AddComponentButtonPopup" ) ) {
            DrawAddComponentMenu( state, entity );
            ImGui::EndPopup();
        }
    }

    // A label, the explanation shown when the label is hovered, and the value right-aligned.
    static auto MeshInfoRow( core::cstr labelKey, core::cstr tooltipKey, const eastl::string &value ) -> void {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextWrapped( "%s", MKT_LOC( labelKey ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( tooltipKey ).c_str() );

        ImGui::TableNextColumn();
        const core::f32 width{ ImGui::CalcTextSize( value.c_str() ).x };
        const core::f32 available{ ImGui::GetContentRegionAvail().x };

        if ( width <= available ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + available - width );
            ImGui::TextUnformatted( value.c_str() );
        }
        else {
            ImGui::TextWrapped( "%s", value.c_str() );
        }
    }

    // A collapsing section whose header explains itself when hovered.
    static auto MeshInfoHeader( core::cstr labelKey, core::cstr id, core::cstr tooltipKey ) -> bool {
        const bool open{ ImGui::TreeNodeEx( imgui::widget::LocalizedLabel( labelKey, id ).c_str() ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( tooltipKey ).c_str() );
        return open;
    }

    static auto BeginMeshInfoTable( core::cstr id ) -> bool {
        if ( !ImGui::BeginTable( id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "##Label", ImGuiTableColumnFlags_WidthStretch, 3.0f );
        ImGui::TableSetupColumn( "##Value", ImGuiTableColumnFlags_WidthStretch, 2.0f );
        return true;
    }

    static auto DrawImportedMeshTransform( const core::float4x4 &transform ) -> void {
        if ( ImGui::BeginTable( "ImportedTransform", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame ) ) {
            for ( core::usize row{}; row < 4; ++row ) {
                ImGui::TableNextRow();

                for ( core::usize column{}; column < 4; ++column ) {
                    ImGui::TableNextColumn();
                    ImGui::Text( "%.3f", transform[column][row] );
                }
            }

            ImGui::EndTable();
        }
    }

    static auto DrawVec3Transform( const std::string_view label, glm::vec3 &data, const float resetValue = 0.0f ) -> bool {
        MKT_BEGIN_PROFILER();
        const glm::vec3 original{ data };
        ImGui::PushID( label.data(), label.data() + label.size() );
        ImGui::BeginGroup();

        const float available{ ImGui::GetContentRegionAvail().x };
        const float startX{ ImGui::GetCursorPosX() };
        const float labelWidth{ glm::min( 100.0f, available * 0.27f ) };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( label.data(), label.data() + label.size() );
        // Narrow inspectors put the label above the controls instead of clipping Z.
        if ( available >= 340.0f ) {
            ImGui::SameLine( startX + labelWidth );
        }

        constexpr float innerGap{ 2.0f };
        constexpr float axisGap{ 6.0f };
        const float buttonWidth{ ImGui::GetFontSize() + 6.0f };
        const float axisWidth{ ( ImGui::GetContentRegionAvail().x - axisGap * 2.0f ) / 3.0f };
        const float inputWidth{ glm::max( 1.0f, axisWidth - buttonWidth - innerGap ) };
        constexpr const char *axes[]{ "X", "Y", "Z" };
        const ImVec4 colors[]{ { 0.48f, 0.16f, 0.16f, 1.0f }, { 0.18f, 0.38f, 0.16f, 1.0f }, { 0.16f, 0.24f, 0.46f, 1.0f } };
        const ImVec4 hoveredColors[]{ { 0.58f, 0.22f, 0.22f, 1.0f }, { 0.24f, 0.48f, 0.22f, 1.0f }, { 0.22f, 0.31f, 0.56f, 1.0f } };

        for ( int axis{}; axis < 3; ++axis ) {
            if ( axis != 0 ) {
                ImGui::SameLine( 0.0f, axisGap );
            }

            ImGui::PushID( axis );
            ImGui::PushStyleColor( ImGuiCol_Button, colors[axis] );
            ImGui::PushStyleColor( ImGuiCol_ButtonHovered, hoveredColors[axis] );
            ImGui::PushStyleColor( ImGuiCol_ButtonActive, colors[axis] );

            // Leave the compact button's full width available for centering its axis letter.
            // https://github.com/ocornut/imgui/blob/v1.92.9b-docking/imgui_widgets.cpp (ButtonEx)
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{ 0.0f, ImGui::GetStyle().FramePadding.y } );

            if ( ImGui::Button( axes[axis], { buttonWidth, ImGui::GetFrameHeight() } ) ) {
                data[axis] = resetValue;
            }

            ImGui::PopStyleVar();
            imgui::SetCursorHandOnLastItemHovered();
            ImGui::PopStyleColor( 3 );
            ImGui::SameLine( 0.0f, innerGap );
            ImGui::SetNextItemWidth( inputWidth );
            ImGui::DragFloat( "##value", &data[axis], resetValue == 1.0f ? 0.01f : 0.1f, 0.0f, 0.0f, "%.3f" );
            ImGui::PopID();
        }

        ImGui::EndGroup();
        ImGui::PopID();
        return data != original;
    }

    static auto DrawVisibilityCheckBox( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( entity == nullptr ) {
            return;
        }

        // All entities are guaranteed to have a TagComponent
        scene::TagComponent &tagComponent{ entity->GetComponent<scene::TagComponent>() };

        bool isActive{ tagComponent.IsActive() };

        if ( imgui::widget::ToggleSwitch( "##TagCompCheckbox", isActive ) ) {
            tagComponent.SetActive( isActive );
        }
    }

    // The Static flag, right of the name ( Unity's place for it ): baked reflection probes capture
    // only static actors.
    static auto DrawStaticCheckBox( scene::Actor *entity ) -> void {
        auto &tagComponent{ entity->GetComponent<scene::TagComponent>() };
        bool isStatic{ tagComponent.IsStatic() };

        if ( DrawInlineSwitch( MKT_LOC( "inspector_static" ), isStatic ) ) {
            tagComponent.SetStatic( isStatic );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_static_help" ).c_str() );
    }

    // Two of these fill a row; a little taller than other buttons.
    static auto GetHalfRowButtonSize() -> ImVec2 {
        constexpr core::f32 kHeight{ 1.3f };// in frame heights

        return { ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f, ImGui::GetFrameHeight() * kHeight };
    }

    // A combo that takes half the row, its name before it.
    static auto BeginHalfRowCombo( core::cstr label, core::cstr preview, core::f32 width ) -> bool {
        const auto comboWidth{ width - ImGui::CalcTextSize( label, nullptr, true ).x - ImGui::GetStyle().ItemInnerSpacing.x };
        return ImGui::BeginCombo( InlineLabel( label, comboWidth ).c_str(), preview );
    }

    // The actor's tag and layer on one row under the name, where Unity's Inspector has them. The
    // project's table lists them ( Project Settings > Tags and layers ); a tag the project no longer
    // has stays on the actor until another is picked.
    static auto DrawTagAndLayer( scene::Actor *entity ) -> void {
        auto &tagComponent{ entity->GetComponent<scene::TagComponent>() };
        const auto &table{ scene::ProjectTagsAndLayers::Get() };
        const auto half{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };

        const auto &current{ tagComponent.GetActorTag() };
        const eastl::string shown{ current.empty() ? eastl::string{ scene::kUntagged } : current };

        if ( BeginHalfRowCombo( imgui::widget::LocalizedLabel( "inspector_tag" ).c_str(), shown.c_str(), half ) ) {
            if ( const auto picked{ DrawTagChoices( current ) } ) {
                tagComponent.SetActorTag( *picked );
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_tag_help" ).c_str() );
        ImGui::SameLine();

        const auto layer{ tagComponent.GetLayer() };

        if ( BeginHalfRowCombo( imgui::widget::LocalizedLabel( "inspector_layer" ).c_str(), GetLayerLabel( table, layer ).c_str(), half ) ) {
            if ( const auto picked{ DrawLayerChoices( layer ) } ) {
                tagComponent.SetLayer( *picked );
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_layer_help" ).c_str() );
    }

    // The width the Static switch takes after the name: its pill, its label and the gap before it.
    MKT_NODISCARD static auto GetStaticCheckBoxWidth() -> core::f32 {
        const auto &style{ ImGui::GetStyle() };
        return imgui::widget::GetToggleSwitchWidth() + style.ItemInnerSpacing.x + ImGui::CalcTextSize( MKT_LOC( "inspector_static" ).c_str() ).x + style.ItemSpacing.x;
    }

    static auto BeginLightPropertiesTable( core::cstr id ) -> bool {
        constexpr ImGuiTableFlags tableFlags{ ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX };

        if ( !ImGui::BeginTable( id, 2, tableFlags ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthFixed );
        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch );
        return true;
    }

    static auto LightPropertyRow( core::cstr labelKey, core::cstr helpKey = nullptr ) -> void {
        ImGui::Spacing();
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( labelKey ).c_str() );

        if ( helpKey ) {
            ImGui::SameLine();
            imgui::widget::MakeHelpPopUp( MKT_LOC( helpKey ).c_str() );
        }

        ImGui::TableSetColumnIndex( 1 );
        ImGui::SetNextItemWidth( -1.0f );
    }

    // A point or spot light's IES profile: the file's name to pick another, and a button to clear it.
    static auto DrawIesProfileRow( core::cstr id, renderer::LightObject &light ) -> void {
        LightPropertyRow( "inspector_ies_profile", "inspector_ies_profile_help" );
        ImGui::PushID( id );

        const auto &path{ light.GetIesProfilePath() };
        const eastl::string caption{ path.IsEmpty() ? MKT_LOC( "inspector_ies_profile_none" ) : eastl::string{ path.GetFilename() } };

        if ( ImGui::Button( caption.c_str() ) ) {
            if ( const auto selected{ filesystem::OpenFileDialog( { { "IES profile", "ies" } } ) }; !selected.IsEmpty() ) {
                light.SetIesProfile( selected );
            }
        }

        if ( !path.IsEmpty() ) {
            ImGui::SameLine();
            if ( ImGui::Button( MKT_LOC( "inspector_ies_profile_clear" ).c_str() ) ) {
                light.SetIesProfile( {} );
            }
            if ( !light.GetIesProfile() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "inspector_ies_profile_unreadable" ).c_str() );
            }
        }

        ImGui::PopID();
    }

    static auto DrawPointLightOptions( scene::LightComponent &lightComponent ) -> void {
        MKT_BEGIN_PROFILER();

        if ( BeginLightPropertiesTable( "PointLightMainTable" ) ) {
            auto &pointLightData{ lightComponent.Get<renderer::PointLight>() };

            LightPropertyRow( "inspector_color" );
            glm::vec3 diffuseComponent{ pointLightData.GetColor() };

            if ( imgui::widget::ColorEdit3( "##PointLightColor", diffuseComponent ) ) {
                pointLightData.SetColor( diffuseComponent );
            }

            LightPropertyRow( "inspector_color_temperature", "inspector_color_temperature_help" );

            if ( DrawColorTemperature( "##PointLightTemperature", diffuseComponent ) ) {
                pointLightData.SetColor( diffuseComponent );
            }

            LightPropertyRow( "inspector_luminous_power", "inspector_point_luminous_power_help" );
            DrawLightIntensity( "##PointLightIntensity", renderer::LightType::ePoint, pointLightData );

            LightPropertyRow( "inspector_source_radius", "inspector_source_radius_help" );
            float sourceRadius{ pointLightData.GetSourceRadius() };

            if ( DrawFloatProperty( "##PointSourceRadius", &sourceRadius, { 0.0f, FLT_MAX }, "%.3f", true ) ) {
                pointLightData.SetSourceRadius( sourceRadius );
            }

            DrawIesProfileRow( "PointLightIes", pointLightData );

            LightPropertyRow( "inspector_radius" );
            float radius{ pointLightData.GetRadius() };

            if ( DrawFloatProperty( "##PointLightRadius", &radius, { 1.0f, 500.0f }, "%.3f", false ) ) {
                pointLightData.SetRadius( radius );
            }

            if ( ImGui::IsItemHovered() ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            }

            LightPropertyRow( "inspector_cast_shadows" );
            bool castShadows{ pointLightData.IsShadowCaster() };

            if ( imgui::widget::ToggleSwitch( "##PointLightShadows", castShadows ) ) {
                pointLightData.SetIsShadowCaster( castShadows );
            }

            ImGui::EndTable();
        }
    }

    static auto DrawSpotLightLightOptions( scene::LightComponent &lightComponent ) -> void {
        MKT_BEGIN_PROFILER();

        if ( BeginLightPropertiesTable( "SpotLightEditTable" ) ) {
            auto &spotLightData{ lightComponent.Get<renderer::SpotLight>() };

            LightPropertyRow( "inspector_direction", "inspector_the_spot_position_is_determined_by_the_objects_position" );
            glm::vec3 direction{ spotLightData.GetDirection() };

            if ( DrawFloatVectorProperty( "##SpotLightDirection", glm::value_ptr( direction ), 3, { -math::constants::kPi, math::constants::kPi }, "%.2f", false ) ) {
                spotLightData.SetDirection( direction );
            }

            LightPropertyRow( "inspector_color" );
            core::float3 color{ spotLightData.GetColor() };

            if ( imgui::widget::ColorEdit3( "##SpotLightColor", color ) ) {
                spotLightData.SetColor( color );
            }

            imgui::SetCursorHandOnLastItemHovered();

            LightPropertyRow( "inspector_color_temperature", "inspector_color_temperature_help" );

            if ( DrawColorTemperature( "##SpotLightTemperature", color ) ) {
                spotLightData.SetColor( color );
            }

            LightPropertyRow( "inspector_luminous_power", "inspector_spot_luminous_power_help" );
            DrawLightIntensity( "##SpotLightIntensity", renderer::LightType::eSpot, spotLightData );

            imgui::SetCursorHandOnLastItemHovered();

            LightPropertyRow( "inspector_attenuation_radius" );
            float radius{ spotLightData.GetRadius() };

            if ( DrawFloatProperty( "##SpotLightRadius", &radius, { 1.0f, 500.0f }, "%.3f", false ) ) {
                spotLightData.SetRadius( radius );
            }

            imgui::SetCursorHandOnLastItemHovered();

            LightPropertyRow( "inspector_inner_cone_angle", "inspector_inner_cone_angle_hint" );
            float innerAngle{ spotLightData.GetInnerConeAngle() };

            if ( DrawFloatProperty( "##SpotLightInnerConeAngle", &innerAngle,
                     { 0.0f, spotLightData.GetOuterConeAngle() }, "%.3f", false ) ) {
                spotLightData.SetInnerConeAngle( innerAngle );
            }

            imgui::SetCursorHandOnLastItemHovered();

            LightPropertyRow( "inspector_outer_cone_angle", "inspector_outer_cone_angle_hint" );
            float outerAngle{ spotLightData.GetOuterConeAngle() };

            if ( DrawFloatProperty( "##SpotLightOuterConeAngle", &outerAngle,
                     { 0.0f, renderer::SpotLight::GetMaxConeAngle() }, "%.3f", false ) ) {
                spotLightData.SetOuterConeAngle( outerAngle );
            }

            DrawIesProfileRow( "SpotLightIes", spotLightData );

            LightPropertyRow( "inspector_cast_shadows" );
            bool castShadows{ spotLightData.IsShadowCaster() };

            if ( imgui::widget::ToggleSwitch( "##SpotLightShadows", castShadows ) ) {
                spotLightData.SetIsShadowCaster( castShadows );
            }

            ImGui::EndTable();
        }
    }

    // Puts a sun at a height over the horizon and keeps where it stands around it.
    static auto RaiseSun( renderer::DirectionalLight &light, const core::float4x4 &world, const core::f32 elevation ) -> void {
        static constexpr core::f32 kSteep{ 1.0e-4f };
        const core::float3x3 rotation{ world };
        const auto direction{ rotation * light.GetDirection() };
        const core::float2 flat{ direction.x, direction.z };
        const auto around{ glm::dot( flat, flat ) > kSteep ? glm::normalize( flat ) : core::float2{ 1.0f, 0.0f } };
        const auto angle{ glm::radians( elevation ) };
        const core::float3 raised{ around.x * glm::cos( angle ), -glm::sin( angle ), around.y * glm::cos( angle ) };

        light.SetDirection( glm::normalize( glm::inverse( rotation ) * raised ) );
    }

    // The sun's light on level ground facing it, after the air, in lux.
    static auto GetGroundIlluminance( const scene::World &world ) -> eastl::optional<core::f32> {
        static constexpr core::float3 kLuminanceWeights{ 0.2126f, 0.7152f, 0.0722f };

        if ( world.GetEnvironmentLightingSource() != scene::EnvironmentLightingSource::eAtmosphere ) {
            return eastl::nullopt;
        }

        auto settings{ world.GetAtmosphereSettings() };
        settings.Sanitize();
        const auto sun{ renderer::FindAtmosphereSun( world, settings ) };
        const auto transmittance{ renderer::GetGroundSunTransmittance( renderer::MakeAtmosphereData( settings, sun ) ) };
        return glm::dot( sun.mIlluminance * transmittance, kLuminanceWeights ) / renderer::kPhotometricScale;
    }

    // How a directional light stands as the scene's sun ( World::FindSunLight ).
    enum class SunRole : core::u8 {
        eNone,
        eAutomatic,// The brightest directional light, chosen with nothing picked.
        eChosen,   // Picked: the atmosphere's sun actor.
    };

    // Returns the new "Use as sun" state when the box is toggled.
    // groundIlluminance is what of the sun's light reaches the ground now, in lux; empty without an atmosphere.
    static auto DrawDirectionalLightOptions( scene::LightComponent &lightComponent, const core::float4x4 &world, const SunRole role,
        const eastl::optional<core::f32> groundIlluminance ) -> eastl::optional<bool> {
        MKT_BEGIN_PROFILER();
        eastl::optional<bool> useAsSun{};

        if ( BeginLightPropertiesTable( "DirectionalLightEditTable" ) ) {
            auto &direLightData{ lightComponent.Get<renderer::DirectionalLight>() };

            LightPropertyRow( "inspector_illuminance", "inspector_illuminance_help" );
            DrawLightIntensity( "##Intensity", renderer::LightType::eDirectional, direLightData );

            if ( groundIlluminance ) {
                LightPropertyRow( "inspector_ground_illuminance", "inspector_ground_illuminance_help" );
                ImGui::Text( "%.0f lx", core::as<core::f64>( *groundIlluminance ) );
            }

            LightPropertyRow( "inspector_sun_preset", "inspector_sun_preset_help" );

            if ( const auto preset{ DrawSunPresets( "SunPresets" ) } ) {
                direLightData.SetIntensity( preset->mIlluminance );
                RaiseSun( direLightData, world, preset->mElevation );
            }

            LightPropertyRow( "inspector_color" );
            glm::vec4 diffuse{ direLightData.GetColor(), 1.0f };

            if ( imgui::widget::ColorEdit4( "##DirectionalLightDiffuse", diffuse ) ) {
                direLightData.SetColor( diffuse );
            }

            LightPropertyRow( "inspector_color_temperature", "inspector_color_temperature_help" );

            if ( core::float3 color{ diffuse }; DrawColorTemperature( "##DirectionalLightTemperature", color ) ) {
                direLightData.SetColor( color );
            }

            LightPropertyRow( "inspector_angular_radius", "inspector_angular_radius_help" );
            float angularRadius{ direLightData.GetAngularRadius() };

            if ( DrawFloatProperty( "##DirectionalAngularRadius", &angularRadius, { 0.0f, 10.0f }, "%.3f deg", true ) ) {
                direLightData.SetAngularRadius( angularRadius );
            }

            LightPropertyRow( "inspector_direction", "inspector_light_position_help" );
            constexpr float PI{ std::numbers::pi_v<float> };
            glm::vec3 direction{ direLightData.GetDirection() };

            if ( DrawFloatVectorProperty( "##DirectionalLightDirection", glm::value_ptr( direction ), 3, { -PI, PI }, "%.2f", false ) ) {
                direLightData.SetDirection( direction );
            }

            LightPropertyRow( "inspector_cast_shadows" );
            bool castShadows{ direLightData.IsShadowCaster() };

            if ( imgui::widget::ToggleSwitch( "##DirectionalLightShadows", castShadows ) ) {
                direLightData.SetIsShadowCaster( castShadows );
            }

            // The atmosphere's sun choice, seen from the light: the Lighting panel's picker sets the same value.
            LightPropertyRow( "inspector_use_as_sun", "inspector_use_as_sun_help" );
            bool chosen{ role == SunRole::eChosen };

            if ( imgui::widget::ToggleSwitch( "##DirectionalLightSun", chosen ) ) {
                useAsSun = chosen;
            }

            if ( role == SunRole::eAutomatic ) {
                ImGui::SameLine();
                ImGui::TextDisabled( "%s", MKT_LOC( "inspector_sun_automatic" ).c_str() );
            }

            ImGui::EndTable();
        }

        return useAsSun;
    }

    static auto DrawBoneNode( const ozz::animation::Skeleton &skeleton, core::i32 joint,
        const std::array<core::i32, ozz::animation::Skeleton::kMaxJoints> &firstChildren,
        const std::array<core::i32, ozz::animation::Skeleton::kMaxJoints> &nextSiblings ) -> void {
        const auto names{ skeleton.joint_names() };
        const core::i32 parent{ skeleton.joint_parents()[joint] };
        const bool leaf{ firstChildren[joint] == ozz::animation::Skeleton::kNoParent };
        ImGuiTreeNodeFlags flags{ ImGuiTreeNodeFlags_SpanAvailWidth |
                                  ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick };

        if ( leaf ) {
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        }
        else if ( parent == ozz::animation::Skeleton::kNoParent ) {
            flags |= ImGuiTreeNodeFlags_DefaultOpen;
        }

        ImGui::PushID( joint );
        const bool open{ ImGui::TreeNodeEx( "##Bone", flags, "%s [%d]", names[joint], joint ) };

        if ( imgui::widget::BeginItemTooltip() ) {
            ImGui::TextUnformatted( names[joint] );
            ImGui::Text( MKT_LOC( "animator_inspector_joint_index" ).c_str(), joint );

            if ( parent == ozz::animation::Skeleton::kNoParent ) {
                ImGui::TextUnformatted( MKT_LOC( "animator_inspector_root_joint" ).c_str() );
            }
            else {
                ImGui::Text( MKT_LOC( "animator_inspector_parent_joint" ).c_str(), names[parent], parent );
            }

            imgui::widget::EndItemTooltip();
        }

        if ( open && !leaf ) {
            for ( core::i32 child{ firstChildren[joint] }; child != ozz::animation::Skeleton::kNoParent; child = nextSiblings[child] ) {
                DrawBoneNode( skeleton, child, firstChildren, nextSiblings );
            }

            ImGui::TreePop();
        }

        ImGui::PopID();
    }

    static auto DrawSkeletonHierarchy( const animation::Skeleton &skeleton ) -> void {
        MKT_BEGIN_PROFILER();
        const auto *runtime{ skeleton.GetOzzSkeleton() };

        if ( !runtime || runtime->num_joints() == 0 ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "animator_inspector_no_bones" ).c_str() );
            return;
        }

        std::array<core::i32, ozz::animation::Skeleton::kMaxJoints> firstChildren{};
        std::array<core::i32, ozz::animation::Skeleton::kMaxJoints> nextSiblings{};
        firstChildren.fill( ozz::animation::Skeleton::kNoParent );
        nextSiblings.fill( ozz::animation::Skeleton::kNoParent );
        core::i32 firstRoot{ ozz::animation::Skeleton::kNoParent };
        const auto parents{ runtime->joint_parents() };

        // Link children once per open viewer, in joint order, instead of scanning
        // the entire skeleton again for every expanded bone.
        for ( core::i32 joint{ runtime->num_joints() - 1 }; joint >= 0; --joint ) {
            const core::i32 parent{ parents[joint] };

            if ( parent == ozz::animation::Skeleton::kNoParent ) {
                nextSiblings[joint] = firstRoot;
                firstRoot = joint;
            }
            else {
                nextSiblings[joint] = firstChildren[parent];
                firstChildren[parent] = joint;
            }
        }

        ImGui::PushID( &skeleton );

        for ( core::i32 root{ firstRoot }; root != ozz::animation::Skeleton::kNoParent; root = nextSiblings[root] ) {
            DrawBoneNode( *runtime, root, firstChildren, nextSiblings );
        }

        ImGui::PopID();
    }

    // Every armature of the character's model, with its joints.
    static auto DrawArmatures( const animation::Animator &animator ) -> void {
        const auto model{ animator.GetModel() };

        if ( model.IsEmpty() || !model->HasArmature() ) {
            return;
        }

        const auto &rigs{ model->GetRigs() };

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "animator_inspector_bone_hierarchy", "BoneHierarchy" ).c_str() ) ) {
            ImGui::PushID( model.GetPtr() );

            for ( core::u32 rig{}; rig < rigs.size(); ++rig ) {
                const auto *skeleton{ model->GetSkeleton( rig ) };

                if ( !skeleton || !skeleton->GetOzzSkeleton() ) {
                    continue;
                }

                ImGui::PushID( static_cast<core::i32>( rig ) );
                const ImGuiTreeNodeFlags flags{ ImGuiTreeNodeFlags_SpanAvailWidth |
                                                ( rigs.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None ) };

                if ( ImGui::TreeNodeEx( "##Rig", flags, "%s", rigs[rig].mName.c_str() ) ) {
                    ImGui::Text( MKT_LOC( "inspector_pose_nodes" ).c_str(), skeleton->GetOzzSkeleton()->num_joints() );
                    DrawSkeletonHierarchy( *skeleton );
                    ImGui::TreePop();
                }

                ImGui::PopID();
            }

            ImGui::PopID();
        }
    }

    static auto PhysicsFieldLabel( const char *name ) -> eastl::string {
        const eastl::string key{ eastl::string_view{ name } == "PinnedVertices" ? "inspector_pinned_vertices" : name };
        const auto &translation{ MKT_LOC( key ) };

        if ( translation != key ) {
            return translation;
        }

        eastl::string label{};

        for ( const char *c{ name }; *c; ++c ) {
            if ( c != name && *c >= 'A' && *c <= 'Z' && c[-1] >= 'a' && c[-1] <= 'z' ) {
                label += ' ';
            }

            label += *c;
        }

        return label;
    }

    static auto EditPhysicsEntity( const char *name, core::u64 &id, scene::World *scene ) -> bool {
        const auto label{ string::Format( "{}###{}", PhysicsFieldLabel( name ), name ) };
        auto *selected{ scene ? scene->FindByID( id ) : nullptr };
        bool changed{};

        if ( ImGui::BeginCombo( PropertyLabel( label ).c_str(), selected ? selected->GetComponent<scene::TagComponent>().GetTag().c_str() : id ? "Missing entity"
                                                                                                                              : "World / none" ) ) {
            if ( ImGui::Selectable( "World / none", id == 0 ) ) {
                id = 0;
                changed = true;
            }

            if ( scene ) {
                for ( auto &&entry: scene->GetRegistry().view<scene::TagComponent>( entt::exclude<scene::RenderPartComponent> ).each() ) {
                    const auto entity{ std::get<0>( entry ) };
                    auto &tag{ std::get<1>( entry ) };

                    ImGui::PushID( static_cast<int>( entity ) );

                    if ( ImGui::Selectable( tag.GetTag().c_str(), id == tag.GetGuid() ) ) {
                        id = tag.GetGuid();
                        changed = true;
                    }

                    ImGui::PopID();
                }
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    template<typename T>
    static auto EditPhysicsField( const char *name, T &value, scene::World *scene ) -> bool {
        const auto label{ PhysicsFieldLabel( name ) };
        const auto widgetLabel{ string::Format( "{}###{}", label, name ) };

        if constexpr ( std::is_same_v<T, bool> ) {
            return DrawSwitchProperty( widgetLabel, value );
        }
        else if constexpr ( std::is_enum_v<T> ) {
            const char *choices{};

            if constexpr ( std::is_same_v<T, scene::JointMotorMode> ) {
                choices = "Off\0Velocity\0Position\0";
            }

            if constexpr ( std::is_same_v<T, scene::RagdollMode> ) {
                choices = "Animated\0Powered\0Limp\0";
            }

            if constexpr ( std::is_same_v<T, scene::JointAxisMotion> ) {
                choices = "Fixed\0Free\0Limited\0";
            }

            if constexpr ( std::is_same_v<T, scene::CompoundColliderMode> ) {
                choices = "Static\0Mutable\0";
            }

            if constexpr ( std::is_same_v<T, scene::CharacterControllerType> ) {
                choices = "Virtual\0Rigid body\0";
            }

            if constexpr ( std::is_same_v<T, scene::VehicleType> ) {
                choices = "Wheeled\0Motorcycle\0Tracked\0Six DOF\0";
            }

            int index{ static_cast<int>( value ) };

            if ( choices && ImGui::Combo( PropertyLabel( widgetLabel ).c_str(), &index, choices ) ) {
                value = static_cast<T>( index );
                return true;
            }

            return false;
        }
        else if constexpr ( std::is_same_v<T, core::u64> ) {
            return EditPhysicsEntity( name, value, scene );
        }
        else if constexpr ( std::is_integral_v<T> ) {
            return ImGui::InputScalar( PropertyLabel( widgetLabel ).c_str(), ImGuiDataType_U32, &value );
        }
        else if constexpr ( std::is_floating_point_v<T> ) {
            float minimum{ -100.0f };
            float maximum{ 100.0f };
            core::cstr format{ "%.3f" };

            if ( std::strstr( name, "Compliance" ) ) {
                minimum = 0.0f;
                maximum = .001f;
                format = "%.6g";
            }
            else if ( std::strcmp( name, "VertexMass" ) == 0 ) {
                minimum = 0.0f;
                maximum = 1.0f;
                format = "%.6f";
            }
            else if ( std::strstr( name, "Damping" ) || std::strcmp( name, "Restitution" ) == 0 ) {
                minimum = 0.0f;
                maximum = 1.0f;
            }
            else if ( std::strcmp( name, "GravityFactor" ) == 0 || std::strcmp( name, "Drag" ) == 0 ||
                      std::strcmp( name, "Lift" ) == 0 || std::strcmp( name, "Friction" ) == 0 ) {
                minimum = 0.0f;
                maximum = 10.0f;
            }
            else if ( std::strcmp( name, "Pressure" ) == 0 || std::strcmp( name, "WindGustStrength" ) == 0 ) {
                minimum = 0.0f;
            }

            // These are practical track ranges; exact entry retains the
            // component's existing validation and accepted numeric range.
            return DrawFloatProperty( widgetLabel, &value, { minimum, maximum }, format, false );
        }
        else if constexpr ( std::is_same_v<T, core::float3> ) {
            return DrawFloatVectorProperty( widgetLabel.c_str(), &value.x, 3, { 0, 0 }, "%.3f", false );
        }
        else if constexpr ( std::is_same_v<T, core::float2> ) {
            return DrawFloatVectorProperty( widgetLabel.c_str(), &value.x, 2, { 0, 0 }, "%.3f", false );
        }
        else if constexpr ( std::is_same_v<T, core::quat> ) {
            auto angles{ glm::degrees( glm::eulerAngles( value ) ) };

            if ( DrawFloatVectorProperty( widgetLabel.c_str(), &angles.x, 3, { 0, 0 }, "%.3f", false ) ) {
                value = core::quat{ glm::radians( angles ) };
                return true;
            }

            return false;
        }
        else if constexpr ( std::is_same_v<T, eastl::string> || requires { value.GetPath(); } ) {
            eastl::string text{};

            if constexpr ( std::is_same_v<T, eastl::string> ) {
                text = value;
            }
            else {
                text = value.GetPath().GetC_Str();
            }

            char buffer[1024]{};
            std::snprintf( buffer, sizeof( buffer ), "%s", text.c_str() );
            constexpr bool hasPath{ requires { value.GetPath(); } };
            const auto browseWidth{ ImGui::CalcTextSize( "..." ).x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x };
            bool changed{ ImGui::InputText( PropertyLabel( widgetLabel, hasPath ? browseWidth : 0.0f ).c_str(), buffer, sizeof( buffer ), ImGuiInputTextFlags_EnterReturnsTrue ) };

            if constexpr ( hasPath ) {
                ImGui::SameLine();
                ImGui::PushID( name );

                if ( ImGui::SmallButton( "..." ) ) {
                    const auto path{ filesystem::OpenFileDialog( { { "Asset", "*" } } ) };

                    if ( !path.IsEmpty() ) {
                        std::snprintf( buffer, sizeof( buffer ), "%s", path.GetC_Str() );
                        changed = true;
                    }
                }

                ImGui::PopID();

                if ( changed ) {
                    value = T{ filesystem::Path{ buffer } };
                }
            }
            else {
                if ( changed ) {
                    value = buffer;
                }
            }

            return changed;
        }
        else {
            bool changed{};

            if ( ImGui::TreeNode( name, "%s", label.c_str() ) ) {
                if constexpr ( requires { value.begin(); value.end(); } ) {
                    for ( size_t i{}; i < value.size(); ++i ) {
                        ImGui::PushID( static_cast<int>( i ) );
                        const auto item{ string::Format( "Item {}", i ) };

                        if constexpr ( std::is_same_v<typename T::value_type, core::u64> ) {
                            changed |= EditPhysicsEntity( item.c_str(), value[i], scene );
                        }
                        else {
                            changed |= EditPhysicsField( item.c_str(), value[i], scene );
                        }

                        ImGui::PopID();
                    }

                    if constexpr ( requires { value.emplace_back(); value.pop_back(); } ) {
                        constexpr core::usize kMaxItems{ 4096 };

                        ImGui::BeginDisabled( value.size() >= kMaxItems );
                        if ( ImGui::SmallButton( "+" ) ) {
                            value.emplace_back();
                            changed = true;
                        }
                        ImGui::EndDisabled();

                        ImGui::SameLine();

                        ImGui::BeginDisabled( value.empty() );
                        if ( ImGui::SmallButton( "-" ) ) {
                            value.pop_back();
                            changed = true;
                        }
                        ImGui::EndDisabled();
                    }
                }
                else {
                    scene::VisitPhysicsFields( value, [&]( const char *field, auto &data ) {
                        const bool edited{ EditPhysicsField( field, data, scene ) };
                        changed |= edited;
                        return edited;
                    } );
                }

                ImGui::TreePop();
            }

            return changed;
        }
    }

    // The camera's option tables: a compact row, the frame plus two pixels above and below.
    static constexpr core::f32 kMaxCameraBlendTime{ 10.0f };
    static constexpr ImVec2 kCameraOptionCellPadding{ 4.0f, 2.0f };

    // Any actor of the scene but @p self, from a list or dropped from the Hierarchy. Fills the item's width.
    static auto EditActorReference( core::cstr id, const scene::World &world, const core::u64 self, core::u64 &reference ) -> bool {
        const auto *selected{ world.FindByID( reference ) };
        const eastl::string preview{ selected ? selected->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( reference ? "camera_focus_missing" : "camera_focus_no_actor" ) };
        bool changed{};

        if ( ImGui::BeginCombo( id, preview.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "camera_focus_no_actor" ).c_str(), reference == 0 ) ) {
                reference = 0;
                changed = true;
            }

            for ( const auto handle: world.GetRegistry().view<scene::TagComponent>( entt::exclude<scene::RenderPartComponent> ) ) {
                const auto &tag{ world.GetRegistry().get<scene::TagComponent>( handle ) };

                if ( tag.GetGuid() == self ) {
                    continue;
                }

                ImGui::PushID( as<i32>( handle ) );

                if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == reference ) ) {
                    reference = tag.GetGuid();
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                if ( const auto dropped{ *static_cast<const core::u64 *>( payload->Data ) }; dropped != self && world.FindByID( dropped ) ) {
                    reference = dropped;
                    changed = true;
                }
            }

            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    // The joints of an animated actor, for a camera to focus on.
    static auto EditFocusJoint( const animation::Animator &animator, eastl::string &joint ) -> bool {
        const auto *skeleton{ animator.GetModel()->GetSkeleton() };
        bool changed{};

        if ( ImGui::BeginCombo( "##FocusJoint", joint.empty() ? MKT_LOC( "camera_focus_whole_actor" ).c_str() : joint.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "camera_focus_whole_actor" ).c_str(), joint.empty() ) ) {
                joint.clear();
                changed = true;
            }

            for ( core::i32 index{}; skeleton && index < skeleton->GetJointCount(); ++index ) {
                const eastl::string name{ skeleton->GetJointLabel( index ) };

                ImGui::PushID( index );

                if ( ImGui::Selectable( name.c_str(), joint == name ) ) {
                    joint = name;
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    // What the camera focuses on: rows of the option table around them.
    static auto DrawCameraFocus( EditorState &state, const core::u64 cameraID, scene::DepthOfFieldSettings &settings ) -> bool {
        const auto *world{ state.mActiveScene };
        auto &focus{ settings.mFocus };
        bool changed{};

        const auto beginRow = []( core::cstr nameKey, core::cstr helpKey ) -> void {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( nameKey ).c_str() );

            if ( ImGui::IsItemHovered( ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                imgui::widget::ItemTooltip( "%s", MKT_LOC( helpKey ).c_str() );
            }

            ImGui::TableSetColumnIndex( 1 );
            ImGui::SetNextItemWidth( -FLT_MIN );
        };

        // The mode, and a pipette that fills it in from the viewport.
        beginRow( "camera_focus", "camera_focus_help" );
        const auto side{ ImGui::GetFrameHeight() };
        const eastl::array<eastl::string, core::as<core::usize>( scene::CameraFocusMode::eCount )> modes{
            MKT_LOC( "camera_focus_distance" ), MKT_LOC( "camera_focus_actor" ), MKT_LOC( "camera_focus_screen" ) };

        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - side - ImGui::GetStyle().ItemSpacing.x );

        if ( ImGui::BeginCombo( "##FocusMode", modes[core::as<core::usize>( focus.mMode )].c_str() ) ) {
            for ( core::usize index{}; index < modes.size(); ++index ) {
                const auto mode{ core::as<scene::CameraFocusMode>( index ) };

                if ( ImGui::Selectable( modes[index].c_str(), mode == focus.mMode ) ) {
                    focus.mMode = mode;
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::SameLine();
        const bool picking{ state.mFocusPickID == cameraID };

        if ( imgui::widget::ToggleIconButton( "##FocusPick", ICON_MDI_EYEDROPPER, picking, { side, side } ) ) {
            state.mFocusPickID = picking ? 0 : cameraID;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "camera_focus_pick" ).c_str() );

        if ( focus.mMode == scene::CameraFocusMode::eDistance ) {
            beginRow( "inspector_focus_distance", "inspector_distance_from_the_camera_to_the_sharp_focus_plane_in" );
            changed |= DrawFloatProperty( "##FocusDistance", &settings.mFocusDistance, { settings.mFocalLength * 0.001f + 0.001f, 100000.0f }, "%.3f m", true );
            return changed;
        }

        if ( focus.mMode == scene::CameraFocusMode::eActor && world ) {
            beginRow( "camera_focus_actor", "camera_focus_actor_help" );

            if ( EditActorReference( "##FocusActor", *world, cameraID, focus.mActor ) ) {
                focus.mJoint.clear();
                changed = true;
            }

            const auto *target{ world->FindByID( focus.mActor ) };
            const auto *animator{ target && target->HasComponent<scene::AnimatorComponent>() ?
                                      world->GetAnimation().Find( target->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) :
                                      nullptr };

            if ( animator && !animator->GetJointModelMatrices().empty() ) {
                beginRow( "camera_focus_joint", "camera_focus_joint_help" );
                changed |= EditFocusJoint( *animator, focus.mJoint );
            }

            beginRow( "camera_focus_offset", "camera_focus_offset_help" );
            changed |= ImGui::DragFloat3( "##FocusOffset", &focus.mOffset.x, 0.01f, 0.0f, 0.0f, "%.2f" );
        }

        if ( focus.mMode == scene::CameraFocusMode::eScreen ) {
            beginRow( "camera_focus_point", "camera_focus_point_help" );
            changed |= ImGui::SliderFloat2( "##FocusPoint", &focus.mScreenPoint.x, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp );
            beginRow( "camera_focus_radius", "camera_focus_radius_help" );
            changed |= DrawFloatProperty( "##FocusRadius", &focus.mScreenRadius, { 0.0f, scene::kMaxFocusRadius }, "%.3f", true );
        }

        beginRow( "camera_focus_smoothing", "camera_focus_smoothing_help" );
        changed |= DrawFloatProperty( "##FocusSmoothing", &focus.mSmoothing, { 0.0f, scene::kMaxFocusSeconds }, "%.2f s", true );
        beginRow( "camera_focus_delay", "camera_focus_delay_help" );
        changed |= DrawFloatProperty( "##FocusDelay", &focus.mDelay, { 0.0f, scene::kMaxFocusSeconds }, "%.2f s", true );
        return changed;
    }

    static auto DrawCameraDepthOfFieldOptions( EditorState &state, const core::u64 cameraID, scene::SceneCamera &camera ) -> void {
        MKT_BEGIN_PROFILER();
        ImGui::Spacing();

        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "inspector_cinematic_depth_of_field_cameradof", "Cinematic depth of field##CameraDoF" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        ImGui::PushID( "CameraDepthOfField" );
        auto settings{ camera.GetDepthOfFieldSettings() };
        const bool perspective{ camera.GetProjectionType() == scene::ProjectionType::ePerspective };

        ImGui::BeginDisabled( !perspective );
        bool changed{ DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enable_depth_of_field", "Enable depth of field" ), settings.mEnabled ) };
        ImGui::SameLine();

        if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "inspector_reset", "Reset" ).c_str() ) ) {
            settings = scene::DepthOfFieldSettings{};
            changed = true;
        }

        if ( ImGui::IsItemHovered( ImGuiHoveredFlags_DelayShort ) ) {
            mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_restore_the_default_lens_and_focus_settings_and_disable_depth" ).c_str() );
        }

        ImGui::Spacing();
        changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_link_lens_to_field_of_view", "Link lens to field of view" ), settings.mUsePhysicalLens );
        mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_derive_field_of_view_from_focal_length_and_filmback_width" ).c_str() );

        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, kCameraOptionCellPadding );
        constexpr ImGuiTableFlags tableFlags{ ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings };

        if ( ImGui::BeginTable( "Options", 2, tableFlags ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "inspector_property" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.5f );
            ImGui::TableSetupColumn( MKT_LOC( "inspector_value" ).c_str(), ImGuiTableColumnFlags_WidthStretch );

            const auto drawValue = []( core::cstr label, core::cstr tooltip, core::f32 &value, core::f32 speed, core::f32 minimum, core::f32 maximum, core::cstr format ) -> bool {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( label );

                if ( ImGui::IsItemHovered( ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                    mikoto::imgui::widget::ItemTooltip( "%s", tooltip );
                }

                ImGui::TableSetColumnIndex( 1 );
                ImGui::SetNextItemWidth( -FLT_MIN );
                ImGui::PushID( label );
                const bool edited{ DrawFloatProperty( "##Value", &value, { minimum, maximum }, format, true ) };

                if ( ImGui::IsItemHovered( ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled ) ) {
                    mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_ctrl_click_to_enter_an_exact_value" ).c_str(), tooltip );
                }

                ImGui::PopID();
                return edited;
            };

            changed |= drawValue( MKT_LOC( "inspector_filmback_width" ).c_str(), MKT_LOC( "inspector_sensor_width_in_millimeters_sensor_height_follows_the_viewport_aspect" ).c_str(),
                settings.mSensorWidth, 0.1f, 1.0f, 100.0f, "%.2f mm" );
            changed |= drawValue( MKT_LOC( "inspector_focal_length" ).c_str(), MKT_LOC( "inspector_lens_focal_length_in_millimeters_when_linked_longer_focal_lengths" ).c_str(),
                settings.mFocalLength, 1.0f, 1.0f, 300.0f, "%.1f mm" );

            // An unlinked lens can blur like one focal length while the view frames like another.
            if ( !settings.mUsePhysicalLens && perspective ) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 1 );
                ImGui::TextDisabled( MKT_LOC( "inspector_view_matches_mm" ).c_str(), camera.GetMatchingFocalLength() );
                mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_the_focal_length_whose_blur_fits_the_field_of_view" ).c_str() );
            }

            changed |= drawValue( MKT_LOC( "inspector_max_aperture" ).c_str(), MKT_LOC( "inspector_minimum_f_stop_the_widest_opening_supported_by_the_lens" ).c_str(),
                settings.mMaxAperture, 0.05f, 0.7f, 64.0f, "f/%.2f" );
            changed |= drawValue( MKT_LOC( "inspector_aperture" ).c_str(), MKT_LOC( "inspector_lens_opening_expressed_as_an_f_stop_lower_values_produce" ).c_str(),
                settings.mAperture, 0.05f, settings.mMaxAperture, 64.0f, "f/%.2f" );
            changed |= DrawCameraFocus( state, cameraID, settings );
            changed |= drawValue( MKT_LOC( "inspector_maximum_blur" ).c_str(), MKT_LOC( "inspector_limits_the_blur_radius_as_a_share_of_the_image_width" ).c_str(),
                settings.mMaxBlurPercent, 0.05f, 0.0f, scene::kMaxDepthOfFieldBlurPercent, "%.2f %%" );

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( MKT_LOC( "inspector_diaphragm_blades" ).c_str() );
            ImGui::TableSetColumnIndex( 1 );
            core::i32 blades{ static_cast<core::i32>( settings.mBladeCount ) };

            if ( imgui::widget::CircleInt( "##DiaphragmBlades", &blades, 3, 16 ) ) {
                settings.mBladeCount = static_cast<core::u32>( blades );
                changed = true;
            }

            mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_number_of_diaphragm_blades_fewer_blades_make_polygonal_bokeh_more" ).c_str() );

            changed |= drawValue( MKT_LOC( "inspector_blade_roundness" ).c_str(), MKT_LOC( "inspector_roundness_at_maximum_aperture_zero_is_polygonal_one_is_circular" ).c_str(),
                settings.mBladeCurvature, 0.01f, 0.0f, 1.0f, "%.2f" );
            changed |= drawValue( MKT_LOC( "inspector_blade_rotation" ).c_str(), MKT_LOC( "inspector_rotates_the_diaphragm_and_the_resulting_bokeh" ).c_str(),
                settings.mBladeRotation, 1.0f, -180.0f, 180.0f, MKT_LOC( "inspector_deg" ).c_str() );
            ImGui::EndTable();
        }

        ImGui::PopStyleVar();
        ImGui::EndDisabled();

        if ( !perspective ) {
            ImGui::TextWrapped( MKT_LOC( "inspector_depth_of_field_requires_a_perspective_camera" ).c_str() );
        }

        ImGui::TextWrapped( MKT_LOC( "inspector_focus_distance_is_measured_in_meters_aperture_changes_blur_not" ).c_str() );

        if ( changed ) {
            camera.SetDepthOfFieldSettings( settings );
        }

        ImGui::PopID();
    }

    static auto DrawCameraVignetteOptions( scene::SceneCamera &camera ) -> void {
        MKT_BEGIN_PROFILER();
        ImGui::Spacing();

        if ( !ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "inspector_vignette", "CameraVignette" ).c_str(),
                 ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        ImGui::PushID( "CameraVignette" );
        auto settings{ camera.GetVignetteSettings() };
        bool changed{ DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enable_vignette", "Enabled" ), settings.mEnabled ) };
        ImGui::SameLine();

        if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "inspector_reset", "Reset" ).c_str() ) ) {
            settings = scene::VignetteSettings{};
            changed = true;
        }

        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, kCameraOptionCellPadding );

        if ( ImGui::BeginTable( "Options", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "inspector_property" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 8.5f );
            ImGui::TableSetupColumn( MKT_LOC( "inspector_value" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
            const auto nextValue{ []( core::cstr key ) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( MKT_LOC( key ).c_str() );
                ImGui::TableSetColumnIndex( 1 );
                ImGui::SetNextItemWidth( -FLT_MIN );
            } };

            nextValue( "inspector_vignette_shape" );
            const std::array<core::cstr, 2> shapes{
                MKT_LOC( "inspector_vignette_circle" ).c_str(),
                MKT_LOC( "inspector_vignette_rectangle" ).c_str()
            };
            int shape{ core::as<int>( settings.mShape ) };

            if ( ImGui::Combo( "##Shape", &shape, shapes.data(), core::as<int>( shapes.size() ) ) ) {
                settings.mShape = core::as<scene::VignetteShape>( shape );
                changed = true;
            }

            nextValue( "inspector_vignette_center" );
            changed |= DrawFloatVectorProperty( "##Center", &settings.mCenter.x, 2, { 0.0f, 1.0f }, "%.3f", true );
            //imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_vignette_center_help" ).c_str() );

            if ( settings.mShape == scene::VignetteShape::eCircle ) {
                nextValue( "inspector_vignette_radius" );
                changed |= DrawFloatProperty( "##Radius", &settings.mHalfSize.x, { 0.0001f, 4.0f }, "%.3f", true );
            }
            else {
                nextValue( "inspector_vignette_half_size" );
                changed |= DrawFloatVectorProperty( "##HalfSize", &settings.mHalfSize.x, 2, { 0.0001f, 4.0f }, "%.3f", true );
            }
            //imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_vignette_size_help" ).c_str() );

            nextValue( "inspector_vignette_feather" );
            changed |= DrawFloatProperty( "##Feather", &settings.mFeather, { 0.0001f, 4.0f }, "%.3f", true );
            nextValue( "inspector_vignette_strength" );
            changed |= DrawFloatProperty( "##Strength", &settings.mStrength, { 0.0f, 1.0f }, "%.3f", true );
            nextValue( "inspector_vignette_color" );
            changed |= ImGui::ColorEdit3( "##Color", &settings.mColor.x );
            nextValue( "inspector_vignette_aspect" );
            changed |= imgui::widget::ToggleSwitch( "##AspectCorrect", settings.mAspectCorrect );
            //imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_vignette_aspect_help" ).c_str() );
            ImGui::EndTable();
        }

        ImGui::PopStyleVar();

        if ( changed ) {
            camera.SetVignetteSettings( settings );
        }

        ImGui::PopID();
    }


    auto InspectorPanel::DrawMeshInfo( scene::MeshComponent &component ) -> void {
        MKT_BEGIN_PROFILER();
        ImGui::TextUnformatted( MKT_LOC( "inspector_mesh_info" ).c_str() );
        auto *mesh{ component.GetMesh() };

        if ( !mesh ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_mesh_no_data" ).c_str() );
            return;
        }

        mMeshInfoDrawn = true;

        const auto &render{ mesh->GetRenderData() };
        const auto &collisionVertices{ mesh->GetCollisionVertices() };
        const auto &collisionIndices{ mesh->GetCollisionIndices() };
        const auto &skinningVertices{ mesh->GetSkinningVertices() };
        const auto &skin{ mesh->GetSkinBinding() };
        const auto &properties{ mesh->GetProperties() };
        const core::usize vertexCount{ render ? render->GetVertexCount() : collisionVertices.size() };
        const core::usize indexCount{ render ? render->GetIndices().size() : collisionIndices.size() };
        const bool skinned{ render ? render->IsSkinned() : !skin.mJoints.empty() };
        const auto bytes{ []( core::usize size ) {
            constexpr core::f64 bytesPerMiB{ 1024.0 * 1024.0 };
            return string::Format( "{} B ({:.2f} MiB)", size, core::as<core::f64>( size ) / bytesPerMiB );
        } };
        const auto vector{ []( const core::float3 &value ) {
            return string::Format( "({:.3f}, {:.3f}, {:.3f})", value.x, value.y, value.z );
        } };
        const auto &none{ MKT_LOC( "inspector_none" ) };

        if ( BeginMeshInfoTable( "MeshGeneralInfo" ) ) {
            MeshInfoRow( "inspector_name", "inspector_mesh_name_tooltip", mesh->GetName().empty() ? none : mesh->GetName() );
            MeshInfoRow( "inspector_mesh_index", "inspector_mesh_index_tooltip", string::Format( "{}", mesh->GetMeshIndex() ) );

            if ( const auto model{ component.GetModel() } ) {
                MeshInfoRow( "inspector_mesh_model_name", "inspector_mesh_model_name_tooltip", string::Format( "{}", model->GetName() ) );
                MeshInfoRow( "inspector_mesh_model_meshes", "inspector_mesh_model_meshes_tooltip", string::Format( "{}", model->GetMeshNodeCount() ) );
            }

            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "inspector_mesh_geometry_heading" ).c_str() );
        if ( BeginMeshInfoTable( "MeshGeometry" ) ) {
            MeshInfoRow( "inspector_mesh_vertices", "inspector_mesh_vertices_tooltip", string::Format( "{}", vertexCount ) );
            MeshInfoRow( "inspector_mesh_indices", "inspector_mesh_indices_tooltip", string::Format( "{}", indexCount ) );
            constexpr core::usize indicesPerTriangle{ 3 };
            MeshInfoRow( "inspector_mesh_triangles", "inspector_mesh_triangles_tooltip", string::Format( "{}", indexCount / indicesPerTriangle ) );
            MeshInfoRow( "inspector_mesh_index_format", "inspector_mesh_index_format_tooltip",
                render ? eastl::string{ rhi::GetFormatInfo( rhi::Format::eR32_UINT ).mName } : none );
            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "stats_memory_heading" ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_mesh_shared_memory" ).c_str() );

        if ( BeginMeshInfoTable( "MeshMemory" ) ) {
            if ( render ) {
                MeshInfoRow( "inspector_mesh_render_attributes", "inspector_mesh_render_attributes_tooltip", bytes( render->GetAttributes().size() ) );
                MeshInfoRow( "inspector_mesh_render_indices", "inspector_mesh_render_indices_tooltip", bytes( render->GetIndices().size_bytes() ) );
            }

            ImGui::EndTable();
        }

        ImGui::SeparatorText( MKT_LOC( "inspector_mesh_imported_material_heading" ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_mesh_imported_material_tooltip" ).c_str() );
        if ( BeginMeshInfoTable( "MeshMaterial" ) ) {
            MeshInfoRow( "inspector_material_name", "inspector_mesh_material_name_tooltip", properties.mName.empty() ? none : properties.mName );
            MeshInfoRow( "inspector_mesh_material_index", "inspector_mesh_material_index_tooltip", mesh->GetMaterialSourceIndex() == ~core::u32{}
                                                              ? none
                                                              : string::Format( "{}", mesh->GetMaterialSourceIndex() ) );
            MeshInfoRow( "inspector_mesh_texture_bindings", "inspector_mesh_texture_bindings_tooltip", string::Format( "{}", properties.mTextureBindings.size() ) );
            ImGui::EndTable();
        }

        ImGui::Spacing();

        if ( MeshInfoHeader( "inspector_mesh_collision_heading", "MeshCollision", "inspector_mesh_collision_tooltip" ) ) {
            if ( BeginMeshInfoTable( "MeshCollisionInfo" ) ) {
                MeshInfoRow( "inspector_mesh_collision_vertices", "inspector_mesh_collision_vertices_tooltip", string::Format( "{}", collisionVertices.size() ) );
                MeshInfoRow( "inspector_mesh_collision_indices", "inspector_mesh_collision_indices_tooltip", string::Format( "{}", collisionIndices.size() ) );
                MeshInfoRow( "inspector_mesh_collision_data", "inspector_mesh_collision_data_tooltip", bytes(
                                                                  collisionVertices.size() * sizeof( core::float3 ) + collisionIndices.size() * sizeof( core::u32 ) ) );
                ImGui::EndTable();
            }

            ImGui::TreePop();
        }

        if ( MeshInfoHeader( "inspector_mesh_skinning_heading", "MeshSkinning", "inspector_mesh_skinning_tooltip" ) ) {
            if ( BeginMeshInfoTable( "MeshSkinningInfo" ) ) {
                MeshInfoRow( "inspector_mesh_skinned", "inspector_mesh_skinned_tooltip", MKT_LOC( skinned ? "inspector_mesh_yes" : "inspector_mesh_no" ) );
                MeshInfoRow( "inspector_mesh_skinning_vertices", "inspector_mesh_skinning_vertices_tooltip", string::Format( "{}", skinningVertices.size() ) );
                MeshInfoRow( "inspector_mesh_skinning_data", "inspector_mesh_skinning_data_tooltip", bytes( skinningVertices.size() * sizeof( animation::SkinningVertex ) ) );
                MeshInfoRow( "inspector_mesh_joints", "inspector_mesh_joints_tooltip", string::Format( "{}", skin.mJoints.size() ) );

                if ( !skin.mJoints.empty() ) {
                    MeshInfoRow( "inspector_mesh_rig_index", "inspector_mesh_rig_index_tooltip", string::Format( "{}", skin.mRigIndex ) );
                }

                ImGui::EndTable();
            }

            ImGui::TreePop();
        }

        if ( render && MeshInfoHeader( "inspector_mesh_local_bounds", "MeshLocalBounds", "inspector_mesh_local_bounds_tooltip" ) ) {
            if ( BeginMeshInfoTable( "LocalBounds" ) ) {
                const auto center{ render->GetSortCenter() };
                const auto extent{ render->GetBoundsExtent() };
                MeshInfoRow( "inspector_mesh_bounds_minimum", "inspector_mesh_bounds_minimum_tooltip", vector( center - extent ) );
                MeshInfoRow( "inspector_mesh_bounds_maximum", "inspector_mesh_bounds_maximum_tooltip", vector( center + extent ) );
                MeshInfoRow( "inspector_mesh_bounds_center", "inspector_mesh_bounds_center_tooltip", vector( center ) );
                MeshInfoRow( "inspector_mesh_bounds_half_extent", "inspector_mesh_bounds_half_extent_tooltip", vector( extent ) );
                ImGui::EndTable();
            }

            ImGui::TreePop();
        }

        if ( MeshInfoHeader( "inspector_mesh_import_transform", "MeshImportTransform", "inspector_mesh_import_transform_tooltip" ) ) {
            DrawImportedMeshTransform( mesh->GetTransform() );
            ImGui::TreePop();
        }

        if ( render && MeshInfoHeader( "inspector_mesh_vertex_streams", "MeshVertexStreams", "inspector_mesh_vertex_streams_tooltip" ) ) {
            if ( ImGui::BeginTable( "VertexStreams", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp ) ) {
                ImGui::TableSetupColumn( MKT_LOC( "inspector_mesh_stream" ).c_str() );
                ImGui::TableSetupColumn( MKT_LOC( "inspector_mesh_offset_bytes" ).c_str() );
                ImGui::TableHeadersRow();
                constexpr std::array<core::cstr, renderer::kMeshStreamCount> names{
                    "inspector_mesh_stream_position", "inspector_mesh_stream_normal", "inspector_mesh_stream_color",
                    "inspector_mesh_stream_uv0", "inspector_mesh_stream_uv1", "inspector_mesh_stream_joints0",
                    "inspector_mesh_stream_weights0", "inspector_mesh_stream_joints1", "inspector_mesh_stream_weights1"
                };
                const core::usize count{ render->IsSkinned() ? renderer::kMeshStreamCount : static_cast<core::usize>( renderer::MeshStream::Joints0 ) };

                for ( core::usize stream{}; stream < count; ++stream ) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( MKT_LOC( names[stream] ).c_str() );
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( string::Format( "{}", render->GetOffsets()[stream] ).c_str() );
                }

                ImGui::EndTable();
            }

            ImGui::TreePop();
        }

        ImGui::Spacing();
        ImGui::SeparatorText( MKT_LOC( "inspector_mesh_original_textures" ).c_str() );
        const auto &bindings{ properties.mTextureBindings };
        mMeshTexturePreviews.resize( bindings.size() );

        for ( core::usize index{}; index < bindings.size(); ++index ) {
            auto &preview{ mMeshTexturePreviews[index] };

            if ( preview.mPath != bindings[index].first ) {
                preview = {};
                preview.mPath = bindings[index].first;
            }
        }

        if ( bindings.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_mesh_no_original_textures" ).c_str() );
            return;
        }

        const float previewEdge{ ImGui::GetFrameHeight() * 3.0f };

        if ( !ImGui::BeginTable( "OriginalMeshTextures", 3,
                 ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "inspector_mesh_preview" ).c_str(), ImGuiTableColumnFlags_WidthFixed, previewEdge + 4.0f );
        ImGui::TableSetupColumn( MKT_LOC( "inspector_mesh_map" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 7.0f );
        ImGui::TableSetupColumn( MKT_LOC( "inspector_mesh_source_details" ).c_str(), ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableHeadersRow();

        auto *assets{ asset::AssetRegistryService::GetPtr() };

        for ( core::usize index{}; index < bindings.size(); ++index ) {
            const auto &path{ bindings[index].first };
            const auto &binding{ bindings[index].second };

            auto &preview{ mMeshTexturePreviews[index] };
            auto texture{ binding.mTexture };

            if ( texture || path.IsEmpty() ) {
                preview.mRequest = {};
            }
            else {
                const auto state{ preview.mRequest.GetState() };

                if ( !preview.mRequest || state == asset::AssetState::eUnloaded || state == asset::AssetState::eEvicting ) {
                    preview.mRequest = assets->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ path } );
                }

                if ( const auto loaded{ preview.mRequest.GetIfReady() } ) {
                    texture = loaded->GetResource();
                }
            }

            ImGui::PushID( static_cast<int>( index ) );
            ImGui::TableNextRow( ImGuiTableRowFlags_None, previewEdge + 4.0f );
            ImGui::TableSetColumnIndex( 0 );
            const auto image{ texture ? texture : assets->GetDummyTexture() };
            const float longest{ static_cast<float>( eastl::max( image->GetWidth(), image->GetHeight() ) ) };
            const ImVec2 imageSize{ longest > 0.0f ? previewEdge * image->GetWidth() / longest : previewEdge,
                longest > 0.0f ? previewEdge * image->GetHeight() / longest : previewEdge };
            bool clicked{};
            {
                imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 2.0f, 2.0f } };
                clicked = imgui::widget::PushImageButton( "OriginalTexture", imgui::ImGuiService::Get()->GetTextureID( image ), imageSize );
            }

            if ( texture ) {
                if ( clicked ) {
                    ImGui::OpenPopup( "OriginalTexturePreview" );
                }

                if ( ImGui::IsPopupOpen( "OriginalTexturePreview" ) ) {
                    // Measure the Inspector's viewport before entering the popup;
                    // an auto-sized popup may otherwise measure its own viewport.
                    const auto *viewport{ ImGui::GetWindowViewport() };
                    const ImVec2 maximumSize{ eastl::max( 1.0f, viewport->WorkSize.x - 32.0f ),
                        eastl::max( 1.0f, viewport->WorkSize.y - 32.0f ) };
                    const float padding{ ImGui::GetStyle().WindowPadding.x * 2.0f };
                    const float width{ eastl::min( ImGui::GetFontSize() * 24.0f + padding, maximumSize.x ) };
                    const float edge{ eastl::min( ImGui::GetFontSize() * 24.0f,
                        eastl::max( 1.0f, eastl::min( width - padding, maximumSize.y * 0.5f ) ) ) };
                    ImGui::SetNextWindowViewport( viewport->ID );
                    ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Appearing, { 0.5f, 0.5f } );
                    // Fix the wrap width and allow scrolling if the details exceed
                    // the work area, rather than resizing or moving with the mouse.
                    ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, maximumSize.y } );

                    if ( ImGui::BeginPopup( "OriginalTexturePreview", ImGuiWindowFlags_NoMove ) ) {
                        if ( longest > 0.0f ) {
                            imgui::widget::Image( texture,
                                { edge * texture->GetWidth() / longest, edge * texture->GetHeight() / longest } );
                        }

                        DrawTextureProperties( *texture );

                        if ( !path.IsEmpty() ) {
                            ImGui::TextWrapped( "%s", path.GetC_Str() );
                        }

                        ImGui::EndPopup();
                    }
                }
                else if ( !ImGui::IsPopupOpen( nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel ) ) {
                    ShowTextureHoverTooltip( texture );
                }
            }

            ImGui::TableSetColumnIndex( 1 );
            ImGui::TextWrapped( "%s", MKT_LOC( GetMapTypeLabel( binding.mMapType ) ).c_str() );

            ImGui::TextDisabled( "%s: UV%d", MKT_LOC( "inspector_uv_set" ).c_str(), binding.mUvSet );

            ImGui::TableSetColumnIndex( 2 );
            const auto caption{ !path.IsEmpty() ? path.GetFilename()
                                                : ( texture && !texture->GetDebugName().empty() ? eastl::string{ texture->GetDebugName() } : none ) };
            ImGui::TextWrapped( "%s", caption.data() );

            if ( !path.IsEmpty() ) {
                imgui::widget::ItemTooltip( "%s", path.GetC_Str() );
            }

            if ( texture ) {
                ImGui::TextDisabled( "%u x %u", texture->GetWidth(), texture->GetHeight() );
                ImGui::TextDisabled( "%s", rhi::GetFormatInfo( texture->GetFormat() ).mName );
            }
            else {
                const bool failed{ preview.mRequest.GetState() == asset::AssetState::eFailed };
                ImGui::PushTextWrapPos( 0.0f );
                ImGui::TextDisabled( "%s", MKT_LOC( failed ? "inspector_mesh_texture_failed"
                                                           : ( path.IsEmpty() ? "inspector_mesh_texture_unavailable" : "inspector_mesh_texture_loading" ) )
                                               .c_str() );
                ImGui::PopTextWrapPos();

                if ( failed ) {
                    imgui::widget::ItemTooltip( "%s", preview.mRequest.GetError().c_str() );
                }
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
    }


    auto InspectorPanel::DrawNameTextInput( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();
        auto &tag{ entity->GetComponent<scene::TagComponent>() };
        const core::u64 id{ tag.GetGuid() };
        // Follow names changed in Hierarchy or scripts without replacing an active draft.
        const bool editing{ ImGui::GetActiveID() == ImGui::GetID( "##EntityName" ) };

        if ( mNameEntity != id || mNameScene != mState->mActiveScene || mNameBuffer.empty() ||
             ( !editing && tag.GetTag() != mNameSource ) ) {
            mNameEntity = id;
            mNameScene = mState->mActiveScene;
            mNameSource = tag.GetTag();
            mNameBuffer.resize( eastl::max<core::usize>( 512, tag.GetTag().size() + 1 ) );
            eastl::copy( tag.GetTag().begin(), tag.GetTag().end(), mNameBuffer.begin() );
            mNameBuffer[tag.GetTag().size()] = '\0';
        }
        // Own an expandable buffer instead of copying an unbounded name into
        // 512 bytes. Keep edits across frames and commit on Enter or focus loss.
        const auto resize{ []( ImGuiInputTextCallbackData *data ) -> core::i32 {
            auto &buffer{ *static_cast<eastl::vector<char> *>( data->UserData ) };
            buffer.resize( static_cast<core::usize>( data->BufSize ) );
            data->Buf = buffer.data();
            return 0;
        } };
        constexpr ImGuiInputTextFlags flags{ ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackResize };
        const bool submitted{ ImGui::InputText( "##EntityName", mNameBuffer.data(), mNameBuffer.size(), flags, resize, &mNameBuffer ) };

        if ( submitted || ImGui::IsItemDeactivatedAfterEdit() ) {
            tag.SetTag( mNameBuffer.data() );
            mNameSource = tag.GetTag();
        }
    }


    auto InspectorPanel::DrawPrefabComponentTab( scene::Actor &actor ) -> void {
        const auto &prefab{ actor.GetComponent<scene::PrefabInstanceComponent>() };
        ImGui::TextUnformatted( "Source asset" );
        ImGui::SetNextItemWidth( -1 );
        auto path{ eastl::string{ prefab.GetSourcePath().GetC_Str() } };
        ImGui::InputText( "##PrefabSource", path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly );
        ImGui::TextWrapped( "This root and its children are actors owned by the world. Changes to this copy are saved in the world. Save its hierarchy as a prefab to update an asset; unpacking removes only the source link." );
        ImGui::TextDisabled( "Nested links and Apply/Revert are not available yet." );

        if ( !prefab.GetSourcePath().IsEmpty() && ImGui::Button( "Show source in Explorer" ) ) {
            filesystem::OpenInExplorer( prefab.GetSourcePath() );
        }
    }

    // World partition: whether this hierarchy streams with its cell.
    auto InspectorPanel::DrawStreamingComponentTab( scene::Actor &actor ) -> void {
        static constexpr core::cstr kPolicies[]{ "inspector_streaming_automatic", "inspector_streaming_spatial", "inspector_streaming_always_loaded" };

        auto &streaming{ actor.GetComponent<scene::StreamingComponent>() };
        const auto selected{ static_cast<core::usize>( streaming.GetPolicy() ) };

        ImGui::SetNextItemWidth( -1 );

        if ( ImGui::BeginCombo( "##StreamingPolicy", MKT_LOC( kPolicies[selected] ).c_str() ) ) {
            for ( core::usize index{}; index < eastl::size( kPolicies ); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( kPolicies[index] ).c_str(), index == selected ) ) {
                    streaming.SetPolicy( static_cast<scene::StreamingPolicy>( index ) );
                }
            }

            ImGui::EndCombo();
        }

        const auto &world{ *mState->mActiveScene };
        const bool root{ !actor.GetComponent<scene::RelationComponent>().HasParent() };

        if ( !root ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_streaming_child" ).c_str() );
            return;
        }

        if ( scene::WorldPartition::IsSpatiallyLoaded( world, actor ) ) {
            const auto &settings{ world.GetPartitionSettings() };
            const auto cell{ scene::CellCoordinates::Of( actor.GetComponent<scene::TransformComponent>().GetWorldPosition(), settings.mCellSize ) };
            ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "inspector_streaming_cell" ).c_str() ), cell.mX, cell.mZ ).c_str() );
        }
        else {
            ImGui::TextUnformatted( MKT_LOC( "inspector_streaming_global" ).c_str() );
        }

        if ( !world.GetPartitionSettings().mEnabled ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_streaming_disabled" ).c_str() );
        }
    }

    // Hair and fur: the groom's source, procedural shape, fibre optics, guide
    // simulation and strand LOD.
    auto InspectorPanel::DrawGroomComponentTab( scene::Actor &actor ) -> void {
        static constexpr core::u32 kMaximumStrands{ 262144 };
        static constexpr core::u32 kMaximumClumps{ 4096 };
        static constexpr core::u32 kMaximumIterations{ 16 };
        static constexpr core::f32 kMaximumMelanin{ 8.0f };

        auto &groom{ actor.GetComponent<scene::GroomComponent>() };

        // Source.
        int source{ core::as<int>( groom.GetSource() ) };
        ImGui::SetNextItemWidth( -FLT_MIN );

        if ( ImGui::Combo( "##GroomSource", &source, MKT_LOC( "groom_source_options" ).c_str() ) ) {
            groom.SetSource( static_cast<scene::GroomSource>( source ) );
        }

        if ( groom.GetSource() == scene::GroomSource::eHairCap ) {
            auto radius{ groom.GetCapRadius() };

            if ( DrawFloatProperty( MKT_LOC( "groom_cap_radius" ).c_str(), &radius, { 0.01f, 1.0f } ) ) {
                groom.SetCapRadius( glm::max( radius, 0.001f ) );
            }
        }
        else if ( groom.GetSource() == scene::GroomSource::eFur ) {
            if ( !actor.HasComponent<scene::MeshComponent>() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "groom_fur_needs_mesh" ).c_str() );
            }
        }
        else {
            eastl::string path{ groom.GetFile().GetC_Str() };
            ImGui::SetNextItemWidth( -FLT_MIN );
            ImGui::InputText( "##GroomFile", path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );

            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_GROOM" ) } ) {
                    groom.SetFile( filesystem::Path{ static_cast<const char *>( payload->Data ) } );
                }

                ImGui::EndDragDropTarget();
            }

            const ImVec2 half{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f, 0 };

            if ( ImGui::Button( MKT_LOC( "groom_choose_file" ).c_str(), half ) ) {
                if ( const auto selected{ filesystem::OpenFileDialog( { { "Mikoto groom", "mkgroom" } } ) }; !selected.IsEmpty() ) {
                    groom.SetFile( selected );
                }
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( !IsAlembicSupported() );

            if ( ImGui::Button( MKT_LOC( "groom_import_alembic" ).c_str(), half ) ) {
                if ( const auto selected{ filesystem::OpenFileDialog( { { "Alembic", "abc" } } ) }; !selected.IsEmpty() ) {
                    try {
                        const auto assets{ mState->mCommands.mGetProjectAssets ? mState->mCommands.mGetProjectAssets() : filesystem::Path{} };
                        const auto result{ ImportAlembicGroom( selected, assets ) };
                        groom.SetFile( result.mGroom );

                        for ( const auto &message: result.mMessages ) {
                            MKT_CORE_LOGGER_INFO( "Alembic: {}", message.c_str() );
                        }
                    } catch ( const std::exception &error ) {
                        MKT_CORE_LOGGER_ERROR( "Cannot import Alembic archive '{}': {}", selected.GetC_Str(), error.what() );
                    }
                }
            }

            ImGui::EndDisabled();

            // Grooms authored on a character sit where they were made; fitting puts one on a
            // plain head instead ( the sphere through its roots becomes the cap radius sphere ).
            bool fitted{ groom.IsFittedToHead() };

            if ( DrawSwitchProperty( MKT_LOC( "groom_fit_to_head" ), fitted ) ) {
                groom.SetFittedToHead( fitted );
            }

            ImGui::SetItemTooltip( "%s", MKT_LOC( "groom_fit_to_head_tooltip" ).c_str() );

            if ( groom.IsFittedToHead() ) {
                auto radius{ groom.GetCapRadius() };

                if ( DrawFloatProperty( MKT_LOC( "groom_cap_radius" ).c_str(), &radius, { 0.01f, 1.0f } ) ) {
                    groom.SetCapRadius( glm::max( radius, 0.001f ) );
                }
            }
        }

        // Statistics of the built strands.
        if ( const auto built{ actor.HasComponent<scene::GroomStrands>() ? actor.GetComponent<scene::GroomStrands>().GetGroom() : asset::GroomHandle{} } ) {
            const auto bytes{ core::as<core::f64>( built->mPoints.size() * 3 * sizeof( core::float4 ) ) / ( 1024.0 * 1024.0 ) };
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "groom_statistics" ).c_str() ),
                built->GetStrandCount(), built->GetGuideCount(), built->mPointsPerStrand, bytes ).c_str() );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "groom_not_built" ).c_str() );
        }

        // Procedural shape.
        if ( groom.GetSource() != scene::GroomSource::eFile && ImGui::CollapsingHeader( MKT_LOC( "groom_shape" ).c_str() ) ) {
            auto shape{ groom.GetShape() };
            bool changed{};
            int strands{ core::as<int>( shape.mStrandCount ) };
            int points{ core::as<int>( shape.mPointsPerStrand ) };
            int clumps{ core::as<int>( shape.mClumpCount ) };
            int seed{ core::as<int>( shape.mSeed ) };

            changed |= ImGui::SliderInt( PropertyLabel( MKT_LOC( "groom_strands" ) ).c_str(), &strands, 1, core::as<int>( kMaximumStrands ), "%d", ImGuiSliderFlags_Logarithmic );
            changed |= ImGui::SliderInt( PropertyLabel( MKT_LOC( "groom_points" ) ).c_str(), &points, core::as<int>( asset::kGroomMinimumPoints ), core::as<int>( asset::kGroomMaximumPoints ) );
            changed |= ImGui::SliderInt( PropertyLabel( MKT_LOC( "groom_clumps" ) ).c_str(), &clumps, 1, core::as<int>( kMaximumClumps ), "%d", ImGuiSliderFlags_Logarithmic );
            changed |= DrawFloatProperty( MKT_LOC( "groom_length" ).c_str(), &shape.mLength, { 0.001f, 2.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_length_variation" ).c_str(), &shape.mLengthVariation, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_root_radius" ).c_str(), &shape.mRootRadius, { 0.00001f, 0.01f }, "%.5f" );
            changed |= DrawFloatProperty( MKT_LOC( "groom_tip_radius" ).c_str(), &shape.mTipRadius, { 0.00001f, 0.01f }, "%.5f" );
            changed |= DrawFloatProperty( MKT_LOC( "groom_clumping" ).c_str(), &shape.mClumping, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_curl_radius" ).c_str(), &shape.mCurlRadius, { 0.0f, 0.05f }, "%.4f" );
            changed |= DrawFloatProperty( MKT_LOC( "groom_curl_turns" ).c_str(), &shape.mCurlTurns, { 0.0f, 20.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_droop" ).c_str(), &shape.mDroop, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_frizz" ).c_str(), &shape.mFrizz, { 0.0f, 0.5f } );
            changed |= ImGui::InputInt( PropertyLabel( MKT_LOC( "groom_seed" ) ).c_str(), &seed );

            if ( changed ) {
                shape.mStrandCount = core::as<core::u32>( glm::clamp( strands, 1, core::as<int>( kMaximumStrands ) ) );
                shape.mPointsPerStrand = core::as<core::u32>( glm::clamp( points, core::as<int>( asset::kGroomMinimumPoints ), core::as<int>( asset::kGroomMaximumPoints ) ) );
                shape.mClumpCount = core::as<core::u32>( glm::clamp( clumps, 1, core::as<int>( kMaximumClumps ) ) );
                shape.mSeed = core::as<core::u32>( glm::max( seed, 0 ) );
                groom.SetShape( shape );
            }
        }

        // Fibre optics.
        if ( ImGui::CollapsingHeader( MKT_LOC( "groom_appearance" ).c_str() ) ) {
            auto appearance{ groom.GetAppearance() };
            bool changed{};
            auto material{ groom.GetMaterial() };

            if ( DrawPathProperty( MKT_LOC( "groom_material" ).c_str(), material, "CONTENT_BROWSER_TEXT_MATERIAL", "groom_material_help" ) ) {
                groom.SetMaterial( material );
            }

            changed |= DrawSwitchProperty( MKT_LOC( "groom_use_color" ), appearance.mUseColor );

            if ( appearance.mUseColor ) {
                changed |= ImGui::ColorEdit3( PropertyLabel( MKT_LOC( "groom_color" ) ).c_str(), &appearance.mColor.x );
            }
            else {
                changed |= DrawFloatProperty( MKT_LOC( "groom_eumelanin" ).c_str(), &appearance.mEumelanin, { 0.0f, kMaximumMelanin } );
                changed |= DrawFloatProperty( MKT_LOC( "groom_pheomelanin" ).c_str(), &appearance.mPheomelanin, { 0.0f, kMaximumMelanin } );
            }

            changed |= DrawFloatProperty( MKT_LOC( "groom_longitudinal_roughness" ).c_str(), &appearance.mLongitudinalRoughness, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_azimuthal_roughness" ).c_str(), &appearance.mAzimuthalRoughness, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_cuticle_tilt" ).c_str(), &appearance.mCuticleTilt, { 0.0f, 10.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_ior" ).c_str(), &appearance.mIndexOfRefraction, { 1.0f, 2.0f } );

            if ( changed ) {
                groom.SetAppearance( appearance );
            }
        }

        // Guide simulation.
        if ( ImGui::CollapsingHeader( MKT_LOC( "groom_simulation" ).c_str() ) ) {
            auto simulation{ groom.GetSimulation() };
            bool changed{};
            int iterations{ core::as<int>( simulation.mIterations ) };

            changed |= DrawSwitchProperty( MKT_LOC( "groom_simulate" ), simulation.mEnabled );
            changed |= DrawFloatProperty( MKT_LOC( "groom_damping" ).c_str(), &simulation.mDamping, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_local_stiffness" ).c_str(), &simulation.mLocalStiffness, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_global_stiffness" ).c_str(), &simulation.mGlobalStiffness, { 0.0f, 1.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_gravity" ).c_str(), &simulation.mGravity, { 0.0f, 2.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_wind" ).c_str(), &simulation.mWind, { 0.0f, 4.0f } );
            changed |= ImGui::SliderInt( PropertyLabel( MKT_LOC( "groom_iterations" ) ).c_str(), &iterations, 1, core::as<int>( kMaximumIterations ) );
            changed |= DrawFloatProperty( MKT_LOC( "groom_collision_radius" ).c_str(), &simulation.mCollisionRadius, { 0.0f, 1.0f } );

            if ( changed ) {
                simulation.mIterations = core::as<core::u32>( glm::clamp( iterations, 1, core::as<int>( kMaximumIterations ) ) );
                groom.SetSimulation( simulation );
            }
        }

        // Cards.
        if ( ImGui::CollapsingHeader( MKT_LOC( "groom_cards" ).c_str() ) ) {
            static constexpr eastl::array<core::u32, 4> kPictureSizes{ 512, 1'024, 2'048, 4'096 };
            auto cards{ groom.GetCards() };
            bool changed{ DrawSwitchProperty( MKT_LOC( "groom_cards_enabled" ), cards.mEnabled ) };
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "groom_cards_enabled_help" ).c_str() );

            if ( cards.mEnabled ) {
                int count{ core::as<int>( cards.mShape.mCount ) };
                int points{ core::as<int>( cards.mShape.mPoints ) };
                int size{ core::as<int>( eastl::find( kPictureSizes.begin(), kPictureSizes.end(), cards.mShape.mTextureSize ) - kPictureSizes.begin() ) };

                changed |= DrawFloatProperty( MKT_LOC( "groom_cards_screen_size" ).c_str(), &cards.mScreenSize, { 0.0f, 2.0f }, "%.2f", true );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "groom_cards_screen_size_help" ).c_str() );
                changed |= ImGui::SliderInt( PropertyLabel( MKT_LOC( "groom_cards_count" ) ).c_str(), &count, 16, core::as<int>( asset::kMaxGroomCards ), "%d", ImGuiSliderFlags_Logarithmic );
                changed |= ImGui::SliderInt( PropertyLabel( MKT_LOC( "groom_cards_points" ) ).c_str(), &points, 2, core::as<int>( asset::kMaxGroomCardPoints ) );
                changed |= ImGui::Combo( PropertyLabel( MKT_LOC( "groom_cards_picture" ) ).c_str(), &size, "512\0" "1024\0" "2048\0" "4096\0" );

                if ( changed ) {
                    cards.mShape.mCount = core::as<core::u32>( glm::clamp( count, 1, core::as<int>( asset::kMaxGroomCards ) ) );
                    cards.mShape.mPoints = core::as<core::u32>( glm::clamp( points, 2, core::as<int>( asset::kMaxGroomCardPoints ) ) );
                    cards.mShape.mTextureSize = kPictureSizes[core::as<core::usize>( glm::clamp( size, 0, core::as<int>( kPictureSizes.size() ) - 1 ) )];
                }

                const auto built{ actor.HasComponent<scene::GroomStrands>() ? actor.GetComponent<scene::GroomStrands>().GetCards() : asset::GroomCardsHandle{} };
                ImGui::TextDisabled( "%s", built ? string::Format( fmt::runtime( MKT_LOC( "groom_cards_built" ).c_str() ), built->mCards.size() ).c_str()
                                                 : MKT_LOC( "groom_cards_making" ).c_str() );
            }

            if ( changed ) {
                groom.SetCards( cards );
            }
        }

        // Strand level of detail.
        if ( ImGui::CollapsingHeader( MKT_LOC( "groom_lod" ).c_str() ) ) {
            auto lod{ groom.GetLod() };
            bool changed{};

            changed |= DrawSwitchProperty( MKT_LOC( "groom_lod_enabled" ), lod.mEnabled );
            changed |= DrawFloatProperty( MKT_LOC( "groom_strand_pixels" ).c_str(), &lod.mStrandPixels, { 0.1f, 8.0f } );
            changed |= DrawFloatProperty( MKT_LOC( "groom_minimum_fraction" ).c_str(), &lod.mMinimumFraction, { 0.0f, 1.0f } );

            if ( changed ) {
                groom.SetLod( lod );
            }
        }
    }

    auto InspectorPanel::DrawTransformComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        scene::TransformComponent &transformComponent{ entity.GetComponent<scene::TransformComponent>() };

        glm::vec3 newTranslation{ transformComponent.GetTranslation() };
        glm::vec3 newRotation{ transformComponent.GetRotation() };
        glm::vec3 newScale{ transformComponent.GetScale() };

        ImGui::Spacing();

        const bool translationEdited{ DrawVec3Transform( MKT_LOC( "inspector_translation" ).c_str(), newTranslation ) };
        const bool rotationEdited = DrawVec3Transform( MKT_LOC( "inspector_rotation" ).c_str(), newRotation );

        bool uniformScale{ entity.GetComponent<scene::TransformComponent>().HasUniformScale() };
        const bool scaleEdited = DrawVec3Transform( MKT_LOC( "inspector_scale" ).c_str(), newScale, 1.0f );

        ImGui::Spacing();

        // Make separator take up whole window
        // just like separator for components
        ImGui::Unindent();
        ImGui::Separator();
        ImGui::Indent();

        ImGui::Spacing();

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enable_uniform_scaling", "SetupTransformComponentTab:UniformScale" ), uniformScale ) ) {
            transformComponent.SetUniformSale( uniformScale );
        }

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_transform_children", "Transform children" ), mState->mTransformChildren ) ) {
            mState->mTransformEditRejected = false;
        }

        imgui::widget::ItemTooltip( MKT_LOC( "inspector_transform_children_hint" ).c_str() );
        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_rotate_around_selection_center", "Rotate around selection center" ), mState->mCenterPivot );

        if ( mState->mTransformEditRejected ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "inspector_transform_children_singular" ).c_str() );
        }

        // Displaying the Inspector must not overwrite gizmo/animation/physics
        // matrices or strip shear from imported and parented transforms.
        if ( !translationEdited && !rotationEdited && !scaleEdited ) {
            mRotating = false;
            return;
        }
        // Stage all fields together so child compensation is applied once and a
        // rejected edit cannot leave the parent or part of its subtree modified.
        auto editedTransform{ transformComponent };

        if ( translationEdited ) {
            editedTransform.SetTranslation( newTranslation );
        }

        if ( rotationEdited ) {
            const bool centerPivot{ mState->mCenterPivot ||
                                    ( entity.HasComponent<scene::TextComponent>() && entity.GetComponent<scene::TextComponent>().IsWorldText() ) };

            if ( centerPivot && ( !mRotating || mRotationEntity != entity.GetComponent<scene::TagComponent>().GetGuid() ) ) {
                math::Bounds bounds{};
                const auto gather = [&]( auto &&self, const scene::Actor &item, const core::float4x4 &relative ) -> void {
                    if ( !item.GetComponent<scene::TagComponent>().IsActive() ) {
                        return;
                    }

                    if ( item.HasComponent<scene::MeshComponent>() ) {
                        const auto &mesh{ item.GetComponent<scene::MeshComponent>() };

                        if ( mesh.HasMesh() ) {
                            const auto localBounds{ mesh.GetMesh()->GetTransformedBounds( relative ) };

                            if ( localBounds.HasExtent() ) {
                                bounds.Include( localBounds.mMinimum );
                                bounds.Include( localBounds.mMaximum );
                            }
                        }
                    }

                    if ( item.HasComponent<scene::TextComponent>() ) {
                        const auto &text{ item.GetComponent<scene::TextComponent>() };

                        if ( text.HasFont() && text.IsWorldText() ) {
                            const auto layout{ text::LayoutText( *text.GetFont(), text.GetUnicodeContents(), text.GetLayoutOptions() ) };

                            if ( !layout.mGlyphs.empty() ) {
                                for ( const core::f32 x: { layout.mMinimum.x, layout.mMaximum.x } ) {
                                    for ( const core::f32 y: { layout.mMinimum.y, layout.mMaximum.y } ) {
                                        bounds.Include( core::float3{ relative * core::float4{ x, y, 0.0f, 1.0f } } );
                                    }
                                }
                            }
                        }
                    }

                    if ( !mState->mTransformChildren ) {
                        return;
                    }

                    for ( const auto childID: item.GetComponent<scene::RelationComponent>().GetChildren() ) {
                        if ( const auto *child{ mState->mActiveScene->FindByID( childID ) } ) {
                            self( self, *child, relative * child->GetComponent<scene::TransformComponent>().GetTransform() );
                        }
                    }
                };
                gather( gather, entity, core::float4x4{ 1.0f } );
                mRotationCenter = bounds.HasExtent() ? ( bounds.mMinimum + bounds.mMaximum ) * 0.5f : core::float3{};
                mRotationEntity = entity.GetComponent<scene::TagComponent>().GetGuid();
            }

            const core::float3 pivot{ centerPivot ? mRotationCenter : core::float3{} };
            const core::float3 before{ editedTransform.GetTransform() * core::float4{ pivot, 1.0f } };
            editedTransform.SetRotation( newRotation );
            const core::float3 after{ editedTransform.GetTransform() * core::float4{ pivot, 1.0f } };
            editedTransform.SetTranslation( editedTransform.GetTranslation() + core::double3{ before - after } );
        }

        mRotating = rotationEdited;

        if ( scaleEdited ) {
            editedTransform.SetScale( newScale );
        }

        mState->mActiveScene->SetLocalTransform(
            entity.GetComponent<scene::TagComponent>().GetGuid(), editedTransform.GetTransform(), mState->mTransformChildren );
        mState->mTransformEditRejected = transformComponent.GetTransform() != editedTransform.GetTransform();

        if ( !mState->mTransformEditRejected ) {
            // Keep the Euler branch entered in the Inspector (for example 370 degrees).
            transformComponent = editedTransform;
        }
    }

    auto InspectorPanel::AssignScriptPayload( scene::Actor &entity, const ImGuiPayload &payload ) -> void {
        if ( !payload.Data || payload.DataSize <= 1 ) {
            return;
        }

        const auto *bytes{ static_cast<const char *>( payload.Data ) };

        if ( bytes[payload.DataSize - 1] != '\0' ) {
            return;
        }
        // Reject embedded terminators rather than silently accepting a truncated path.
        for ( int index{}; index < payload.DataSize - 1; ++index ) {
            if ( bytes[index] == '\0' ) {
                return;
            }
        }

        // A script file dropped on the Inspector adds its behaviour, as in Unity.
        try {
            if ( BehaviourInspector::AddScript( entity, filesystem::Path{ bytes } ) ) {
                mScriptPreviewPath = {};
            }
        } catch ( const std::exception &error ) {
            engine::RuntimeConsole::Get()->Error( string::Format( fmt::runtime( MKT_LOC( "inspector_could_not_assign_script" ).c_str() ), error.what() ) );
        }
    }

    auto InspectorPanel::DrawBehavioursComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        ImGui::Button( imgui::widget::LocalizedLabel( "inspector_drop_script_asset_here", "Drop script asset here" ).c_str(), ImVec2{ ImGui::GetContentRegionAvail().x, 0 } );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_SCRIPT_SOURCE" ) } ) {
                AssignScriptPayload( entity, *payload );
            }

            ImGui::EndDragDropTarget();
        }

        if ( mState->mActiveScene ) {
            ( void )BehaviourInspector::Draw( entity, *mState->mActiveScene );
        }

        const auto slots{ entity.GetComponent<scene::BehaviourComponent>().GetSlots() };

        if ( slots.empty() ) {
            return;
        }

        // One behaviour's script is previewed and opened from here; the first by default.
        const auto *previewed{ &slots.front() };

        for ( const auto &slot: slots ) {
            if ( slot.mId == mPreviewSlot ) {
                previewed = &slot;
            }
        }

        ImGui::Spacing();
        ImGui::SeparatorText( MKT_LOC( "inspector_script_preview" ).c_str() );

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( MKT_LOC( "inspector_previewed_script" ).c_str() );
        ImGui::SameLine();
        ImGui::SetNextItemWidth( -1.0f );

        if ( ImGui::BeginCombo( "##PreviewedScript", scripting::GetBehaviourClassName( *previewed ).c_str() ) ) {
            for ( const auto &slot: slots ) {
                ImGui::PushID( static_cast<int>( slot.mId ) );

                if ( ImGui::Selectable( scripting::GetBehaviourClassName( slot ).c_str(), slot.mId == previewed->mId ) ) {
                    mPreviewSlot = slot.mId;
                    mScriptPreviewPath = {};
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        const auto file{ BehaviourInspector::FindScriptFile( *previewed ) };

        if ( file.IsEmpty() || !file.Exists() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_cannot_read_the_selected_script" ).c_str() );
            return;
        }

        DrawScriptPreview( file, previewed->mLanguage );
    }

    auto InspectorPanel::DrawScriptPreview( const filesystem::Path &path, scripting::ScriptLanguage language ) -> void {
        if ( path.IsExtension( "mkscriptgraph" ) ) {
            ImGui::TextDisabled( "Actor script graph" );
            if ( ImGui::Button( "Open graph" ) ) {
                mState->mOpen.mScriptGraph.Request( path );
            }
            return;
        }

        const filesystem::FileHandle file{ filesystem::FileService::Get()->LoadFile( path ) };

        if ( file.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_cannot_read_the_selected_script" ).c_str() );
            return;
        }

        ImGui::Spacing();

        const auto contents{ file->GetContentsString() };
        const bool sourceChanged{ mScriptPreviewPath != file->GetPath() };

        if ( sourceChanged || mScriptPreviewText != contents ) {
            const auto cursor{ mTextEditor.GetCursorPosition() };
            mTextEditor.SetText( contents );

            if ( !sourceChanged ) {
                mTextEditor.SetSelection( cursor, cursor );
            }

            mScriptPreviewPath = file->GetPath();
            mScriptPreviewText = contents;
        }

        // Style
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );
        ImGui::PushStyleVar( ImGuiStyleVar_ChildRounding, 6.0f );

        const core::f32 height{ ImGui::GetTextLineHeightWithSpacing() * 15.0f };

        if ( ImGui::BeginChild( "ScriptPreviewChild", ImVec2{ 0, height }, true, ImGuiWindowFlags_HorizontalScrollbar ) ) {
            switch ( language ) {
                case scripting::ScriptLanguage::eLua:
                    mTextEditor.SetLanguage( TextLanguage::eLua );
                    break;
                case scripting::ScriptLanguage::eNative:
                    mTextEditor.SetLanguage( TextLanguage::eCpp );
                    break;
                case scripting::ScriptLanguage::eCSharp:
                    mTextEditor.SetLanguage( TextLanguage::eCSharp );
                    break;
                default:;
            }

            mTextEditor.Draw( "##ScriptPreviewComponent", ImGui::GetContentRegionAvail() );
        }

        ImGui::EndChild();

        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Spacing();

        // Together as wide as the text above.
        const auto buttonSize{ GetHalfRowButtonSize() };

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_edit_script", "Edit script" ).c_str(), buttonSize ) ) {
            mScriptEditorLaunchFailed = !OpenInTextEditor( file->GetPath(), mState->mExternalEditor );
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_open_script_here" ).c_str(), buttonSize ) ) {
            mState->mOpen.mScript.Request( file->GetPath() );
        }

        if ( mScriptEditorLaunchFailed ) {
            ImGui::TextWrapped( MKT_LOC( "inspector_could_not_open_the_editor_choose_its_executable_in_editor" ).c_str() );
        }
    }


    auto InspectorPanel::DrawAnimatorComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        const auto id{ entity.GetComponent<scene::AnimatorComponent>().GetAnimatorID() };

        if ( auto animator{ mState->mActiveScene->GetAnimation().Find( id ) } ) {
            DrawAnimatorInspector( *mState, entity, *animator );
            DrawArmatures( *animator );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_no_animator_is_assigned_to_this_entity" ).c_str() );
        }
    }

    auto InspectorPanel::DrawSkinMeshComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        scene::SkinnedMeshRenderer &skinnedMeshRendererComp{ entity.GetComponent<scene::SkinnedMeshRenderer>() };

        if ( !entity.HasComponent<scene::MeshComponent>() || !entity.GetComponent<scene::MeshComponent>().HasMesh() ) {
            ImGui::TextDisabled( "Assign a resident mesh to inspect its skeleton and animator." );
            return;
        }

        const auto &mesh{ entity.GetComponent<scene::MeshComponent>() };
        const auto model{ mesh.GetModel() };
        const core::u32 rig{ mesh.GetMesh()->GetSkinBinding().mRigIndex };
        const auto *skeleton{ model ? model->GetSkeleton( rig ) : nullptr };

        if ( skeleton && skeleton->GetOzzSkeleton() ) {
            ImGui::Text( MKT_LOC( "inspector_skeleton" ).c_str(), model->GetRigs()[rig].mName.c_str() );
            ImGui::TextDisabled( "%s", model->GetPath().GetC_Str() );
            ImGui::Text( MKT_LOC( "inspector_pose_nodes" ).c_str(), skeleton->GetOzzSkeleton()->num_joints() );

            if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "animator_inspector_bone_hierarchy", "BoneHierarchy" ).c_str() ) ) {
                DrawSkeletonHierarchy( *skeleton );
            }
        }

        auto *scene{ mState->mActiveScene };

        if ( !scene || !model ) {
            return;
        }

        auto animators{ scene->GetRegistry().view<scene::AnimatorComponent, scene::TagComponent>() };
        scene::Actor *selectedOwner{};

        for ( const auto handle: animators ) {
            if ( animators.get<scene::AnimatorComponent>( handle ).GetAnimatorID() == skinnedMeshRendererComp.GetAnimatorID() ) {
                selectedOwner = scene->FindByHandle( handle );
                break;
            }
        }

        const auto assign = [&]( scene::Actor *owner ) {
            if ( !owner || !owner->HasComponent<scene::AnimatorComponent>() ) {
                return;
            }

            const auto id{ owner->GetComponent<scene::AnimatorComponent>().GetAnimatorID() };
            const auto *animator{ mState->mActiveScene->GetAnimation().Find( id ) };

            if ( animator && animator->GetModel() == model ) {
                skinnedMeshRendererComp.SetAnimatorID( id );
            }
        };

        const char *label{ selectedOwner ? selectedOwner->GetComponent<scene::TagComponent>().GetTag().c_str() : "Unassigned" };

        if ( ImGui::BeginCombo( PropertyLabel( "Animator entity" ).c_str(), label ) ) {
            if ( ImGui::Selectable( "None", !selectedOwner ) ) {
                skinnedMeshRendererComp.SetAnimatorID( 0 );
            }

            for ( const auto handle: animators ) {
                const auto id{ animators.get<scene::AnimatorComponent>( handle ).GetAnimatorID() };
                const auto *animator{ mState->mActiveScene->GetAnimation().Find( id ) };

                if ( !animator || animator->GetModel() != model ) {
                    continue;
                }

                ImGui::PushID( static_cast<int>( handle ) );

                if ( ImGui::Selectable( animators.get<scene::TagComponent>( handle ).GetTag().c_str(),
                         id == skinnedMeshRendererComp.GetAnimatorID() ) ) {
                    assign( scene->FindByHandle( handle ) );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                assign( scene->FindByID( *static_cast<const core::u64 *>( payload->Data ) ) );
            }

            ImGui::EndDragDropTarget();
        }

        if ( selectedOwner && ImGui::Button( "Select animator entity" ) ) {
            mState->SelectEntity( selectedOwner );
        }

        DrawActorAnimationSlot( *mState, entity.GetComponent<scene::TagComponent>().GetGuid() );
        ImGui::TextDisabled( "Rig index: %u | Animator: %llu", rig, skinnedMeshRendererComp.GetAnimatorID() );
        ImGui::TextWrapped( "Only animators from this mesh's imported model are compatible. The armature and inverse bind poses belong to the imported skin." );
    }

    auto InspectorPanel::DrawMaterialComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        // ImGui by default will indent because the items in this function because this method is run inside the DrawComponent function,
        // so we are within a Tree Node, items within a tree node appear indented by default when you expand it
        ImGui::Unindent();

        scene::MaterialComponent &materialComponent{ entity.GetComponent<scene::MaterialComponent>() };

        if ( materialComponent.HasMaterial() ) {
            EditMaterial( *mState, entity.GetComponent<scene::TagComponent>().GetGuid(), materialComponent, mState->mViewerMode );
        }
        else {
            ( void )imgui::widget::InputText( MKT_LOC( "inspector_mesh_has_no_material" ).c_str(), true );

            ImGui::SameLine();

            eastl::string createMaterialID{ string::Format( fmt::runtime( MKT_LOC( "inspector_create_creatematerialid" ).c_str() ), ICON_MD_CREATE ) };

            if ( ImGui::Button( createMaterialID.c_str() ) ) {
                materialComponent.SetIsInternal( false );
                materialComponent.SetMaterial( asset::AssetRegistryService::Get()->CreateMaterial( material::SurfaceMaterialDescription{} ) );
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::SameLine();

            eastl::string loadMaterialID{ string::Format( fmt::runtime( MKT_LOC( "inspector_load_loadmaterialid" ).c_str() ), ICON_MD_SAVE_ALT ) };

            if ( ImGui::Button( loadMaterialID.c_str() ) ) {
                const std::initializer_list<filesystem::FileDialogPair> filters{
                    { MKT_LOC( "inspector_material" ).c_str(), filesystem::kMikotoMaterialExtension.data() }
                };
                filesystem::Path materialPath{ OpenFileDialog( filters ) };

                if ( !materialPath.IsEmpty() ) {
                    if ( auto loaded{ asset::AssetRegistryService::Get()->DeSerializeMaterial( materialPath ) } ) {
                        materialComponent.SetIsInternal( false );
                        materialComponent.SetMaterial( loaded );
                    }
                }
            }

            imgui::SetCursorHandOnLastItemHovered();
        }

        ImGui::Indent();
    }

    auto InspectorPanel::DrawLandscapeComponentTab( scene::Actor &entity ) -> void {
        auto &landscape{ entity.GetComponent<scene::LandscapeComponent>() };
        const auto actor{ entity.GetComponent<scene::TagComponent>().GetGuid() };
        if ( mTerrainConfigurationActor != actor ) {
            mTerrainConfigurationActor = actor;
            mTerrainConfigurationError.clear();
        }
        DrawTerrainBasicConfiguration( landscape, mTerrainConfigurationError );
        ImGui::SeparatorText( "Terrain material" );
        auto material{ landscape.GetMaterial() };
        const auto assign{ [&]( const filesystem::Path& path ) {
            try {
                auto loaded{ material::LoadMaterial( filesystem::FileHandle::New( path ) ) };
                if ( !dynamic_cast<material::TerrainMaterial*>( loaded.GetPtr() ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Landscapes require a terrain material." );
                }
                landscape.SetMaterial( loaded.As<material::TerrainMaterial>() );
            }
            catch ( const std::exception& error ) {
                MKT_CORE_LOGGER_ERROR( "{}", error.what() );
            }
        } };
        if ( ImGui::Button( material ? material->GetName().c_str() : "No appearance graph", { -1, 0 } ) && material ) {
            mState->mOpen.mMaterial.Request( core::Ref<asset::Material>::New( material ) );
        }
        imgui::widget::ItemTooltip( "The graph changes the painted landscape appearance. Layer painting remains below." );
        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto* payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                if ( payload->DataSize > 0 && static_cast<const char*>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                    assign( filesystem::Path{ static_cast<const char*>( payload->Data ) } );
                }
            }
            ImGui::EndDragDropTarget();
        }
        if ( ImGui::Button( "Choose material##Terrain" ) ) {
            const auto path{ filesystem::OpenFileDialog( { { "Mikoto Material", "mktmtl" } } ) };
            if ( !path.IsEmpty() ) {
                assign( path );
            }
        }
        ImGui::SameLine();
        if ( ImGui::Button( "Clear##TerrainMaterial" ) ) {
            landscape.SetMaterial( {} );
        }
        DrawTerrainSurfaceLayers( landscape, mState->mTerrainTool.mSettings.mPaintLayer, mTerrainLayerPreviews );
    }


    auto InspectorPanel::DrawCloudInteractionComponentTab( scene::Actor &entity ) -> void {
        auto &interaction{ entity.GetComponent<scene::CloudInteractionComponent>() };
        auto shape{ core::as<core::i32>( interaction.GetShape() ) };
        if ( ImGui::Combo( PropertyLabel( "Shape" ).c_str(), &shape, "Sphere / ellipsoid\0Box\0Capsule\0Convex hull of the mesh\0" ) ) {
            interaction.SetShape( core::as<renderer::CloudInteractionShape>( shape ) );
        }
        auto dimensions{ interaction.GetDimensions() };
        if ( DrawFloatVectorProperty( "Dimensions", &dimensions.x, 3, { .001f, 100000 }, "%.2f m", true ) ) {
            interaction.SetDimensions( dimensions );
        }
        auto strength{ interaction.GetStrength() }, feather{ interaction.GetFeather() };
        if ( DrawFloatProperty( "Displacement", &strength, { 0, 1 }, "%.3f", true ) ) {
            interaction.SetStrength( strength );
        }
        if ( DrawFloatProperty( "Feather", &feather, { 0, 1 }, "%.3f", true ) ) {
            interaction.SetFeather( feather );
        }
        auto enabled{ interaction.IsEnabled() };
        if ( DrawSwitchProperty( "Enabled", enabled ) ) {
            interaction.SetEnabled( enabled );
        }
        ImGui::TextWrapped( "Moves with this entity's world transform. Displaces raster-cloud density and its light paths; moving away restores the formation." );
    }

    auto InspectorPanel::DrawWindAreaComponentTab( scene::Actor &entity ) -> void {
        auto &wind{ entity.GetComponent<scene::WindAreaComponent>() };
        if ( ImGui::BeginTable( "WindAreaFields", 2, ImGuiTableFlags_SizingStretchProp ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, .42f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, .58f );
            scene::VisitPhysicsFields( wind, [&]( core::cstr name, auto &value ) -> bool {
                const auto key{ string::Format( "wind_field_{}", name ) };
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted( MKT_LOC( key.c_str() ).c_str() );
                ImGui::TableSetColumnIndex( 1 );
                ImGui::SetNextItemWidth( -FLT_MIN );
                ImGui::PushID( name );
                bool changed{};
                using Value = std::remove_cvref_t<decltype( value )>;
                if constexpr ( std::is_same_v<Value, scene::WindAreaShape> ) {
                    int shape{ core::as<int>( value ) };
                    if ( ImGui::Combo( "##Value", &shape, MKT_LOC( "wind_shape_options" ).c_str() ) ) {
                        value = static_cast<scene::WindAreaShape>( shape );
                        changed = true;
                    }
                }
                else if constexpr ( std::is_same_v<Value, bool> ) {
                    changed = imgui::widget::ToggleSwitch( "##Value", value );
                }
                else if constexpr ( std::is_same_v<Value, core::float3> ) {
                    changed = DrawFloatVectorProperty( "##Value", &value.x, 3, { 0, 0 }, "%.3f", false );
                }
                else if constexpr ( std::is_same_v<Value, core::f32> ) {
                    float maximum{ 1.0f };
                    float minimum{};
                    if ( std::strcmp( name, "GustFrequency" ) == 0 ) {
                        maximum = 4.0f;
                    }
                    if ( std::strcmp( name, "GustWavelength" ) == 0 ) {
                        minimum = .1f;
                        maximum = 1000.0f;
                    }
                    if ( std::strcmp( name, "Turbulence" ) == 0 ) {
                        maximum = 20.0f;
                    }
                    changed = DrawFloatProperty( "##Value", &value, { minimum, maximum }, "%.3f", true );
                }
                else if constexpr ( std::is_same_v<Value, core::u32> ) {
                    changed = ImGui::InputScalar( "##Value", ImGuiDataType_U32, &value );
                }
                ImGui::PopID();
                return changed;
            } );
            ImGui::EndTable();
        }
        ImGui::TextWrapped( "%s", MKT_LOC( "wind_area_help" ).c_str() );
    }

    template<typename Component>
    auto InspectorPanel::DrawExtendedPhysicsComponentTab( scene::Actor &entity ) -> void {
        auto &component{ entity.GetComponent<Component>() };
        scene::VisitPhysicsFields( component, [&]( const char *name, auto &value ) {
            return EditPhysicsField( name, value, mState->mActiveScene );
        } );
        const auto *error{ GetPhysicsError( mState->mActiveScene, entity ) };

        if ( error && *error ) {
            ImGui::TextWrapped( "%s", error );
        }
    }

    auto InspectorPanel::DrawVehicleComponentTab( scene::Actor &entity ) -> void {
        auto &vehicle{ entity.GetComponent<scene::VehicleComponent>() };
        auto type{ vehicle.GetVehicleType() };

        if ( EditPhysicsField( "VehicleType", type, mState->mActiveScene ) ) {
            vehicle.SetVehicleType( type );
        }

        auto wheels{ vehicle.GetWheelDescriptions() };

        if ( EditPhysicsField( "Wheels", wheels, mState->mActiveScene ) ) {
            vehicle.SetWheelDescriptions( wheels );
        }

        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_half_track_m", "Half track (m)" ).c_str(), &vehicle.mHalfTrack, { 0.1f, 5.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_half_wheelbase_m", "Half wheelbase (m)" ).c_str(), &vehicle.mHalfWheelbase, { 0.1f, 10.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_wheel_radius_m", "Wheel radius (m)" ).c_str(), &vehicle.mWheelRadius, { 0.05f, 3.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_wheel_width_m", "Wheel width (m)" ).c_str(), &vehicle.mWheelWidth, { 0.01f, 2.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_suspension_minimum_m", "Suspension minimum (m)" ).c_str(), &vehicle.mSuspensionMin, { 0.01f, 2.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_suspension_maximum_m", "Suspension maximum (m)" ).c_str(), &vehicle.mSuspensionMax, { 0.01f, 3.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_steering_limit_degrees", "Steering limit (degrees)" ).c_str(), &vehicle.mMaxSteerDegrees, { 1.0f, 80.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_engine_torque_nm", "Engine torque (Nm)" ).c_str(), &vehicle.mEngineTorque, { 1.0f, 10000.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_wheel_anchor_height_m", "Wheel anchor height (m)" ).c_str(), &vehicle.mWheelAnchorHeight, { -3.0f, 3.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_center_of_mass_offset_y_m", "Center of mass offset Y (m)" ).c_str(), &vehicle.mCenterOfMassOffsetY, { -3.0f, 3.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_suspension_frequency_hz", "Suspension frequency (Hz)" ).c_str(), &vehicle.mSuspensionFrequency, { 0.1f, 10.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_suspension_damping", "Suspension damping" ).c_str(), &vehicle.mSuspensionDamping, { 0.0f, 2.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_maximum_pitch_roll_degrees", "Maximum pitch / roll (degrees)" ).c_str(), &vehicle.mMaxPitchRollDegrees, { 1.0f, 180.0f }, "%.3f", false );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_longitudinal_grip_multiplier", "Longitudinal grip multiplier" ).c_str(), &vehicle.mLongitudinalImpulseScale, { 0.1f, 20.0f }, "%.3f", false );
        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_four_wheel_drive", "Four-wheel drive" ), vehicle.mFourWheelDrive );
        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_cylinder_wheel_casts", "Cylinder wheel casts" ), vehicle.mCylinderWheelCast );

        if ( !vehicle.IsValid() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "inspector_vehicle_disabled_settings_must_be_finite_and_positive_maximum_suspension" ).c_str() );
        }

        if ( !entity.HasComponent<scene::RigidBodyComponent>() || !entity.GetComponent<scene::RigidBodyComponent>().IsDynamic() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "inspector_add_a_dynamic_rigid_body_to_enable_the_vehicle" ).c_str() );
        }
    }

    auto InspectorPanel::DrawWaterComponentTab( scene::Actor &entity ) -> void {
        WaterInspector::DrawSurface( *mState, entity );
    }

    auto InspectorPanel::DrawWaterInteractorComponentTab( scene::Actor &entity ) -> void {
        WaterInspector::DrawInteractor( entity.GetComponent<scene::WaterInteractorComponent>() );
    }

    auto InspectorPanel::DrawWaterSimulationComponentTab( scene::Actor &entity ) -> void {
        WaterInspector::DrawSimulation( entity.GetComponent<scene::WaterSimulationComponent>() );
    }

    auto InspectorPanel::DrawRiverComponentTab( scene::Actor &entity ) -> void {
        WaterInspector::DrawRiver( *mState, *mBackgroundTasks, entity );
    }

    auto InspectorPanel::DrawDryAreaComponentTab( scene::Actor &entity ) -> void {
        WaterInspector::DrawDryArea( entity.GetComponent<scene::DryAreaComponent>() );
    }

    auto InspectorPanel::DrawVehicleWheelComponentTab( scene::Actor &entity ) -> void {
        auto &wheel{ entity.GetComponent<scene::VehicleWheelComponent>() };
        core::i32 index{ static_cast<core::i32>( wheel.mIndex ) };
        // Tracks and custom vehicles can have more than four visual wheel bindings.
        if ( ImGui::InputInt( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_wheel_index", "Wheel index" ) ).c_str(), &index ) ) {
            wheel.mIndex = static_cast<core::u32>( eastl::max( 0, index ) );
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "inspector_parent_directly_to_the_vehicle_chassis_set_visual_scale_orientation" ).c_str() );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_capture_visual_scale_and_rotation", "Capture visual scale and rotation" ).c_str() ) ) {
            wheel.mVisualCorrection = entity.GetComponent<scene::TransformComponent>().GetTransform();
            wheel.mVisualCorrection[3] = core::float4{ 0, 0, 0, 1 };
        }
    }

    auto InspectorPanel::DrawPhysicsComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::RigidBodyComponent>() ) {
            return;
        }

        auto &rb{ entity.GetComponent<scene::RigidBodyComponent>() };

        if ( ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "inspector_rigid_body", "Rigid Body" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {

            // --- Body Type ---
            eastl::array bodyTypes{ MKT_LOC( "inspector_static" ).c_str(), MKT_LOC( "inspector_kinematic" ).c_str(), MKT_LOC( "inspector_dynamic" ).c_str() };
            core::i32 currentType{ core::as<core::i32>( rb.GetBodyType() ) };

            ImGui::Text( "%s", MKT_LOC( "inspector_body_type" ).c_str() );
            ImGui::SameLine( ImGui::GetWindowWidth() * 0.25f );

            if ( ImGui::Combo( "##BodyType", &currentType, bodyTypes.data(), bodyTypes.size() ) ) {
                rb.SetBodyType( static_cast<scene::RigidBodyComponent::BodyType>( currentType ) );
            }

            // --- Use Gravity ---
            bool useGravity{ rb.UseGravity() };

            if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_use_gravity", "Use Gravity" ), useGravity ) ) {
                rb.SetUseGravity( useGravity );
            }

            bool frozen{ rb.IsRotationFrozen() };

            if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_freeze_rotation", "Freeze rotation" ), frozen ) ) {
                rb.SetFreezeRotation( frozen );
            }

            imgui::widget::ItemTooltip( MKT_LOC( "inspector_freeze_rotation_help" ).c_str() );

            // --- Mass ---
            float mass{ rb.GetMass() };
            ImGui::Text( "%s", MKT_LOC( "inspector_mass" ).c_str() );
            ImGui::SameLine( ImGui::GetWindowWidth() * 0.25f );

            if ( DrawFloatProperty( "##PhysicsTabMass", &mass, { 0.0f, 1000.0f }, "%.2f", false ) ) {
                rb.SetMass( mass );
            }

            // --- Friction ---
            float friction{ rb.GetFriction() };
            ImGui::Text( "%s", MKT_LOC( "inspector_friction" ).c_str() );
            ImGui::SameLine( ImGui::GetWindowWidth() * 0.25f );

            if ( DrawFloatProperty( "##PhysicsTabFriction", &friction, { 0.0f, 1.0f }, "%.2f", false ) ) {
                rb.SetFriction( friction );
            }

            float restitution{ rb.GetRestitution() };
            ImGui::Text( "%s", MKT_LOC( "inspector_restitution_bounciness" ).c_str() );
            ImGui::SameLine( ImGui::GetWindowWidth() * 0.25f );

            if ( DrawFloatProperty( "##PhysicsTabRestitution", &restitution, { 0.0f, 5.0f }, "%.3f", false ) ) {
                rb.SetRestitution( restitution );
            }

            // --- Internal Handle Info (read-only) ---
            if ( rb.IsValidBodyID() ) {
                const auto handle{ rb.GetBodyID() };

                ImGui::Separator();
                ImGui::TextDisabled( "%s", MKT_LOC( "inspector_internal_handle" ).c_str() );
                ImGui::SameLine();
                ImGui::Text( MKT_LOC( "inspector_body_id" ).c_str(), as<ull>( handle ) );
            }
            else {
                ImGui::TextDisabled( "%s", MKT_LOC( "inspector_internal_handle" ).c_str() );
                ImGui::SameLine();
                ImGui::Text( "%s", MKT_LOC( "inspector_no_bodyid" ).c_str() );
            }

            // --- Linear Velocity ---
            core::float3 linearVel{ rb.GetLinearVelocity() };
            ImGui::Text( "%s", MKT_LOC( "inspector_linear_velocity" ).c_str() );
            ImGui::SameLine( ImGui::GetWindowWidth() * 0.35f );

            if ( DrawFloatVectorProperty( "##LinearVelocity", &linearVel.x, 3, { 0, 0 }, "%.3f", false ) ) {
                rb.SetLinearVelocity( linearVel );
            }

            // --- Angular Velocity ---
            core::float3 angularVel{ rb.GetAngularVelocity() };
            ImGui::Text( "%s", MKT_LOC( "inspector_angular_velocity" ).c_str() );
            ImGui::SameLine( ImGui::GetWindowWidth() * 0.35f );

            if ( DrawFloatVectorProperty( "##AngularVelocity", &angularVel.x, 3, { 0, 0 }, "%.3f", false ) ) {
                rb.SetAngularVelocity( angularVel );
            }

            ImGui::Spacing();
            ImGui::Separator();
        }
    }

    auto InspectorPanel::DrawRenderComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::MeshComponent>() ) {
            return;
        }

        ImGui::Unindent();
        ImGui::Spacing();

        const auto sourceLabel{ string::Format( fmt::runtime( MKT_LOC( "inspector_source" ).c_str() ), ICON_MD_ARCHIVE ) };
        const auto loadLabel{ string::Format( fmt::runtime( MKT_LOC( "inspector_load_drawrendercomponenttab_searchbutton" ).c_str() ), ICON_MD_SEARCH ) };
        const auto &style{ ImGui::GetStyle() };
        const core::f32 sourceWidth{ ImGui::CalcTextSize( sourceLabel.c_str(), nullptr, true ).x + 2.0f * style.FramePadding.x };
        const core::f32 loadWidth{ ImGui::CalcTextSize( loadLabel.c_str(), nullptr, true ).x + 2.0f * style.FramePadding.x };
        const core::f32 gap{ style.ItemSpacing.x };
        const core::f32 pathMinWidth{ ImGui::GetFontSize() * 5.0f };
        const bool fitsOnOneRow{ ImGui::GetContentRegionAvail().x >= sourceWidth + gap + pathMinWidth + gap + loadWidth };

        ImGui::BeginDisabled();
        ImGui::Button( sourceLabel.c_str() );
        ImGui::EndDisabled();

        if ( fitsOnOneRow ) {
            ImGui::SameLine();
        }

        scene::MeshComponent &component{ entity.GetComponent<scene::MeshComponent>() };
        eastl::string path{ component.GetModelPath().GetC_Str() };
        const core::f32 available{ ImGui::GetContentRegionAvail().x };
        const bool loadFitsBesidePath{ available >= pathMinWidth + gap + loadWidth };

        // Reserve the translated button's width before drawing the path.
        ImGui::SetNextItemWidth( loadFitsBesidePath ? available - loadWidth - gap : -FLT_MIN );
        ImGui::InputText( "##DrawRenderComponentTab_PathToModel", path.data(), path.size() + 1, ImGuiInputTextFlags_ReadOnly );
        if ( !path.empty() ) {
            imgui::widget::ItemTooltip( "%s", path.c_str() );
        }

        if ( loadFitsBesidePath ) {
            ImGui::SameLine();
        }

        if ( ImGui::Button( loadLabel.c_str() ) ) {
            scene::World *scene{ mState->mActiveScene };
            const entt::entity rootHandle{ entity.Get() };
            threading::TaskService::Get()->ExecuteWorkerTask( [scene, rootHandle]() -> void {
                const std::initializer_list<filesystem::FileDialogPair> filters{
                    { MKT_LOC( "inspector_model_files" ).c_str(), "obj,gltf,fbx,glb" },
                    { MKT_LOC( "inspector_obj_files" ).c_str(), "obj" },
                    { MKT_LOC( "inspector_gltf_files" ).c_str(), "gltf" },
                    { MKT_LOC( "inspector_fbx_files" ).c_str(), "fbx" },
                    { MKT_LOC( "inspector_glb_files" ).c_str(), "glb" }
                };
                filesystem::Path modelPath{ OpenFileDialog( filters ) };

                if ( !modelPath.IsEmpty() ) {
                    asset::ModelHandle model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( modelPath ).Get() };
                    threading::TaskService::Get()->PushMainThreadTask( [scene, rootHandle, model]() -> void {
                        if ( !scene || model.IsEmpty() ) {
                            return;
                        }

                        const scene::ActorCreateInfo entityCreateInfo{
                            .mRoot = scene->FindByHandle( rootHandle ),
                            .mName{ model->GetName() },
                            .mModel = model
                        };
                        scene->PushActor( entityCreateInfo );
                    } );
                }
            } );
        }

        if ( ImGui::IsItemHovered() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        DrawMeshInfo( component );
        ImGui::Spacing();
        mLodInspector.Draw( *mState, entity, component );

        // Mesh decal, or which decals land on this mesh ( DecalInspector ).
        ImGui::Spacing();

        if ( DecalInspector::DrawMeshDecals( component ) ) {
            mState->mHasUnsavedChanges = true;
        }

        ImGui::Indent();
    }

    auto InspectorPanel::DrawLightComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        scene::LightComponent &lightComponent{ entity.GetComponent<scene::LightComponent>() };

        struct LightOption {
            renderer::LightType mType{};
            core::cstr mLabelKey{};
        };

        constexpr std::array<LightOption, 4> lightTypes{ { { renderer::LightType::eDirectional, "inspector_directional_light" },
            { renderer::LightType::ePoint, "inspector_point_light" },
            { renderer::LightType::eSpot, "inspector_spot_light" },
            { renderer::LightType::eAreaLight, "inspector_area_light" } } };

        const auto lightType{ lightComponent.GetActiveType() };
        eastl::string preview{ MKT_LOC( "inspector_light_type" ) };

        for ( const auto &option: lightTypes ) {
            if ( option.mType == lightType ) {
                preview = MKT_LOC( option.mLabelKey );
                break;
            }
        }

        if ( BeginLightPropertiesTable( "LightTypeTable" ) ) {
            LightPropertyRow( "inspector_light_type" );

            if ( ImGui::BeginCombo( "##LightType", preview.c_str() ) ) {
                for ( const auto &option: lightTypes ) {
                    const bool selected{ option.mType == lightType };

                    if ( ImGui::Selectable( imgui::widget::LocalizedLabel( option.mLabelKey ).c_str(), selected ) ) {
                        lightComponent.SetActiveType( option.mType );
                    }

                    imgui::SetCursorHandOnLastItemHovered();

                    if ( selected ) {
                        ImGui::SetItemDefaultFocus();
                    }
                }

                ImGui::EndCombo();
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::EndTable();
        }

        switch ( lightComponent.GetActiveType() ) {
            case renderer::LightType::eDirectional: {
                const auto guid{ entity.GetComponent<scene::TagComponent>().GetGuid() };
                const auto *world{ mState ? mState->mActiveScene : nullptr };
                const auto sun{ world ? world->FindSunLight() : eastl::nullopt };
                const bool chosen{ world && world->GetAtmosphereSettings().mSunActor == guid };
                const SunRole role{ chosen ? SunRole::eChosen : sun && sun->mGuid == guid ? SunRole::eAutomatic : SunRole::eNone };

                const auto ground{ world && role != SunRole::eNone ? GetGroundIlluminance( *world ) : eastl::nullopt };

                if ( const auto useAsSun{ DrawDirectionalLightOptions( lightComponent, entity.GetComponent<scene::TransformComponent>().GetWorldTransform(), role, ground ) }; useAsSun && mState ) {
                    EditSceneSettings( *mState, MKT_LOC( "undo_sun_light" ), [guid, use = *useAsSun]( scene::World &scene ) {
                        auto settings{ scene.GetAtmosphereSettings() };
                        settings.mSunActor = use ? guid : 0;
                        scene.SetAtmosphereSettings( settings );
                    } );
                }

                break;
            }

            case renderer::LightType::ePoint:
                DrawPointLightOptions( lightComponent );
                break;

            case renderer::LightType::eSpot:
                DrawSpotLightLightOptions( lightComponent );
                break;

            case renderer::LightType::eAreaLight:
                DrawAreaLightOptions( lightComponent );
                break;
            default:;
        }
    }

    auto InspectorPanel::DrawAreaLightOptions( scene::LightComponent &component ) -> void {
        auto &light{ component.Get<renderer::AreaLight>() };

        if ( BeginLightPropertiesTable( "AreaLightProperties" ) ) {
            LightPropertyRow( "inspector_area_light_shape" );
            int shape{ core::as<int>( light.GetShape() ) };

            if ( ImGui::Combo( "##AreaShape", &shape, MKT_LOC( "inspector_area_light_shapes" ).c_str() ) ) {
                light.SetShape( static_cast<renderer::AreaLightShape>( shape ) );
            }

            LightPropertyRow( "inspector_color" );
            auto color{ light.GetColor() };

            if ( imgui::widget::ColorEdit3( "##AreaColor", color ) ) {
                light.SetColor( color );
            }

            LightPropertyRow( "inspector_color_temperature", "inspector_color_temperature_help" );

            if ( DrawColorTemperature( "##AreaTemperature", color ) ) {
                light.SetColor( color );
            }

            LightPropertyRow( "inspector_luminance", "inspector_area_luminance_help" );
            DrawLightIntensity( "##AreaIntensity", renderer::LightType::eAreaLight, light );

            if ( light.GetShape() == renderer::AreaLightShape::eRectangle ) {
                LightPropertyRow( "inspector_area_light_size" );
                auto size{ light.GetSize() };

                if ( DrawFloatVectorProperty( "##AreaSize", &size.x, 2, { 0.0f, FLT_MAX }, "%.2f", true ) ) {
                    light.SetSize( size );
                }

                LightPropertyRow( "inspector_area_light_material_emission" );
                bool materialEmission{ light.IsMaterialEmissionEnabled() };
                if ( imgui::widget::ToggleSwitch( "##AreaMaterialEmission", materialEmission ) ) {
                    light.SetMaterialEmissionEnabled( materialEmission );
                }

                ImGui::BeginDisabled( !materialEmission );
                LightPropertyRow( "inspector_area_light_emission_source" );
                auto *scene{ mState->mActiveScene };
                const auto *selected{ scene->FindByID( light.GetEmissionSourceEntityID() ) };
                const auto preview{ selected ? selected->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( light.GetEmissionSourceEntityID() ? "audio_missing" : "inspector_area_light_self" ) };

                if ( ImGui::BeginCombo( "##AreaEmissionSource", preview.c_str() ) ) {
                    if ( ImGui::Selectable( MKT_LOC( "inspector_area_light_self" ).c_str(), !light.GetEmissionSourceEntityID() ) ) {
                        light.SetEmissionSourceEntityID( 0 );
                    }

                    for ( auto [handle, tag, source]: scene->GetRegistry().view<scene::TagComponent, scene::MaterialComponent>().each() ) {
                        ImGui::PushID( core::as<int>( handle ) );
                        if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == light.GetEmissionSourceEntityID() ) ) {
                            light.SetEmissionSourceEntityID( tag.GetGuid() );
                        }
                        ImGui::PopID();
                    }

                    ImGui::EndCombo();
                }

                if ( ImGui::BeginDragDropTarget() ) {
                    if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                        const auto id{ *static_cast<const core::u64 *>( payload->Data ) };
                        const auto *source{ scene->FindByID( id ) };
                        if ( source && source->HasComponent<scene::MaterialComponent>() ) {
                            light.SetEmissionSourceEntityID( id );
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::EndDisabled();
            }

            if ( light.GetShape() == renderer::AreaLightShape::eTube ) {
                LightPropertyRow( "inspector_area_light_length" );
                auto size{ light.GetSize() };

                if ( DrawFloatProperty( "##AreaLength", &size.x, { 0.0f, 50.0f }, "%.2f m", false ) ) {
                    light.SetSize( size );
                }
            }

            if ( light.GetShape() == renderer::AreaLightShape::eSphere || light.GetShape() == renderer::AreaLightShape::eTube ) {
                LightPropertyRow( "inspector_source_radius" );
                float radius{ light.GetRadius() };

                if ( DrawFloatProperty( "##AreaRadius", &radius, { 0.0f, 10.0f }, "%.2f m", false ) ) {
                    light.SetRadius( radius );
                }
            }

            if ( light.GetShape() != renderer::AreaLightShape::eMesh ) {
                LightPropertyRow( "inspector_area_light_range" );
                float range{ light.GetRange() };

                if ( DrawFloatProperty( "##AreaRange", &range, { 0.0f, 100.0f }, "%.2f m", false ) ) {
                    light.SetRange( range );
                }
            }

            if ( light.GetShape() != renderer::AreaLightShape::eMesh ) {
                LightPropertyRow( "inspector_cast_shadows" );
                bool castShadows{ light.IsShadowCaster() };

                if ( imgui::widget::ToggleSwitch( "##AreaLightShadows", castShadows ) ) {
                    light.SetIsShadowCaster( castShadows );
                }
            }

            if ( light.GetShape() == renderer::AreaLightShape::eRectangle || light.GetShape() == renderer::AreaLightShape::eMesh ) {
                LightPropertyRow( "inspector_two_sided" );
                bool twoSided{ light.IsTwoSided() };

                if ( imgui::widget::ToggleSwitch( "##AreaTwoSided", twoSided ) ) {
                    light.SetTwoSided( twoSided );
                }
            }

            ImGui::EndTable();
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "inspector_area_light_path_tracing" ).c_str() );
        if ( light.GetShape() == renderer::AreaLightShape::eRectangle ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "inspector_area_light_material_emission_help" ).c_str() );
        }
    }

    auto InspectorPanel::DrawTextComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        auto &text{ entity.GetComponent<scene::TextComponent>() };
        ImGui::PushID( static_cast<int>( entity.Get() ) );

        ImGui::SeparatorText( MKT_LOC( "inspector_font" ).c_str() );
        const auto *font{ text.GetFont() };
        ImGui::TextUnformatted( font ? font->GetName().data() : MKT_LOC( "inspector_no_font_selected" ).c_str() );

        if ( font && ImGui::IsItemHovered() ) {
            widget::ItemTooltip( "%s", font->GetPath().GetC_Str() );
        }

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_choose_font", "Choose font..." ).c_str() ) ) {
            std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "inspector_font_files" ).c_str(), "ttf,otf,mktfont" } };
            const filesystem::Path path{ filesystem::OpenFileDialog( filters ) };

            if ( !path.IsEmpty() ) {
                threading::TaskService::Get()->ExecuteWorkerTask(
                    [this, pEntity = MKT_ADDRESSOF( entity ), path]() mutable -> void {
                        // We do not know if by the time this worker
                        // runs this entity still has a text component
                        if ( !pEntity->HasComponent<TextComponent>() ) {
                            return;
                        }

                        auto &textComponent{ pEntity->GetComponent<TextComponent>() };
                        FontHandle font{ asset::AssetRegistryService::Get()->LoadNow<asset::Font>( path ).GetResource() };
                        if ( !font.IsEmpty() ) {
                            textComponent.SetFont( font );
                        }
                    } );
            }
        }

        ImGui::SeparatorText( MKT_LOC( "inspector_text_material" ).c_str() );

        auto assigned{ text.GetMaterial() };
        ImGui::TextUnformatted( assigned ? assigned->GetName().c_str() : MKT_LOC( "inspector_default_component_tint" ).c_str() );
        const auto assignMaterial{ [&]( const filesystem::Path &path ) {
            try {
                auto loaded{ material::LoadMaterial( filesystem::FileHandle::New( path ) ) };

                if ( !dynamic_cast<material::TextMaterial *>( loaded.GetPtr() ) ) {
                    MKT_THROW_RUNTIME_ERROR( MKT_LOC( "inspector_choose_a_text_material_for_a_text_component" ).c_str() );
                }

                text.SetMaterial( loaded.As<material::TextMaterial>() );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "{}", string::Format( fmt::runtime( MKT_LOC( "inspector_text_material" ).c_str() ), error.what() ) );
            }
        } };

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_choose_text_material", "Choose text material..." ).c_str() ) ) {
            std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "inspector_mikoto_material" ).c_str(), "mktmtl" } };
            const auto path{ filesystem::OpenFileDialog( filters ) };

            if ( !path.IsEmpty() ) {
                assignMaterial( path );
            }
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                if ( payload->DataSize > 0 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                    assignMaterial( filesystem::Path{ static_cast<const char *>( payload->Data ) } );
                }
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_clear_material", "Clear material" ).c_str() ) ) {
            text.SetMaterial( core::Ref<material::TextMaterial>::CreateEmpty() );
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "inspector_material_color_and_opacity_multiply_the_component_tint" ).c_str() );
        ImGui::SeparatorText( MKT_LOC( "inspector_layout" ).c_str() );

        i32 space{ text.IsWorldText() ? 1 : 0 };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_space", "Space" ) ).c_str(), &space, MKT_LOC( "inspector_screen_world" ).c_str() ) ) {
            text.SetIsWorldText( space == 1 );
        }

        ImGui::TextWrapped( "%s", text.IsWorldText() ? MKT_LOC( "inspector_size_and_spacing_use_world_units_the_origin_is_the" ).c_str() : MKT_LOC( "inspector_size_spacing_and_position_use_render_pixels_from_the_top" ).c_str() );

        if ( !text.IsWorldText() ) {
            auto &placement = text.GetScreenPlacement();
            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_position_px", "Position (px)" ).c_str(), glm::value_ptr( placement.mPosition ), 2, { 0, 0 }, "%.3f", false );
            float angle = glm::degrees( placement.mRotation );

            if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_rotation", "Rotation" ).c_str(), &angle, { 0, 0 }, "%.3f", false ) ) {
                core::float2 center{};

                if ( font ) {
                    const auto layout{ text::LayoutText( *font, text.GetUnicodeContents(), text.GetLayoutOptions() ) };
                    center = ( layout.mMinimum + layout.mMaximum ) * 0.5f;
                }

                // Keep the visible center fixed while the layout origin follows its alignment.
                // Pivot reference: https://www.sfml-dev.org/tutorials/3.0/graphics/transform/#origin
                const core::float4 pivot{ center, 0.0f, 1.0f };
                const core::float2 before{ text::ScreenTextModel( placement ) * pivot };
                placement.mRotation = glm::radians( angle );
                const core::float2 after{ text::ScreenTextModel( placement ) * pivot };
                placement.mPosition += before - after;
            }

            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_scale", "Scale" ).c_str(), glm::value_ptr( placement.mScale ), 2, { 0.01f, 100.0f }, "%.2f", true );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_reset_screen_placement", "Reset screen placement" ).c_str() ) ) {
                placement = {};
            }
        }

        i32 alignment{ static_cast<int>( text.GetAlignment() ) };

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_alignment", "Alignment" ) ).c_str(), &alignment, MKT_LOC( "inspector_left_center_right" ).c_str() ) ) {
            text.SetAlignment( static_cast<scene::TextAlignment>( alignment ) );
        }

        float size{ text.GetSize() };
        float spacing{ text.GetSpacing() };
        float lineSpacing{ text.GetLineSpacing() };

        if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_font_size", "Font size" ).c_str(), &size, { scene::TextComponent::GetMinLetterSize(), scene::TextComponent::GetMaxLetterSize() }, "%.3f", true ) ) {
            text.SetSize( size );
        }

        if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_letter_spacing", "Letter spacing" ).c_str(), &spacing, { scene::TextComponent::GetMinLetterSpacing(), scene::TextComponent::GetMaxLetterSpacing() }, "%.3f", true ) ) {
            text.SetSpacing( spacing );
        }

        if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_line_spacing", "Line spacing" ).c_str(), &lineSpacing, { 0.1f, 10.0f }, "%.2fx", true ) ) {
            text.SetLineSpacing( lineSpacing );
        }

        TextInspector::DrawStyle( text );

        if ( text.IsWorldText() ) {
            TextInspector::DrawLetters( text );
        }

        // Screen text only: a rounded card behind the text block.
        if ( !text.IsWorldText() ) {
            auto background{ text.GetBackground() };

            if ( ImGui::ColorEdit4( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_text_background", "Background" ) ).c_str(), glm::value_ptr( background ), ImGuiColorEditFlags_AlphaBar ) ) {
                text.SetBackground( background );
            }

            core::f32 padding{ text.GetBackgroundPadding() };

            if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_text_background_padding", "Background padding" ).c_str(), &padding,
                     { 0.0f, scene::TextComponent::kMaxBackgroundPadding }, "%.0f px", false ) ) {
                text.SetBackgroundPadding( padding );
            }
        }

        ImGui::SeparatorText( MKT_LOC( "inspector_text" ).c_str() );
        eastl::string contents = text.GetContents();
        {
            // The editable sample uses the component's selected face, while
            // surrounding inspector controls keep the normal editor font.
            const auto previewFont{ font ? imgui::ImGuiService::Get()->PushFont( font->GetFile().GetC_Str() )
                                         : ImGuiScopedTextFont{ ImGuiScopedTextFont::Invalid } };

            if ( imgui::widget::TextArea( contents ) ) {
                text.SetContents( contents );
            }
        }

        const auto decoded = text::GetUnicodeFromUtf8( text.GetContents() );
        ImGui::TextDisabled( MKT_LOC( "inspector_code_points_utf_8_bytes" ).c_str(), size_t( decoded.size() ), size_t( text.GetContents().size() ) );

        if ( font ) {
            const auto layout = text::LayoutText( *font, { decoded.data(), decoded.size() }, text.GetLayoutOptions() );

            if ( layout.mMissingGlyphs ) {
                ImGui::TextWrapped( MKT_LOC( "inspector_characters_have_no_loaded_glyph_new_glyphs_load_when_rendered" ).c_str(), layout.mMissingGlyphs );
            }

            ImGui::TextDisabled( MKT_LOC( "inspector_glyphs_across_pages" ).c_str(), font->GetGlyphCount(), font->GetPages().size() );
        }

        ImGui::PopID();
    }

    // 2D: the sections are SpriteInspector's; edits mark the scene unsaved.
    auto InspectorPanel::DrawSpriteRendererComponentTab( scene::Actor &entity ) -> void {
        if ( SpriteInspector::DrawSprite( entity.GetComponent<scene::SpriteRendererComponent>() ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawTilemapComponentTab( scene::Actor &entity ) -> void {
        if ( SpriteInspector::DrawTilemap( entity.GetComponent<scene::TilemapComponent>() ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    // Decals: the section is DecalInspector's; edits mark the scene unsaved.
    auto InspectorPanel::DrawDecalComponentTab( scene::Actor &entity ) -> void {
        const core::u64 id{ entity.GetComponent<scene::TagComponent>().GetGuid() };

        if ( DecalInspector::DrawDecal( entity.GetComponent<scene::DecalComponent>(), *mState, id ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    // Reflection probes: the section is ReflectionProbeInspector's; edits mark the scene unsaved.
    auto InspectorPanel::DrawReflectionProbeComponentTab( scene::Actor &entity ) -> void {
        if ( ReflectionProbeInspector::DrawReflectionProbe( *mState->mActiveScene, entity ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawProbeVolumeComponentTab( scene::Actor &entity ) -> void {
        if ( ProbeVolumeInspector::DrawProbeVolume( *mState->mActiveScene, entity ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawSmokeComponentTab( scene::Actor &entity ) -> void {
        if ( mSmokeInspector.DrawSmoke( *mState->mActiveScene, entity ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawDestructibleComponentTab( scene::Actor &entity ) -> void {
        if ( DestructibleInspector::DrawDestructible( *mState, entity ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawWeatherComponentTab( scene::Actor &entity ) -> void {
        if ( WeatherInspector::DrawWeather( *mState->mActiveScene, entity ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawSplineComponentTab( scene::Actor &entity ) -> void {
        auto &spline{ entity.GetComponent<scene::SplineComponent>() };
        auto points{ spline.GetPoints() };
        bool isClosed{ spline.IsClosed() };
        bool changed{};

        if ( DrawSwitchProperty( MKT_LOC( "spline_closed" ), isClosed ) ) {
            spline.SetClosed( isClosed );
            mState->mHasUnsavedChanges = true;
        }

        if ( ImGui::BeginTable( "##SplinePoints", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            ImGui::TableSetupColumn( MKT_LOC( "spline_position" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 0.7f );
            ImGui::TableSetupColumn( MKT_LOC( "spline_width" ).c_str(), ImGuiTableColumnFlags_WidthStretch, 0.3f );
            ImGui::TableSetupColumn( "##Remove", ImGuiTableColumnFlags_WidthFixed );
            ImGui::TableHeadersRow();

            for ( core::usize index{}; index < points.size(); ++index ) {
                auto &point{ points[index] };
                ImGui::PushID( static_cast<int>( index ) );
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::DragFloat3( "##Position", glm::value_ptr( point.mPosition ), 0.1f );
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
                changed |= ImGui::DragFloat( "##Width", &point.mWidth, 0.01f, 0.01f, 100.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp );
                ImGui::TableNextColumn();
                ImGui::BeginDisabled( points.size() <= scene::SplineComponent::kFewestPoints );
                const bool removes{ imgui::widget::IconButton( "##Remove", ICON_MD_CLOSE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) };
                ImGui::EndDisabled();
                ImGui::PopID();

                if ( removes ) {
                    points.erase( points.begin() + index );
                    changed = true;
                    break;
                }
            }

            ImGui::EndTable();
        }

        // A new point goes on as the last stretch did.
        if ( ImGui::Button( MKT_LOC( "spline_add_point" ).c_str(), { -1.0f, 0.0f } ) ) {
            auto point{ points.back() };
            point.mPosition += point.mPosition - points[points.size() - 2].mPosition;
            points.push_back( point );
            changed = true;
        }

        ImGui::TextWrapped( "%s", MKT_LOC( "spline_help" ).c_str() );

        if ( changed ) {
            spline.SetPoints( eastl::move( points ) );
            mState->mHasUnsavedChanges = true;
        }
    }

    // Spring arms: the section is SpringArmInspector's; edits mark the scene unsaved.
    auto InspectorPanel::DrawSpringArmComponentTab( scene::Actor &entity ) -> void {
        if ( SpringArmInspector::DrawSpringArm( entity.GetComponent<scene::SpringArmComponent>(), mState->mActiveScene ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawNetworkActorComponentTab( scene::Actor &entity ) -> void {
        if ( DrawNetworkActor( entity, *mState->mActiveScene ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    auto InspectorPanel::DrawSequencePlayerComponentTab( scene::Actor &entity ) -> void {
        if ( DrawSequencePlayer( *mState, entity.GetComponent<scene::SequencePlayerComponent>() ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    // Camera shake sources: the section is CameraShakeInspector's; edits mark the scene unsaved.
    auto InspectorPanel::DrawCameraShakeSourceComponentTab( scene::Actor &entity ) -> void {
        const auto owner{ entity.GetComponent<scene::TagComponent>().GetGuid() };

        if ( CameraShakeInspector::DrawSource( entity.GetComponent<scene::CameraShakeSourceComponent>(), mState->mActiveScene, owner ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    // The group field's buttons step by one.
    static constexpr core::u32 kOutlineGroupStep{ 1 };

    auto InspectorPanel::DrawOutlineComponentTab( scene::Actor &entity ) -> void {
        auto &outline{ entity.GetComponent<scene::OutlineComponent>() };
        bool changed{ DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enabled", "Enabled" ), outline.mEnabled ) };

        ImGui::BeginDisabled( !outline.mEnabled );
        changed |= ImGui::ColorEdit4( PropertyLabel( MKT_LOC( "outline_color" ) ).c_str(), glm::value_ptr( outline.mColor ), ImGuiColorEditFlags_AlphaBar );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "outline_width" ) ).c_str(), &outline.mWidth, scene::OutlineComponent::kMinWidth, scene::OutlineComponent::kMaxWidth, "%.1f px" );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "outline_fade" ) ).c_str(), &outline.mFade, 0.0f, 1.0f, "%.2f" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "outline_fade_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "outline_behind_objects" ) ).c_str(), &outline.mBehindObjects, 0.0f, 1.0f, "%.2f" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "outline_behind_objects_help" ).c_str() );
        changed |= ImGui::InputScalar( PropertyLabel( MKT_LOC( "outline_group" ) ).c_str(), ImGuiDataType_U32, &outline.mGroup, &kOutlineGroupStep );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "outline_group_help" ).c_str() );
        ImGui::EndDisabled();

        if ( changed ) {
            outline.Sanitize();
            mState->mHasUnsavedChanges = true;
        }
    }

    // UI documents: the section is UiDocumentInspector's; edits mark the scene unsaved.
    auto InspectorPanel::DrawUiDocumentComponentTab( scene::Actor &entity ) -> void {
        const auto owner{ entity.GetComponent<scene::TagComponent>().GetGuid() };

        if ( UiDocumentInspector::DrawUiDocument( entity.GetComponent<scene::UiDocumentComponent>(), mState->mActiveScene, owner ) ) {
            mState->mHasUnsavedChanges = true;
        }
    }

    // Where the listener is and faces: read from the transform, or edited here when it doesn't follow it.
    static auto DrawListenerPose( scene::AudioListenerComponent &component, const audio::AudioListener *listener,
        const core::float4x4 &transform, const core::double3 &origin ) -> void {
        // As the fields show it: in the world, not relative to its origin, and in the listener's own axes.
        const auto getFollowedPose = [&] {
            auto pose{ component.GetListeningPose( transform, origin ) };
            pose.mPosition = core::float3{ core::double3{ pose.mPosition } + origin };
            pose.mForward = audio::AudioDirection( pose.mForward, scene::AudioListenerPose{}.mForward );
            pose.mUp = audio::AudioDirection( pose.mUp, scene::AudioListenerPose{}.mUp );
            pose.mVelocity = listener ? listener->GetVelocity() : core::float3{};
            return scene::ConvertListenerPose( pose, math::kEngineCoordinateSystem, component.GetCoordinateSystem() );
        };

        bool usesRenderer{ component.UsesRendererCoordinates() };

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_listener_renderer_coordinates", "RendererCoordinates" ), usesRenderer ) ) {
            component.SetCoordinateSystem( usesRenderer ? eastl::optional<math::CoordinateSystem>{} : component.GetCoordinateSystem() );
        }

        // Combo items follow CoordinateSystem.
        int system{ core::as<int>( component.GetCoordinateSystem() ) };
        ImGui::BeginDisabled( usesRenderer );

        if ( ImGui::Combo( PropertyLabel( MKT_LOC( "coordinate_system" ) ).c_str(), &system, MKT_LOC( "coordinate_system_options" ).c_str() ) ) {
            component.SetCoordinateSystem( static_cast<math::CoordinateSystem>( system ) );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_listener_coordinate_system_help" ).c_str() );

        bool follows{ component.FollowsTransform() };

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_listener_follow_transform", "FollowTransform" ), follows ) ) {
            // Its own pose starts where it was, so nothing jumps.
            if ( !follows ) {
                auto pose{ getFollowedPose() };
                pose.mVelocity = {};
                component.SetPose( pose );
            }

            component.SetFollowsTransform( follows );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_listener_follow_transform_help" ).c_str() );
        ImGui::Spacing();

        auto pose{ follows ? getFollowedPose() : component.GetPose() };
        ImGui::BeginDisabled( follows );
        bool changed{ DrawVec3Transform( MKT_LOC( "inspector_position" ).c_str(), pose.mPosition ) };
        changed |= DrawVec3Transform( MKT_LOC( "inspector_listener_forward" ).c_str(), pose.mForward );
        changed |= DrawVec3Transform( MKT_LOC( "inspector_listener_up" ).c_str(), pose.mUp );
        changed |= DrawVec3Transform( MKT_LOC( "audio_panel_velocity" ).c_str(), pose.mVelocity );
        ImGui::EndDisabled();

        if ( changed && !follows ) {
            component.SetPose( pose );
        }

        ImGui::Spacing();
    }

    auto InspectorPanel::DrawAudioListenerComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        auto &component{ entity.GetComponent<scene::AudioListenerComponent>() };
        bool enabled{ component.IsEnabled() };

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enabled", "Enabled" ), enabled ) ) {
            component.SetEnabled( enabled );
        }

        mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_enabled_listeners_can_hear_3d_sources_sources_use_the_closest" ).c_str() );

        const auto *slot{ entity.HasComponent<scene::AudioListenerSlot>() ? entity.GetComponent<scene::AudioListenerSlot>().GetListener() : nullptr };
        DrawListenerPose( component, slot, entity.GetComponent<scene::TransformComponent>().GetWorldTransform(), mState->mActiveScene->GetOrigin() );

        if ( !slot ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_no_listener_slot_allocated" ).c_str() );

            // The audio system asks the device for a slot again.
            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_allocate_listener", "Allocate listener" ).c_str() ) ) {
                entity.RemoveComponent<scene::AudioListenerSlot>();
            }

            return;
        }

        ImGui::Text( MKT_LOC( "inspector_listener" ).c_str(), slot->GetIndex() + 1 );
        ImGui::Text( MKT_LOC( "inspector_speed_units_s" ).c_str(), glm::length( slot->GetVelocity() ) );
    }

    auto InspectorPanel::DrawAudioRoutingField( const char *label, core::u64 &output, core::u64 mixer, core::u64 self, bool mixerOnly ) -> bool {
        auto *scene{ mState->mActiveScene };

        const auto accepts = [&]( scene::Actor *candidate ) {
            if ( !candidate ) {
                return false;
            }

            const auto id{ candidate->GetComponent<scene::TagComponent>().GetGuid() };

            if ( id == self ) {
                return false;
            }

            if ( candidate->HasComponent<scene::AudioMixerComponent>() ) {
                return !mixer || id == mixer;
            }

            if ( mixerOnly || !candidate->HasComponent<scene::AudioMixerGroupComponent>() ) {
                return false;
            }

            if ( !self ) {
                return true;
            }

            if ( candidate->GetComponent<scene::AudioMixerGroupComponent>().mMixerID != mixer ) {
                return false;
            }

            ankerl::unordered_dense::set<core::u64> visited{};

            while ( candidate && candidate->HasComponent<scene::AudioMixerGroupComponent>() ) {
                const core::u64 next{ candidate->GetComponent<scene::TagComponent>().GetGuid() };

                if ( next == self || !visited.insert( next ).second ) {
                    return false;
                }

                candidate = scene->FindByID( candidate->GetComponent<scene::AudioMixerGroupComponent>().mOutputID );
            }

            return true;
        };

        bool changed{};
        const auto assign = [&]( scene::Actor *candidate ) {
            if ( accepts( candidate ) ) {
                const core::u64 id{ candidate->GetComponent<scene::TagComponent>().GetGuid() };
                output = id == mixer ? 0 : id;
                changed = true;
            }
        };

        ImGui::PushID( label );
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( label );
        ImGui::SameLine( 90 );

        const auto *selected{ scene->FindByID( output ) };
        const eastl::string preview{ selected ? selected->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( output ? "audio_missing" : mixer   ? "audio_master"
                                                                                                                                         : mixerOnly ? "audio_none"
                                                                                                                                                     : "audio_device" ) };
        ImGui::SetNextItemWidth( -1 );

        if ( ImGui::BeginCombo( "##Routing", preview.c_str() ) ) {
            if ( ImGui::Selectable( mixerOnly ? MKT_LOC( "audio_none" ).c_str() : mixer ? MKT_LOC( "audio_master" ).c_str()
                                                                                        : MKT_LOC( "audio_device" ).c_str(),
                     !output ) ) {
                output = 0;
                changed = true;
            }

            for ( const auto handle: scene->GetRegistry().view<scene::TagComponent>( entt::exclude<scene::RenderPartComponent> ) ) {
                auto *candidate{ scene->FindByHandle( handle ) };

                if ( !accepts( candidate ) ) {
                    continue;
                }

                ImGui::PushID( static_cast<int>( handle ) );

                if ( ImGui::Selectable( candidate->GetComponent<scene::TagComponent>().GetTag().c_str(), candidate == selected ) ) {
                    assign( candidate );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                assign( scene->FindByID( *static_cast<const core::u64 *>( payload->Data ) ) );
            }

            ImGui::EndDragDropTarget();
        }

        imgui::widget::ItemTooltip( mixerOnly ? MKT_LOC( "audio_drop_mixer" ).c_str() : MKT_LOC( "audio_drop_output" ).c_str() );

        ImGui::PopID();
        return changed;
    }

    auto InspectorPanel::DrawAudioMixerComponentTab( scene::Actor &entity ) -> void {
        auto &component{ entity.GetComponent<scene::AudioMixerComponent>() };

        auto volume{ component.GetVolume() };
        if ( DrawFloatProperty( MKT_LOC( "audio_volume" ).c_str(), &volume, { 0, 20 }, "%.2fx", false ) ) {
            component.SetVolume( volume );
        }

        auto isMuted{ component.IsMuted() };
        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_mute", "Mute" ), isMuted ) ) {
            component.SetMute( isMuted );
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "audio_device_output" ).c_str() );
        ImGui::SeparatorText( MKT_LOC( "audio_groups" ).c_str() );

        const auto id{ entity.GetComponent<scene::TagComponent>().GetGuid() };

        for ( auto &&entry:
            mState->mActiveScene->GetRegistry().view<scene::AudioMixerGroupComponent, scene::TagComponent>().each() ) {
            const auto handle{ std::get<0>( entry ) };
            auto &group{ std::get<1>( entry ) };
            auto &tag{ std::get<2>( entry ) };

            if ( group.mMixerID != id ) {
                continue;
            }

            ImGui::PushID( static_cast<int>( handle ) );

            if ( ImGui::Selectable( tag.GetTag().c_str() ) ) {
                mState->SelectEntity( mState->mActiveScene->FindByHandle( handle ) );
            }

            ImGui::PopID();
        }

        if ( ImGui::Button( MKT_LOC( "audio_create_group" ).c_str() ) ) {
            auto *group{ mState->mActiveScene->CreateActor(
                scene::ActorCreateInfo{
                    .mName = MKT_LOC( "audio_group_name" ).c_str(),
                    .mEntityType = scene::ActorType::eSound } ) };

            if ( group ) {
                group->AddComponent<scene::AudioMixerGroupComponent>().mMixerID = id;
            }
        }
    }

    auto InspectorPanel::DrawAudioMixerGroupComponentTab( scene::Actor &entity ) -> void {
        auto &component{ entity.GetComponent<scene::AudioMixerGroupComponent>() };
        const core::u64 id{ entity.GetComponent<scene::TagComponent>().GetGuid() };

        if ( DrawAudioRoutingField( MKT_LOC( "audio_mixer" ).c_str(), component.mMixerID, 0, id, true ) ) {
            component.mOutputID = 0;
        }

        ImGui::BeginDisabled( !component.mMixerID );

        DrawAudioRoutingField( MKT_LOC( "audio_output" ).c_str(), component.mOutputID, component.mMixerID, id );

        ImGui::EndDisabled();

        DrawFloatProperty( MKT_LOC( "audio_volume" ).c_str(), &component.mVolume, { 0, 20 }, "%.2fx", false );
        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_mute", "Mute" ), component.mMuted );
        ImGui::TextWrapped( "%s", MKT_LOC( "audio_group_help" ).c_str() );
    }

    // The playback speeds the Inspector offers ( the media clock accepts 0.25 to 4 ).
    static constexpr core::f32 kMinVideoSpeed{ 0.25f };
    static constexpr core::f32 kMaxVideoSpeed{ 4.0f };

    // The screen's light: a rectangle area light on the screen whose emission is the video.
    static auto AddVideoScreenLight( scene::World &world, scene::Actor &screen, const material::VideoMaterialDescription &material ) -> scene::Actor * {
        auto *light{ world.CreateActor( &screen, "Screen light" ) };

        if ( !light ) {
            return nullptr;
        }

        auto &component{ light->AddComponent<scene::LightComponent>() };
        component.SetActiveType( renderer::LightType::eAreaLight );

        auto &area{ component.Get<renderer::AreaLight>() };
        area.SetShape( renderer::AreaLightShape::eRectangle );
        // Sized to the screen's 16:9-style aspect within its mesh; the luminance matches the picture's.
        const auto aspect{ material.mScreenAspect > 0.0f ? material.mScreenAspect : 1.0f };
        area.SetSize( aspect >= 1.0f ? core::float2{ 2.0f, 2.0f / aspect } : core::float2{ 2.0f * aspect, 2.0f } );
        area.SetIntensity( material.mLuminance );
        area.SetColor( core::float3{ 1.0f } );
        area.SetMaterialEmissionEnabled( true );
        area.SetEmissionSourceEntityID( screen.GetComponent<scene::TagComponent>().GetGuid() );
        return light;
    }

    auto InspectorPanel::DrawVideoMaterial( scene::Actor &entity, const scene::ScreenMaterial *material, const filesystem::Path &asset,
        const eastl::function<void( const filesystem::Path & )> &setAsset ) -> void {
        using namespace mikoto::material;

        // The material's actions sit beside its file as icons.
        static constexpr f32 kMaterialIconCount{ 4.0f };

        if ( !ImGui::CollapsingHeader( string::Format( "{}###VideoMaterial", MKT_LOC( "video_material" ) ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        // The material file: dropped from the Content Browser, created from a preset, or the default.
        auto resource{ material ? material->GetResource() : VideoMaterialHandle{} };
        const ImVec2 iconSize{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const float icons{ ( iconSize.x + ImGui::GetStyle().ItemSpacing.x ) * kMaterialIconCount };
        const bool hasAsset{ !asset.IsEmpty() };
        eastl::string name{ hasAsset ? eastl::string{ asset.GetFilename() } : eastl::string{} };
        ImGui::SetNextItemWidth( eastl::max( ImGui::GetContentRegionAvail().x - icons, 1.0f ) );
        ImGui::InputTextWithHint( "##VideoMaterialPath", MKT_LOC( "video_material_default" ).c_str(), name.data(), name.size() + 1, ImGuiInputTextFlags_ReadOnly );

        if ( hasAsset && ImGui::IsItemHovered() ) {
            imgui::widget::ItemTooltip( "%s", asset.GetC_Str() );
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                const filesystem::Path path{ static_cast<const char *>( payload->Data ) };

                if ( IsVideoMaterialFile( path ) ) {
                    setAsset( path );
                }
            }

            ImGui::EndDragDropTarget();
        }

        const auto saveAs{ [&]( VideoMaterial &created ) {
            if ( const auto file{ editor::SaveVideoMaterialAs( created ) }; !file.IsEmpty() ) {
                setAsset( file );
            }
        } };

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##VideoMaterialNew", ICON_MD_ADD, iconSize ) ) {
            ImGui::OpenPopup( "VideoMaterialPresets" );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_new" ).c_str() );

        if ( ImGui::BeginPopup( "VideoMaterialPresets" ) ) {
            for ( u32 preset{}; preset < static_cast<u32>( VideoMaterialPreset::eCount ); ++preset ) {
                const auto presetName{ GetVideoMaterialPresetName( static_cast<VideoMaterialPreset>( preset ) ) };

                if ( ImGui::MenuItem( eastl::string{ presetName }.c_str() ) ) {
                    VideoMaterial created{ presetName, MakeVideoMaterialPreset( static_cast<VideoMaterialPreset>( preset ) ) };
                    saveAs( created );
                }
            }

            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !resource );

        // Make unique: a copy, graph included, for this screen alone.
        if ( imgui::widget::IconButton( "##VideoMaterialUnique", ICON_MD_CONTENT_COPY, iconSize ) && resource ) {
            VideoMaterial copy{ *resource };
            saveAs( copy );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_make_unique" ).c_str() );
        ImGui::SameLine();

        // The graph and the settings in the Material Editor.
        if ( imgui::widget::IconButton( "##VideoMaterialEdit", ICON_FA_DIAGRAM_PROJECT, iconSize ) && resource ) {
            mState->mEditMaterial = core::Ref<asset::Material>::New( resource.As<IMaterial>() );
            mState->mOpen.mMaterial.Request( mState->mEditMaterial );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_edit_graph" ).c_str() );
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled( !hasAsset );

        if ( imgui::widget::IconButton( "##VideoMaterialClear", ICON_MD_CLOSE, iconSize ) ) {
            setAsset( {} );
        }

        imgui::widget::TooltipText( MKT_LOC( "video_material_clear" ).c_str() );
        ImGui::EndDisabled();

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_LIGHTBULB, MKT_LOC( "video_material_add_light" ) ).c_str(), ImVec2{ -FLT_MIN, 0.0f } ) && mState->mActiveScene ) {
            if ( auto *light{ AddVideoScreenLight( *mState->mActiveScene, entity, material ? material->GetSettings() : VideoMaterialDescription{} ) } ) {
                RecordCreatedActor( *mState, *light );
            }
        }

        if ( !resource ) {
            ImGui::PushTextWrapPos( 0.0f );
            ImGui::TextDisabled( "%s", MKT_LOC( "video_material_default_help" ).c_str() );
            ImGui::PopTextWrapPos();
            return;
        }

        // Edits go to the shared material and its file, so every screen using it changes.
        if ( DrawVideoMaterialProperties( *resource ) ) {
            ( void )SaveVideoMaterial( *resource );
        }
    }

    auto InspectorPanel::DrawVideoComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        using mediaplayer::PlaybackState;

        auto &component{ entity.GetComponent<scene::VideoComponent>() };
        auto playback{ entity.HasComponent<scene::VideoScreen>() ? entity.GetComponent<scene::VideoScreen>().GetPlayback() : mediaplayer::VideoPlaybackHandle{} };
        const auto clip{ playback ? playback->GetClip() : core::Ref<asset::VideoClip>{} };
        const auto state{ playback ? playback->GetState() : PlaybackState::eLoading };
        const bool failed{ state == PlaybackState::eFailed };
        const bool ready{ clip && !failed };
        const auto &clipPath{ component.GetClip().GetPath() };
        const bool hasClip{ component.GetClip().GetID() != 0 };

        // The clip: its file name ( full path on hover ), a drop target, and buttons to pick or view it.
        const ImVec2 clipButton{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const float buttons{ ( clipButton.x + ImGui::GetStyle().ItemSpacing.x ) * 2.0f };
        eastl::string name{ hasClip ? eastl::string{ clipPath.GetFilename() } : eastl::string{} };
        ImGui::SetNextItemWidth( eastl::max( ImGui::GetContentRegionAvail().x - buttons, 1.0f ) );
        ImGui::InputTextWithHint( "##VideoClip", MKT_LOC( "inspector_video_choose_to_preview" ).c_str(), name.data(), name.size() + 1, ImGuiInputTextFlags_ReadOnly );

        if ( hasClip && ImGui::IsItemHovered() ) {
            imgui::widget::ItemTooltip( "%s", clipPath.GetC_Str() );
        }

        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_VIDEO" ) } ) {
                component.SetClip( asset::AssetRef<asset::VideoClip>{ filesystem::Path{ static_cast<const char *>( payload->Data ) } } );
            }

            ImGui::EndDragDropTarget();
        }

        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##VideoChoose", ICON_MD_FOLDER_OPEN, clipButton ) ) {
            const auto selected{ filesystem::OpenFileDialog( { { "MP4 video", "mp4" } } ) };

            if ( !selected.IsEmpty() ) {
                component.SetClip( asset::AssetRef<asset::VideoClip>{ selected } );
            }
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_choose_clip" ).c_str() );

        ImGui::SameLine();
        ImGui::BeginDisabled( !hasClip );

        if ( imgui::widget::IconButton( "##VideoViewer", ICON_MD_OPEN_IN_NEW, clipButton ) ) {
            mState->mOpen.mVideo.Request( clipPath );
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "content_browser_open_video_viewer" ).c_str() );

        // What the clip is, in one quiet line.
        if ( ready ) {
            const auto &info{ clip->GetInfo() };
            const auto frames{ clip->GetSamples( mediaplayer::TrackKind::eVideo ).size() };
            const auto rate{ info.mDurationSeconds > 0 ? frames / info.mDurationSeconds : 0.0 };
            ImGui::TextDisabled( "%u x %u  ·  %.2f fps%s%s", info.mVideo.mWidth, info.mVideo.mHeight, rate,
                info.mAudioTracks.empty() ? "  ·  " : "", info.mAudioTracks.empty() ? MKT_LOC( "video_viewer_no_audio" ).c_str() : "" );
        }

        // Transport: the timeline, then play or pause and stop.
        bool changed{};
        auto settings{ component.GetPlaybackSettings() };
        const bool playing{ state == PlaybackState::ePlaying };

        // TODO: Find better video play icons
        const eastl::string iconPlay{ imgui::GetStringFromUnicode( 1 ) };
        const eastl::string iconPause{ imgui::GetStringFromUnicode( 1 ) };
        const eastl::string iconStop{ imgui::GetStringFromUnicode( 1 ) };
        const eastl::string iconLoop{ imgui::GetStringFromUnicode( 1 ) };

        // Timeline on its own row so it keeps the full width; the labelled transport sits below it.
        ImGui::BeginDisabled( !ready );
        auto position{ ready ? playback->GetTimeSeconds() : 0.0 };

        if ( imgui::widget::MediaTimeline( "##VideoTimeline", position, ready ? clip->GetInfo().mDurationSeconds : 0.0 ) ) {
            playback->Seek( position );
        }

        const auto playLabel{ MKT_LOC( "inspector_play" ) };
        const auto pauseLabel{ MKT_LOC( "inspector_pause" ) };
        const auto resumeLabel{ MKT_LOC( "inspector_resume" ) };
        const auto &toggleLabel{ playing ? pauseLabel : state == PlaybackState::ePaused ? resumeLabel : playLabel };
        const auto buttonSize{ GetHalfRowButtonSize() };

        if ( imgui::widget::IconLabelButton( "##VideoPlay", playing ? ICON_MD_PAUSE : ICON_MD_PLAY_ARROW, toggleLabel, false, buttonSize ) ) {
            playing ? playback->Pause() : playback->Play();
        }

        ImGui::SameLine();

        if ( imgui::widget::IconLabelButton( "##VideoStop", ICON_MD_STOP, MKT_LOC( "inspector_stop" ), false, buttonSize ) ) {
            playback->Stop();
        }

        ImGui::EndDisabled();

        if ( failed ) {
            ImGui::PushTextWrapPos( 0.0f );
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", playback->GetError().c_str() );
            ImGui::PopTextWrapPos();
        }
        else if ( hasClip && !ready ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_video_loading" ).c_str() );
        }

        if ( ImGui::CollapsingHeader( string::Format( "{}###VideoPlayback", MKT_LOC( "inspector_playback" ) ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            changed |= DrawSwitchProperty( MKT_LOC( "inspector_loop" ), settings.mLooping );
            changed |= DrawSwitchProperty( MKT_LOC( "inspector_play_on_start" ), settings.mPlayOnStart );
            changed |= DrawFloatProperty( MKT_LOC( "inspector_speed" ), &settings.mSpeed, { kMinVideoSpeed, kMaxVideoSpeed }, "%.2fx", true );
        }

        if ( ImGui::CollapsingHeader( string::Format( "{}###VideoSound", MKT_LOC( "inspector_video_sound" ) ).c_str() ) ) {
            changed |= DrawSwitchProperty( string::Format( "{}##VideoSoundEnabled", MKT_LOC( "video_viewer_sound" ) ), settings.mAudioEnabled );
            ImGui::BeginDisabled( !settings.mAudioEnabled );

            // Several sound tracks ( languages ) show once the clip has loaded.
            if ( clip && clip->GetInfo().mAudioTracks.size() > 1 ) {
                const auto &tracks{ clip->GetInfo().mAudioTracks };
                const auto selected{ settings.mAudioTrack < tracks.size() ? settings.mAudioTrack : 0u };
                const auto label{ [&]( u32 index ) { return string::Format( "{} ( {} )", index + 1, tracks[index].mLanguage.c_str() ); } };
                ImGui::TextUnformatted( MKT_LOC( "inspector_audio_track" ).c_str() );
                ImGui::SetNextItemWidth( -FLT_MIN );

                if ( ImGui::BeginCombo( "##VideoAudioTrack", label( selected ).c_str() ) ) {
                    for ( u32 index{}; index < tracks.size(); ++index ) {
                        if ( ImGui::Selectable( label( index ).c_str(), index == selected ) ) {
                            settings.mAudioTrack = index;
                            changed = true;
                        }
                    }

                    ImGui::EndCombo();
                }
            }

            changed |= DrawFloatProperty( MKT_LOC( "inspector_volume" ), &settings.mAudio.mVolume, { 0, 4 }, "%.2f", false );
            changed |= DrawSwitchProperty( MKT_LOC( "inspector_spatial_audio" ), settings.mAudio.mSpatialized );

            if ( settings.mAudio.mSpatialized ) {
                changed |= DrawSwitchProperty( MKT_LOC( "inspector_sound_from_whole_screen" ), settings.mScreenSizedSound );
                changed |= DrawFloatProperty( MKT_LOC( "inspector_min_distance" ), &settings.mAudio.mMinDistance, { 0.1f, 100 }, "%.2f m", false );
                changed |= DrawFloatProperty( MKT_LOC( "inspector_max_distance" ), &settings.mAudio.mMaxDistance, { settings.mAudio.mMinDistance, 1000 }, "%.1f m", false );
            }

            ImGui::EndDisabled();
        }

        if ( changed ) {
            component.SetPlaybackSettings( settings );
        }

        const auto *screen{ entity.HasComponent<scene::VideoScreen>() ? &entity.GetComponent<scene::VideoScreen>() : nullptr };
        DrawVideoMaterial( entity, screen ? &screen->GetMaterial() : nullptr, component.GetMaterialAsset(), [&]( const filesystem::Path &path ) {
            component.SetMaterialAsset( path );
        } );
    }

    auto InspectorPanel::DrawAudioComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        auto &component{ entity.GetComponent<scene::AudioSourceComponent>() };
        ImGui::PushID( static_cast<int>( entity.Get() ) );

        const auto clip{ component.GetClip() };

        eastl::string clipName{ clip ? clip->GetTrackName().data() : MKT_LOC( "inspector_no_audio_clip" ).c_str() };
        ImGui::SetNextItemWidth( -FLT_MIN );
        ImGui::InputText( "##AudioClip", clipName.data(), clipName.size() + 1, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );

        if ( clip && ImGui::IsItemHovered() ) {
            mikoto::imgui::widget::ItemTooltip( "%s", clip->GetFile()->GetPath().GetC_Str() );
        }

        ImGui::Spacing();
        const float clipButtonWidth{ clip ? ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f : ImGui::GetContentRegionAvail().x };

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_choose_clip", "Choose clip..." ).c_str(), ImVec2{ clipButtonWidth, 0 } ) ) {
            std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "inspector_audio_files" ).c_str(), "wav,mp3,flac" } };
            const filesystem::Path path{ filesystem::OpenFileDialog( filters ) };

            if ( !path.IsEmpty() ) {
                // Decode away from the UI thread, then validate the destination:
                // the user may have closed this scene while the file was loading.
                threading::TaskService::Get()->ExecuteWorkerTask(
                    [pEntity = MKT_ADDRESSOF( entity ), path] {
                        const auto audioHandle{ asset::AssetRegistryService::Get()->LoadNow<asset::AudioClip>(
                            asset::AudioLoadDescription{
                                .mFile = filesystem::FileService::Get()->LoadFile( path ) } ).GetResource() };
                        if ( audioHandle.IsEmpty() || !pEntity->HasComponent<AudioSourceComponent>() ) {
                            return;
                        }

                        auto &audioComponent{ pEntity->GetComponent<AudioSourceComponent>() };
                        audioComponent.SetClip( audioHandle );
                    } );
            }
        }

        if ( clip ) {
            ImGui::SameLine();

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_clear_clip", "Clear clip" ).c_str(), ImVec2{ clipButtonWidth, 0 } ) ) {
                component.SetClip( audio::AudioHandle{} );
            }
        }

        auto source{ entity.GetOrEmplace<scene::AudioVoice>().Follow( component ) };
        DrawAudioRoutingField( MKT_LOC( "audio_output" ).c_str(), component.mOutputID );

        if ( !source || !source->IsReady() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_choose_a_wav_mp3_or_flac_clip_to_enable_playback" ).c_str() );
        }

        auto settings{ component.GetSettings() };
        bool changed{};
        {
            if ( ImGui::CollapsingHeader( MKT_LOC( "inspector_playback" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                ImGui::Spacing();

                if ( source && source->IsReady() ) {
                    ImGui::BeginDisabled( source->IsPlaying() );

                    if ( ImGui::Button( source->IsPaused() ? MKT_LOC( "inspector_resume" ).c_str() : MKT_LOC( "inspector_play" ).c_str() ) ) {
                        source->Play();
                    }

                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::BeginDisabled( !source->IsPlaying() );

                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_pause", "Pause" ).c_str() ) ) {
                        source->Pause();
                    }

                    ImGui::EndDisabled();
                    ImGui::SameLine();

                    if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_stop", "Stop" ).c_str() ) ) {
                        source->Stop();
                    }

                    ImGui::SameLine();
                    ImGui::TextDisabled( "%s", source->IsPlaying() ? MKT_LOC( "inspector_playing" ).c_str() : source->IsPaused() ? MKT_LOC( "inspector_paused" ).c_str()
                                                                                                                                 : MKT_LOC( "inspector_stopped" ).c_str() );

                    const float duration{ source->GetAudioDuration() };
                    float cursor{ source->GetCurrentProgress() };
                    ImGui::BeginDisabled( duration <= 0 );

                    if ( ImGui::SliderFloat( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_position_s", "Position (s)" ) ).c_str(), &cursor, 0, glm::max( duration, 0.001f ), "%.2f" ) ) {
                        source->Seek( cursor );
                    }

                    ImGui::EndDisabled();
                    ImGui::TextDisabled( MKT_LOC( "inspector_seconds" ).c_str(), cursor, duration );
                }

                changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_loop", "Loop" ), settings.mLooping );
                changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_mute", "Mute" ), settings.mMuted );
                changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_gain", "Gain" ).c_str(), &settings.mVolume, { 0, audio::AudioSource::GetMaxVolume() }, "%.2fx", false );
                mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_1_0_is_the_original_level_high_gains_can_clip" ).c_str() );
                changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_pitch", "Pitch" ).c_str(), &settings.mPitch, { 0.01f, 4.0f }, "%.2fx", false );
                changed |= DrawFloatProperty( MKT_LOC( "audio_pan" ).c_str(), &settings.mPan, { -1, 1 }, "%.2f", false );
                imgui::widget::ItemTooltip( MKT_LOC( "audio_pan_help" ).c_str() );
            }

            if ( ImGui::CollapsingHeader( MKT_LOC( "audio_settings_3d" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
                ImGui::Spacing();
                changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_3d_headphone_spatialization", "3D headphone spatialization" ), settings.mSpatialized );
                mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_steam_audio_hrtf_places_this_sound_around_the_listener_off" ).c_str() );
                ImGui::BeginDisabled( !settings.mSpatialized );
                int attenuation{ static_cast<int>( settings.mAttenuation ) };

                if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_distance_model", "Distance model" ) ).c_str(), &attenuation, MKT_LOC( "inspector_none_inverse_linear_exponential" ).c_str() ) ) {
                    settings.mAttenuation = static_cast<audio::Attenuation>( attenuation );
                    changed = true;
                }
                // Distance controls describe attenuation, not a hard audible
                // radius: inverse/exponential models need not go silent at max.
                ImGui::BeginDisabled( settings.mAttenuation == audio::Attenuation::eNone || settings.mCurves[0].mEnabled );
                changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_min_distance", "Min distance" ).c_str(), &settings.mMinDistance, { 0.01f, 9999 }, "%.2f", true );
                mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_reference_distance_for_full_volume_playback" ).c_str() );
                changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_rolloff", "Rolloff" ).c_str(), &settings.mRolloff, { 0, 10 }, "%.2f", false );
                ImGui::EndDisabled();
                changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_max_distance", "Max distance" ).c_str(), &settings.mMaxDistance, { settings.mMinDistance + 0.01f, 10000 }, "%.2f", true );
                mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_upper_distance_used_by_attenuation_this_is_not_a_universal" ).c_str() );
                changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_doppler", "Doppler" ).c_str(), &settings.mDoppler, { 0, 5 }, "%.2f", false );
                mikoto::imgui::widget::ItemTooltip( MKT_LOC( "inspector_pitch_shift_from_relative_motion_zero_disables_doppler" ).c_str() );
                ImGui::TextWrapped( "%s", MKT_LOC( "inspector_position_and_velocity_follow_the_entity_s_world_transform_listener" ).c_str() );
                changed |= DrawAudioDistanceCurves( settings );
                ImGui::EndDisabled();
                ImGui::TextDisabled( "%s", MKT_LOC( "inspector_hrtf_steam_audio_best_heard_on_headphones" ).c_str() );
            }
        }

        if ( changed ) {
            component.SetSettings( settings );
        }

        ImGui::PopID();
    }


    // Combo/payload widgets follow Dear ImGui's inspector examples and the camera picker below.
    // https://github.com/ocornut/imgui/blob/master/imgui_demo.cpp
    auto InspectorPanel::DrawTextureRenderComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::TextureRenderComponent>() ) {
            return;
        }

        auto &component{ entity.GetComponent<scene::TextureRenderComponent>() };
        auto *scene{ mState->mActiveScene };
        const auto entityID{ entity.GetComponent<scene::TagComponent>().GetGuid() };
        const auto fieldID{ string::Format( "TextureRender_{}", entityID ) };
        ImGui::PushID( fieldID.c_str() );

        eastl::string cameraName{ MKT_LOC( "texture_render_no_camera" ) };

        if ( const auto *camera{ scene ? scene->FindByID( component.GetCameraEntityID() ) : nullptr }; camera && camera->HasComponent<scene::CameraComponent>() ) {
            cameraName = camera->GetComponent<scene::TagComponent>().GetTag();
        }

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "texture_render_camera" ) ).c_str(), cameraName.c_str() ) ) {
            if ( ImGui::Selectable( MKT_LOC( "texture_render_no_camera" ).c_str(), component.GetCameraEntityID() == 0 ) ) {
                component.SetCameraEntityID( 0 );
            }

            if ( scene ) {
                for ( auto &&entry: scene->GetRegistry().view<scene::TagComponent, scene::CameraComponent>().each() ) {
                    const auto handle{ std::get<0>( entry ) };
                    auto &tag{ std::get<1>( entry ) };
                    auto &camera{ std::get<2>( entry ) };

                    if ( !camera.HasCamera() ) {
                        continue;
                    }

                    ImGui::PushID( as<i32>( handle ) );

                    if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == component.GetCameraEntityID() ) ) {
                        component.SetCameraEntityID( tag.GetGuid() );
                    }

                    ImGui::PopID();
                }
            }

            ImGui::EndCombo();
        }

        if ( scene && ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( u64 ) ) {
                auto *candidate{ scene->FindByID( *static_cast<const u64 *>( payload->Data ) ) };

                if ( candidate && candidate->HasComponent<scene::CameraComponent>() ) {
                    component.SetCameraEntityID( candidate->GetComponent<scene::TagComponent>().GetGuid() );
                }
            }

            ImGui::EndDragDropTarget();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "texture_render_camera_help" ).c_str() );
        ImGui::Spacing();

        i32 resolution{ as<i32>( component.GetResolution() ) };
        constexpr cstr resolutions[]{ "1280 x 720", "1920 x 1080", "2560 x 1440", "3840 x 2160" };

        if ( ImGui::Combo( PropertyLabel( MKT_LOC( "renderer_resolution" ) ).c_str(), &resolution, resolutions, as<i32>( eastl::size( resolutions ) ) ) ) {
            component.SetResolution( as<RenderResolution>( resolution ) );
        }

        i32 rate{ as<i32>( component.GetFrameRate() ) };

        if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "texture_render_rate" ) ).c_str(), &rate, 1, as<i32>( scene::TextureRenderComponent::kMaxFrameRate ), "%d FPS", ImGuiSliderFlags_AlwaysClamp ) ) {
            component.SetFrameRate( as<u32>( rate ) );
        }

        i32 path{ as<i32>( component.GetRenderPath() ) };
        const cstr paths[]{ MKT_LOC( "texture_render_rasterization" ).c_str(), MKT_LOC( "texture_render_path_tracing" ).c_str() };

        if ( ImGui::Combo( PropertyLabel( MKT_LOC( "texture_render_path" ) ).c_str(), &path, paths, as<i32>( eastl::size( paths ) ) ) ) {
            component.SetRenderPath( as<TextureRenderPath>( path ) );
        }

        ImGui::Spacing();

        const auto *capture{ entity.HasComponent<scene::TextureCapture>() ? &entity.GetComponent<scene::TextureCapture>() : nullptr };
        DrawVideoMaterial( entity, capture ? &capture->GetMaterial() : nullptr, component.GetMaterialAsset(), [&]( const filesystem::Path &path ) {
            component.SetMaterialAsset( path );
        } );

        if ( ImGui::CollapsingHeader( MKT_LOC( "texture_render_renderer_configuration" ).c_str() ) ) {
            if ( mTextureRenderScene != scene ) {
                mTextureRenderOptions.clear();
                mTextureRenderScene = scene;
            }

            auto options{ eastl::find_if( mTextureRenderOptions.begin(), mTextureRenderOptions.end(), [entityID]( const TextureRenderOptions &entry ) {
                return entry.mEntity == entityID;
            } ) };

            if ( options == mTextureRenderOptions.end() ) {
                mTextureRenderOptions.push_back( TextureRenderOptions{ .mEntity = entityID } );
                options = mTextureRenderOptions.end() - 1;
            }

            // These remain editor drafts; captures currently use the renderer's defaults.
            auto &settings{ options->mSettings };

            if ( component.GetRenderPath() == TextureRenderPath::eRasterization ) {
                ( void )DrawAntiAliasingCombo( PropertyLabel( MKT_LOC( "renderer_anti_aliasing" ) ).c_str(), renderer::RenderSystem::Get()->GetGpuDevice(), settings );

                i32 quality{ as<i32>( settings.mShadowQuality ) };

                if ( ImGui::Combo( PropertyLabel( MKT_LOC( "renderer_shadow_quality" ) ).c_str(), &quality, MKT_LOC( "renderer_shadow_qualities" ).c_str() ) ) {
                    settings.mShadowQuality = as<ShadowMapQuality>( quality );
                }

                DrawFloatProperty( MKT_LOC( "texture_render_shadow_distance" ).c_str(), &settings.mShadowDistance, { 0.1f, 100000.0f }, "%.1f", true );
                DrawSwitchProperty( MKT_LOC( "renderer_cascaded_shadows" ), settings.mCascadedShadowsEnabled );
                DrawSwitchProperty( MKT_LOC( "renderer_frustum_culling" ), settings.mFrustumCullingEnabled );
            }
            else {
                i32 samples{ as<i32>( settings.mRayTracing.mPathSamplesPerFrame ) };
                i32 bounces{ as<i32>( settings.mRayTracing.mPathMaxBounces ) };

                i32 budget{ as<i32>( settings.mRayTracing.mPathSampleBudget ) };

                if ( ImGui::Combo( PropertyLabel( MKT_LOC( "renderer_sample_budget" ) ).c_str(), &budget, MKT_LOC( "renderer_sample_budgets" ).c_str() ) ) {
                    settings.mRayTracing.mPathSampleBudget = as<PathSampleBudget>( budget );
                }

                ImGui::BeginDisabled( settings.mRayTracing.mPathSampleBudget != PathSampleBudget::eFixed );

                if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "renderer_samples_per_pixel" ) ).c_str(), &samples,
                         1, as<i32>( RayTracingConfiguration::kMaxPathSamplesPerFrame ) ) ) {
                    settings.mRayTracing.mPathSamplesPerFrame = as<u32>( samples );
                }

                ImGui::EndDisabled();

                if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "renderer_maximum_bounces" ) ).c_str(), &bounces, 1, 32 ) ) {
                    settings.mRayTracing.mPathMaxBounces = as<u32>( bounces );
                }
            }

            ImGui::Spacing();
            ImGui::TextWrapped( "%s", MKT_LOC( "texture_render_configuration_pending" ).c_str() );
        }

        ImGui::PopID();
    }

    auto InspectorPanel::DrawCameraComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::CameraComponent>() ) {
            return;
        }

        scene::CameraComponent &cameraComponent{ entity.GetComponent<scene::CameraComponent>() };
        const eastl::array<std::string, 2> kCameraProjectionTypeNames{ MKT_LOC( "inspector_orthographic" ).c_str(), MKT_LOC( "inspector_perspective" ).c_str() };

        if ( !cameraComponent.HasCamera() ) {
            if ( !imgui::widget::ButtonTextIcon( string::Concat( ICON_MD_ADD, MKT_LOC( "inspector_add_camera" ).c_str() ).c_str() ) ) {
                return;
            }
        }

        scene::SceneCamera &sceneCamera{ cameraComponent.GetCamera() };
        const auto cameraCurrentProjectionType{ sceneCamera.GetProjectionType() };
        auto &pilot{ mState->mCameraPilot };
        const auto isPiloted{ pilot.GetCamera() == static_cast<core::u64>( entity.GetComponent<scene::TagComponent>().GetGuid() ) };
        ImGui::BeginDisabled( mState->mRuntimeActive );

        if ( imgui::widget::IconLabelButton( "##PilotCamera", ICON_MDI_VIDEO, MKT_LOC( isPiloted ? "pilot_stop" : "pilot_start" ), isPiloted, { -1.0f, ImGui::GetFrameHeight() } ) ) {
            isPiloted ? pilot.Stop( *mState ) : pilot.Start( *mState, entity );
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "pilot_help" ).c_str() );

        constexpr ImGuiTableFlags tableFlags{ ImGuiTableFlags_SizingStretchSame };
        const core::f32 rightInset{ ImGui::GetStyle().ItemSpacing.x };

        if ( ImGui::BeginTable( "CameraComponentEditTable", 2, tableFlags ) ) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::TextUnformatted( MKT_LOC( "inspector_clear_flags" ).c_str() );

            ImGui::TableSetColumnIndex( 1 );
            scene::CameraClearFlags currentClearFlags{ cameraComponent.GetClearFlags() };
            eastl::array<std::string, core::as<core::usize>( scene::CameraClearFlags::eCount )> choicesAlpha{
                MKT_LOC( "inspector_clear_color" ).c_str(), MKT_LOC( "inspector_blurred_skybox" ).c_str(), MKT_LOC( "inspector_skybox_option" ).c_str()
            };

            const core::f32 swatchSize{ ImGui::GetFrameHeight() };
            const core::f32 swatchSpace{ swatchSize + ImGui::GetStyle().ItemSpacing.x };
            const bool inlineSwatch{ currentClearFlags == scene::CameraClearFlags::eClearColor &&
                                     ImGui::GetContentRegionAvail().x >= rightInset + swatchSpace + swatchSize };
            ImGui::SetNextItemWidth( -( rightInset + ( inlineSwatch ? swatchSpace : 0.0f ) ) );
            scene::CameraClearFlags newClearFlags{ imgui::widget::Combo( choicesAlpha, currentClearFlags ) };

            if ( newClearFlags != currentClearFlags ) {
                cameraComponent.SetClearFlags( newClearFlags );
            }

            if ( newClearFlags == scene::CameraClearFlags::eClearColor ) {
                if ( inlineSwatch ) {
                    ImGui::SameLine();
                }

                core::float4 colorFloat4{ cameraComponent.GetClearColor() };
                constexpr ImGuiColorEditFlags colorEditFlags{ ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoInputs };

                if ( ImGui::ColorEdit4( "##CameraClearColor", glm::value_ptr( colorFloat4 ), colorEditFlags ) ) {
                    cameraComponent.SetClearColor( colorFloat4 );
                }
            }

            if ( newClearFlags == scene::CameraClearFlags::eBlurredSkybox ) {
                ImGui::Spacing();
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::TextUnformatted( MKT_LOC( "inspector_blur" ).c_str() );

                ImGui::TableSetColumnIndex( 1 );
                core::f32 blur{ cameraComponent.GetSkyboxBlur() };

                ImGui::SetNextItemWidth( -rightInset );
                if ( DrawFloatProperty( "##CameraSkyboxBlurrSlider", MKT_ADDRESSOF( blur ), { 0.0, 1.0f }, "%.3f", false ) ) {
                    cameraComponent.SetSkyboxBlur( blur );
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }
            }

            ImGui::Spacing();

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::TextUnformatted( MKT_LOC( "inspector_projection_type" ).c_str() );

            if ( ImGui::IsItemHovered() ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            }

            ImGui::TableSetColumnIndex( 1 );
            const auto &currentProjectionTypeStr{ kCameraProjectionTypeNames[core::as<core::u32>( cameraCurrentProjectionType )] };

            ImGui::SetNextItemWidth( -rightInset );
            if ( ImGui::BeginCombo( "##Projection", currentProjectionTypeStr.c_str() ) ) {
                core::u32 projectionIndex{};

                for ( const auto &projectionType: kCameraProjectionTypeNames ) {
                    // Tells whether we want to highlight this projection in the ImGui combo.
                    // This will be the case if this projection type is the current one for this camera.
                    bool isSelected{ projectionType == kCameraProjectionTypeNames[core::as<core::u32>( cameraCurrentProjectionType )] };

                    // Create a selectable combo item for each perspective
                    if ( ImGui::Selectable( projectionType.c_str(), isSelected ) ) {
                        sceneCamera.SetProjectionType( core::as<scene::ProjectionType>( projectionIndex ) );
                    }

                    if ( ImGui::IsItemHovered() ) {
                        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                    }

                    if ( isSelected ) {
                        ImGui::SetItemDefaultFocus();
                    }

                    ++projectionIndex;
                }

                ImGui::EndCombo();
            }

            if ( ImGui::IsItemHovered() ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            }

            ImGui::EndTable();
        }

        bool mainCamera{ cameraComponent.IsMainCamera() };

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_main_camera", "Main camera" ), mainCamera ) ) {
            cameraComponent.SetMainCamera( mainCamera );
        }

        if ( mainCamera ) {
            auto priority{ cameraComponent.GetPriority() };
            auto blendTime{ cameraComponent.GetBlendTime() };

            if ( ImGui::InputInt( PropertyLabel( MKT_LOC( "inspector_camera_priority" ) ).c_str(), &priority ) ) {
                cameraComponent.SetPriority( priority );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_camera_priority_help" ).c_str() );

            if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_camera_blend_time", "CameraBlendTime" ), &blendTime, { 0.0f, kMaxCameraBlendTime }, "%.2f s", true ) ) {
                cameraComponent.SetBlendTime( blendTime );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_camera_blend_time_help" ).c_str() );
        }

        if ( ImGui::BeginTable( "##CameraProjectionControls", 2, tableFlags ) ) {
            if ( sceneCamera.IsOrthographic() ) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::TextUnformatted( MKT_LOC( "inspector_view_height" ).c_str() );

                ImGui::TableSetColumnIndex( 1 );
                core::f32 height{ sceneCamera.GetOrthographicHeight() };

                ImGui::SetNextItemWidth( -rightInset );
                if ( DrawFloatProperty( "##OrthographicHeight", &height, { 0.01f, 100000.0f }, "%.3f", false ) ) {
                    sceneCamera.SetOrthographicHeight( height );
                }
            }
            else if ( sceneCamera.GetProjectionType() == scene::ProjectionType::ePerspective ) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::TextUnformatted( MKT_LOC( "inspector_field_of_view" ).c_str() );

                ImGui::TableSetColumnIndex( 1 );
                float fov{ sceneCamera.GetFOV() };

                ImGui::SetNextItemWidth( -rightInset );
                if ( DrawFloatProperty( "##Perspective FOV", std::addressof( fov ), { 45.0f, 90.0f }, "%.3f", false ) ) {
                    sceneCamera.SetFieldOfView( fov );
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::TextUnformatted( MKT_LOC( "inspector_near_plane" ).c_str() );

                ImGui::TableSetColumnIndex( 1 );
                float nearPlane{ sceneCamera.GetNearPlane() };

                ImGui::SetNextItemWidth( -rightInset );
                if ( DrawFloatProperty( "##Perspective Near", std::addressof( nearPlane ), { 0.001f, 1.0 }, "%.3f", false ) ) {
                    sceneCamera.SetNearPlane( nearPlane );
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }

                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );
                ImGui::TextUnformatted( MKT_LOC( "inspector_far_plane" ).c_str() );

                ImGui::TableSetColumnIndex( 1 );
                float farPlane{ ( sceneCamera.GetFarPlane() ) };

                ImGui::SetNextItemWidth( -rightInset );
                if ( DrawFloatProperty( "##Perspective Far", &farPlane, { 100.0f, 10000.0f }, "%.3f", false ) ) {
                    sceneCamera.SetFarPlane( farPlane );
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }
            }

            ImGui::EndTable();
        }

        DrawCameraDepthOfFieldOptions( *mState, entity.GetComponent<scene::TagComponent>().GetGuid(), sceneCamera );
        DrawCameraVignetteOptions( sceneCamera );
        DrawCameraExposure( cameraComponent.GetCamera(), mState->mActiveScene,
            mState->mEditorRenderer ? GetDiagnostics( *mState->mEditorRenderer ).GetMeteredEv() : eastl::nullopt );
    }

    auto InspectorPanel::DrawSkyLightComponentTab( scene::Actor &entity ) -> void {
        auto &sky{ entity.GetComponent<scene::SkyLightComponent>() };
        bool enabled{ sky.IsEnabled() };
        if ( DrawSwitchProperty( "Enabled", enabled ) ) {
            sky.SetEnabled( enabled );
        }

        int source{ core::as<int>( sky.GetSource() ) };
        const char *sources[]{ "Procedural atmosphere", "Environment map (HDRI)" };
        ImGui::TextUnformatted( "Source" );
        ImGui::SameLine();
        ImGui::SetNextItemWidth( -1.0f );
        if ( ImGui::Combo( "##SkyLightSource", &source, sources, IM_ARRAYSIZE( sources ) ) ) {
            sky.SetSource( core::as<scene::SkyLightSource>( source ) );
        }

        auto intensity{ sky.GetIntensity() };
        if ( DrawFloatProperty( "Intensity", &intensity, { 0.0f, 10.0f }, "%.3f", true ) ) {
            sky.SetIntensity( intensity );
        }

        imgui::widget::TooltipText( MKT_LOC( "inspector_sky_intensity_help" ) );

        if ( sky.GetSource() == scene::SkyLightSource::eEnvironmentMap ) {
            auto environment{ sky.GetEnvironmentMaterial() };
            if ( !environment ) {
                environment = asset::AssetRegistryService::Get()->CreateMaterial( material::SkyboxMaterialDescription{} );
                sky.SetEnvironmentMaterial( environment );
            }

            auto *map{ core::checked_cast<material::SkyboxMaterial *>( environment.GetPtr() ) };
            auto texture{ map->GetEquirectangular() };
            if ( !texture ) {
                texture = asset::AssetRegistryService::Get()->GetDummyTexture();
            }
            ImGui::TextUnformatted( "HDRI" );
            ImGui::SameLine();
            if ( imgui::widget::PushImageButton( "##SkyLightMap", imgui::ImGuiService::Get()->GetTextureID( texture ), ImVec2{ 64, 64 } ) ) {
                LoadMaterialTexture( *map );
            }
            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                    map->SetEquirectangular( asset::AssetRegistryService::Get()->LoadNow<asset::Texture>(
                        filesystem::Path{ static_cast<cstr>( payload->Data ) }, renderer::rhi::TextureDimension::eTexture2D ) );
                }
                ImGui::EndDragDropTarget();
            }
        }

        bool occlusion{ sky.IsOcclusionEnabled() };
        if ( DrawSwitchProperty( "Sky occlusion", occlusion ) ) {
            sky.SetOcclusionEnabled( occlusion );
        }
        auto distance{ sky.GetOcclusionDistance() };
        if ( DrawFloatProperty( "Occlusion distance", &distance, { .1f, 1000.0f }, "%.1f m", true ) ) {
            sky.SetOcclusionDistance( distance );
        }
        core::i32 samples{ core::as<core::i32>( sky.GetOcclusionSamplesPerFrame() ) };
        if ( imgui::widget::CircleInt( "Samples per frame", &samples, 1, 64 ) ) {
            sky.SetOcclusionSamplesPerFrame( core::as<core::u32>( samples ) );
        }
        ImGui::TextWrapped( "Choose SSAO or ray-traced AO in Renderer. Distance and samples apply to ray-traced sky occlusion; moving scenes need more samples because their history resets. The lowest active skylight entity ID selects the global source." );
    }

    auto InspectorPanel::DrawSkyboxComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::SkyboxMaterialComponent>() ) {
            return;
        }

        scene::SkyboxMaterialComponent &sbComponent{ entity.GetComponent<scene::SkyboxMaterialComponent>() };
        material::SkyboxMaterial *material{ core::checked_cast<material::SkyboxMaterial *>( sbComponent.GetMaterial().GetPtr() ) };

        if ( !material ) {
            return;
        }

        ImGui::TextUnformatted( MKT_LOC( "inspector_material_name" ).c_str() );
        ImGui::SameLine();

        if ( imgui::widget::InputText( material->GetName(), true ) ) {
            // Nothing
        }

        // Select type of skybox texture (equirectangular or cube faces)
        ImGui::Spacing();
        ImGui::TextUnformatted( MKT_LOC( "inspector_skybox_type" ).c_str() );
        material::SkyboxType currentSkyboxType{ material->GetType() };
        eastl::array<std::string, core::as<core::usize>( material::SkyboxType::eCount )> choicesAlpha{
            MKT_LOC( "inspector_cube_faces" ).c_str(), MKT_LOC( "inspector_hdr_texture" ).c_str()
        };

        ImGui::SameLine();
        material::SkyboxType newSkyboxType{ imgui::widget::Combo( choicesAlpha, currentSkyboxType ) };

        if ( newSkyboxType != currentSkyboxType ) {
            material->SetType( newSkyboxType );
        }

        ImGui::Spacing();
        ImGui::SeparatorText( MKT_LOC( "inspector_texture_s" ).c_str() );

        constexpr auto columnCount{ 2 };
        constexpr ImGuiTableFlags specularTableFlags{ ImGuiTableFlags_None | ImGuiTableFlags_BordersInner };

        ImGui::Spacing();

        const auto drawTextureButton{ []( eastl::string_view id, ImTextureID texture ) -> bool {
            imgui::ImGuiScopedStyleVar rounding{ ImGuiStyleVar_FrameRounding, 3.0f };
            imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 1.0f };
            imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, ImVec2{ 2.0f, 2.0f } };
            ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f } );
            const bool clicked{ imgui::widget::PushImageButton( id, texture, ImVec2{ 64.0f, 64.0f } ) };
            ImGui::PopStyleColor();
            return clicked;
        } };

        if ( material->IsType( material::SkyboxType::eCubeFaces ) ) {
            if ( ImGui::BeginTable( "##SetupSkyboxComponentTable_CubeFaces", columnCount, specularTableFlags ) ) {
                const eastl::array<eastl::pair<material::SkyboxFace, eastl::string_view>, 6> kCubeFaces{ { { material::SkyboxFace::eTop, MKT_LOC( "inspector_top_y" ).c_str() },
                    { material::SkyboxFace::eBottom, MKT_LOC( "inspector_bottom_y" ).c_str() },
                    { material::SkyboxFace::eBack, MKT_LOC( "inspector_back_z" ).c_str() },
                    { material::SkyboxFace::eFront, MKT_LOC( "inspector_front_z" ).c_str() },
                    { material::SkyboxFace::eLeft, MKT_LOC( "inspector_left_x" ).c_str() },
                    { material::SkyboxFace::eRight, MKT_LOC( "inspector_right_x" ).c_str() } } };

                for ( core::usize i{}; i < kCubeFaces.size(); ++i ) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex( 0 );

                    renderer::rhi::TextureHandle face{ material ? material->GetFace( kCubeFaces[i].first ) : renderer::rhi::TextureHandle::CreateEmpty() };

                    ImGui::TextUnformatted( fmt::format( "{}", ICON_MD_TEXTURE ).c_str() );
                    ImGui::SameLine();
                    ImGui::TextUnformatted( string::Format( fmt::runtime( MKT_LOC( "inspector_face" ).c_str() ), kCubeFaces[i].second ).c_str() );

                    if ( face.IsEmpty() ) {
                        face = asset::AssetRegistryService::Get()->GetDummyTexture();
                    }

                    if ( drawTextureButton( string::Format( "##SetupSkyboxComponentTab:{}", kCubeFaces[i].second ), imgui::ImGuiService::Get()->GetTextureID( face ) ) ) {
                        if ( material ) {
                            LoadMaterialTexture( *material, kCubeFaces[i].first );
                        }
                    }

                    if ( ImGui::BeginDragDropTarget() ) {
                        if ( const ImGuiPayload *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                            auto cubeMap{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( filesystem::Path{ static_cast<cstr>( payload->Data ) }, renderer::rhi::TextureDimension::eTexture2D ) };
                            material->SetFace( kCubeFaces[i].first, cubeMap );

                            engine::RuntimeConsole::Get()->Debug( "You dropped texture from CONTENT_BROWSER_TEXT_IMAGE" );
                        }

                        ImGui::EndDragDropTarget();
                    }

                    if ( ImGui::IsItemHovered() ) {
                        ShowTextureHoverTooltip( material->GetFace( kCubeFaces[i].first ) );
                        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                    }

                    ImGui::TableSetColumnIndex( 1 );

                    imgui::ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.5f };

                    if ( ImGui::Button( string::Format( fmt::runtime( MKT_LOC( "inspector_remove" ).c_str() ), kCubeFaces[i].second ).c_str() ) ) {
                    }

                    if ( ImGui::IsItemHovered() ) {
                        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                    }
                }

                ImGui::EndTable();
            }
        }
        else if ( material->IsType( material::SkyboxType::eEquirectangular ) ) {
            if ( ImGui::BeginTable( "##SetupSkyboxComponentTable_FlatImage", columnCount, specularTableFlags ) ) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex( 0 );

                renderer::rhi::TextureHandle face{ material ? material->GetEquirectangular() : renderer::rhi::TextureHandle::CreateEmpty() };

                ImGui::TextUnformatted( string::Format( "{}", ICON_MD_TEXTURE ).c_str() );
                ImGui::SameLine();
                ImGui::TextUnformatted( MKT_LOC( "inspector_equirectangular" ).c_str() );

                if ( face.IsEmpty() ) {
                    face = asset::AssetRegistryService::Get()->GetDummyTexture();
                }

                if ( drawTextureButton( "##SetupSkyboxComponentTable_FlatImage01", imgui::ImGuiService::Get()->GetTextureID( face ) ) ) {
                    if ( material ) {
                        LoadMaterialTexture( *material );
                    }
                }

                if ( ImGui::BeginDragDropTarget() ) {
                    if ( const ImGuiPayload *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) } ) {
                        auto cubeMap{ asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( filesystem::Path{ static_cast<cstr>( payload->Data ) }, renderer::rhi::TextureDimension::eTexture2D ) };
                        material->SetEquirectangular( cubeMap );

                        engine::RuntimeConsole::Get()->Debug( "You dropped texture from CONTENT_BROWSER_TEXT_IMAGE" );
                    }

                    ImGui::EndDragDropTarget();
                }

                if ( ImGui::IsItemHovered() ) {
                    ShowTextureHoverTooltip( material->GetEquirectangular() );
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }

                ImGui::TableSetColumnIndex( 1 );

                imgui::ImGuiScopedStyleVar borderSize{ ImGuiStyleVar_FrameBorderSize, 1.5f };

                if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_remove_image", "Remove Image" ).c_str() ) ) {
                }

                if ( ImGui::IsItemHovered() ) {
                    ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
                }

                ImGui::EndTable();
            }
        }

        ImGui::SeparatorText( MKT_LOC( "inspector_settings" ).c_str() );
        ImGui::Spacing();

        ( void )DrawSkyIlluminance( *material );
    }

    template<typename Component>
    auto InspectorPanel::DrawVolumeComponentTab( scene::Actor &entity ) -> void {
        auto &volume{ entity.GetComponent<Component>() };
        constexpr bool cloud{ std::is_same_v<Component, scene::CloudComponent> };

        if constexpr ( !cloud ) {
            mState->mHasUnsavedChanges |= FogInspector::DrawPresets( volume );
        }

        i32 shape{ core::as<i32>( volume.GetShape() ) };

        if ( ImGui::Combo( PropertyLabel( MKT_LOC( "volume_shape" ) ).c_str(), &shape,
                 MKT_LOC( cloud ? "volume_cloud_shapes" : "volume_fog_shapes" ).c_str() ) ) {
            volume.SetShape( core::as<decltype( volume.GetShape() )>( shape ) );
        }

        if constexpr ( cloud ) {
            if ( volume.GetShape() == scene::CloudShape::eSkyLayer ) {
                f32 bottomAltitude{ volume.GetBottomAltitude() };
                f32 layerThickness{ volume.GetLayerThickness() };

                // Cloud altitude is measured in metres. Use a sky-scale track
                // instead of the unbounded property's -100..100 fallback, which
                // snapped kilometre-scale heights down when grabbing the slider.
                // Exact numeric input remains unrestricted by this track range.
                if ( DrawFloatProperty( MKT_LOC( "volume_bottom_altitude" ).c_str(), &bottomAltitude, { 0.0f, 20000.0f }, "%.3f", false ) ) {
                    volume.SetBottomAltitude( bottomAltitude );
                }

                if ( DrawFloatProperty( MKT_LOC( "volume_layer_thickness" ).c_str(), &layerThickness, { .001f, 10000000 }, "%.1f", true ) ) {
                    volume.SetLayerThickness( layerThickness );
                }
            }

            float2 windDirection{ volume.GetWindDirection() };
            f32 windSpeed{ volume.GetWindSpeed() };

            if ( DrawFloatVectorProperty( MKT_LOC( "volume_wind_direction" ).c_str(), &windDirection.x, 2, { 0, 0 }, "%.3f", false ) ) {
                volume.SetWindDirection( windDirection );
            }

            if ( DrawFloatProperty( MKT_LOC( "volume_wind_speed" ).c_str(), &windSpeed, { 0, 0 }, "%.3f", false ) ) {
                volume.SetWindSpeed( windSpeed );
            }
            ImGui::TextDisabled( "%s", MKT_LOC( "volume_wind_help" ).c_str() );
        }

        if ( shape == 0 ) {
            f32 horizonRadius{ volume.GetHorizonRadius() };

            if ( DrawFloatProperty( MKT_LOC( "volume_horizon_radius" ).c_str(), &horizonRadius, { .001f, 10000000 }, "%.1f", true ) ) {
                volume.SetHorizonRadius( horizonRadius );
            }
        }
        else {
            float3 dimensions{ volume.GetDimensions() };

            if ( DrawFloatVectorProperty( MKT_LOC( "volume_dimensions" ).c_str(), &dimensions.x, 3, { .001f, 10000000 }, "%.2f", true ) ) {
                volume.SetDimensions( dimensions );
            }
        }

        if constexpr ( !cloud ) {
            mState->mHasUnsavedChanges |= FogInspector::DrawVisibility( volume );
        }

        f32 densityMultiplier{ volume.GetDensityMultiplier() };

        if ( DrawFloatProperty( MKT_LOC( "volume_density_multiplier" ).c_str(), &densityMultiplier, { 0, 10000 }, "%.3f", true ) ) {
            volume.SetDensityMultiplier( densityMultiplier );
        }

        bool castShadows{ volume.IsShadowCaster() };
        bool receiveShadows{ volume.IsShadowReceiver() };

        if ( DrawSwitchProperty( MKT_LOC( "volume_cast_shadows" ), castShadows ) ) {
            volume.SetCastShadows( castShadows );
        }

        if ( DrawSwitchProperty( MKT_LOC( "volume_receive_shadows" ), receiveShadows ) ) {
            volume.SetReceiveShadows( receiveShadows );
        }

        if constexpr ( cloud ) {
            // Clouds along a path: points relative to the entity, in metres.
            if ( ImGui::CollapsingHeader( MKT_LOC( "cloud_path" ).c_str() ) ) {
                auto points{ volume.GetPath() };
                f32 width{ volume.GetPathWidth() };
                bool pathChanged{};
                eastl::optional<usize> removed{};

                for ( usize index{}; index < points.size(); ++index ) {
                    ImGui::PushID( core::as<core::i32>( index ) );
                    pathChanged |= DrawFloatVectorProperty( string::Format( "{} {}", MKT_LOC( "cloud_path_point" ), index + 1 ).c_str(), &points[index].x, 3, { 0, 0 }, "%.1f m", false );
                    ImGui::SameLine();

                    if ( imgui::widget::IconButton( "RemovePoint", ICON_MD_DELETE, { ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                        removed = index;
                    }

                    ImGui::PopID();
                }

                if ( removed ) {
                    points.erase( points.begin() + *removed );
                    pathChanged = true;
                }

                // A new point continues the path one width further, or starts at the entity.
                if ( points.size() < renderer::kMaxCloudPathPoints && ImGui::Button( MKT_LOC( "cloud_path_add" ).c_str() ) ) {
                    points.push_back( points.empty() ? float3{ 0 } : points.back() + float3{ width, 0, 0 } );
                    pathChanged = true;
                }

                if ( DrawFloatProperty( MKT_LOC( "cloud_path_width" ).c_str(), &width, { 0, 100000 }, "%.0f m", true ) ) {
                    volume.SetPathWidth( width );
                }

                if ( pathChanged ) {
                    volume.SetPath( points );
                }

                ImGui::TextDisabled( "%s", MKT_LOC( "cloud_path_help" ).c_str() );
            }

            if ( ImGui::CollapsingHeader( "Internal lightning" ) ) {
                auto settings{ volume.GetLightning() };
                bool changed{ DrawSwitchProperty( "Lightning enabled", settings.mEnabled ) };
                changed |= DrawSwitchProperty( "Automatic flashes", settings.mAutomatic );
                changed |= DrawSwitchProperty( "Branching bolts", settings.mBoltsEnabled );
                changed |= DrawFloatProperty( "Bolt length", &settings.mBoltLength, { 1, 10000 }, "%.1f m", true );
                changed |= DrawFloatProperty( "Bolt width", &settings.mBoltWidth, { .01f, 20 }, "%.2f m", true );
                int branches{ static_cast<int>( settings.mBoltBranches ) };
                if ( ImGui::SliderInt( PropertyLabel( "Bolt branches" ).c_str(), &branches, 0, 8 ) ) {
                    settings.mBoltBranches = static_cast<core::u32>( branches );
                    changed = true;
                }
                changed |= DrawFloatVectorProperty( "Flash position", &settings.mPosition.x, 3, { -.5f, .5f }, "%.3f", true );
                changed |= ImGui::ColorEdit3( PropertyLabel( "Flash color" ).c_str(), &settings.mColor.x );
                changed |= DrawFloatProperty( "Flash brightness", &settings.mIntensity, { 0, 10000 }, "%.1f", true );
                changed |= DrawFloatProperty( "Flash radius", &settings.mRadius, { 1, 100000 }, "%.1f m", true );
                changed |= DrawFloatProperty( "Flash interval", &settings.mInterval, { .1f, 300 }, "%.2f s", true );
                changed |= DrawFloatProperty( "Flash duration", &settings.mDuration, { .05f, 2 }, "%.2f s", true );
                changed |= ImGui::InputScalar( PropertyLabel( "Lightning seed" ).c_str(), ImGuiDataType_U32, &settings.mSeed );
                if ( changed ) {
                    volume.SetLightning( settings );
                }
                const bool running{ mState->mActiveScene &&
                                    ( mState->mActiveScene->IsPlaying() || mState->mActiveScene->IsSimulating() ) };
                ImGui::BeginDisabled( !running );
                if ( ImGui::Button( "Trigger flash" ) ) {
                    settings.mEnabled = true;
                    volume.SetLightning( settings );
                    volume.TriggerLightning( mState->mActiveScene->GetTime().mSimulationTime );
                }
                ImGui::EndDisabled();
                if ( !running ) {
                    ImGui::TextDisabled( "Play or Simulate to preview flashes." );
                }
            }
        }

        ImGui::SeparatorText( MKT_LOC( "volume_material" ).c_str() );
        auto volumeMaterial{ volume.GetMaterial() };

        const auto assign{ [&]( const filesystem::Path &path ) {
            try {
                auto loaded{ material::LoadMaterial( filesystem::FileHandle::New( path ) ) };
                if ( !dynamic_cast<material::VolumeMaterial *>( loaded.GetPtr() ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Cloud and fog components require a volume material." );
                }
                volumeMaterial = loaded.As<material::VolumeMaterial>();
                volume.SetMaterial( volumeMaterial );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "{}", error.what() );
            }
        } };
        if ( ImGui::Button( volumeMaterial ? volumeMaterial->GetName().c_str() : MKT_LOC( "volume_none" ).c_str(), ImVec2{ -1, 0 } ) && volumeMaterial ) {
            mState->mOpen.mMaterial.Request( core::Ref<asset::Material>::New( volumeMaterial ) );
        }
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "volume_material_help" ).c_str() );
        if ( ImGui::BeginDragDropTarget() ) {
            if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_MATERIAL" ) } ) {
                if ( payload->DataSize > 0 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == '\0' ) {
                    assign( filesystem::Path{ static_cast<const char *>( payload->Data ) } );
                }
            }
            ImGui::EndDragDropTarget();
        }
        if ( ImGui::Button( MKT_LOC( "volume_choose_material" ).c_str() ) ) {
            const auto path{ filesystem::OpenFileDialog( { { "Mikoto Material", "mktmtl" } } ) };
            if ( !path.IsEmpty() ) {
                assign( path );
            }
        }
        ImGui::SameLine();
        if ( ImGui::Button( MKT_LOC( "volume_make_unique" ).c_str() ) && volumeMaterial ) {
            volumeMaterial = material::VolumeMaterialHandle::New( *volumeMaterial );
            volume.SetMaterial( volumeMaterial );
        }
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "volume_unique_help" ).c_str() );
        if ( volumeMaterial ) {
            DrawVolumeMaterial( *volumeMaterial );
        }
    }

    auto InspectorPanel::DrawPostProcessVolumeComponentTab( scene::Actor &entity ) -> void {
        auto &component{ entity.GetComponent<scene::PostProcessVolumeComponent>() };
        auto settings{ component.GetSettings() };
        bool changed{};
        if ( ImGui::BeginTable( "##PostProcessVolumeProperties", 2, ImGuiTableFlags_SizingStretchSame ) ) {
            const auto row{ []( core::cstr label ) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextWrapped( "%s", label );
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth( -1.0f );
            } };
            row( MKT_LOC( "fx_enabled" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##Enabled", settings.mEnabled );
            row( MKT_LOC( "fx_unbound" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##Unbound", settings.mUnbound );
            row( MKT_LOC( "fx_priority" ).c_str() );
            changed |= ImGui::InputInt( "##Priority", &settings.mPriority );
            ImGui::BeginDisabled( settings.mUnbound );
            row( MKT_LOC( "fx_half_extent" ).c_str() );
            changed |= DrawFloatVectorProperty( "##HalfExtent", &settings.mHalfExtent.x, 3, { .001f, 100000.0f }, "%.3f", false );
            row( MKT_LOC( "fx_blend_distance" ).c_str() );
            changed |= DrawFloatProperty( "##BlendDistance", &settings.mBlendDistance, { 0.0f, 10000.0f }, "%.3f", false );
            ImGui::EndDisabled();
            row( MKT_LOC( "fx_blend_weight" ).c_str() );
            changed |= DrawFloatProperty( "##BlendWeight", &settings.mBlendWeight, { 0.0f, 1.0f }, "%.3f", false );
            row( MKT_LOC( "sky_visibility" ).c_str() );
            changed |= DrawFloatProperty( "##SkyVisibility", &settings.mSkyVisibility, { 0.0f, 1.0f }, "%.2f", true );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "sky_visibility_help" ).c_str() );
            row( MKT_LOC( "fx_volume_material" ).c_str() );
            const auto *selected{ mState->mActiveScene->FindByID( component.GetSceneMaterialEntityID() ) };
            const auto preview{ selected ? selected->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( "fx_owned_material" ) };
            if ( ImGui::BeginCombo( "##MaterialSource", preview.c_str() ) ) {
                if ( ImGui::Selectable( MKT_LOC( "fx_owned_material" ).c_str(), component.GetSceneMaterialEntityID() == 0 ) ) {
                    component.SetSceneMaterialEntityID( 0 );
                }
                for ( const auto [handle, tag, material]: mState->mActiveScene->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
                    ImGui::PushID( core::as<int>( handle ) );
                    if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == component.GetSceneMaterialEntityID() ) ) {
                        component.SetSceneMaterialEntityID( tag.GetGuid() );
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            row( MKT_LOC( "fx_override_exposure" ).c_str() );
            changed |= imgui::widget::ToggleSwitch( "##OverrideExposure", settings.mOverrideExposure );
            ImGui::EndTable();
        }
        if ( settings.mOverrideExposure && ImGui::CollapsingHeader( MKT_LOC( "inspector_exposure" ).c_str() ) ) {
            changed |= DrawExposureSettings( settings.mExposure, mState->mActiveScene, {}, false );
        }
        if ( changed ) {
            component.SetSettings( settings );
        }
        ImGui::TextWrapped( "%s", MKT_LOC( "fx_volume_source_help" ).c_str() );
        auto handle{ component.GetMaterial() };
        if ( component.GetSceneMaterialEntityID() != 0 ) {
            const auto *owner{ mState->mActiveScene->FindByID( component.GetSceneMaterialEntityID() ) };
            handle = owner && owner->HasComponent<scene::PostProcessMaterialComponent>()
                ? owner->GetComponent<scene::PostProcessMaterialComponent>().GetMaterial() : material::MaterialHandle{};
        }
        if ( auto *material{ dynamic_cast<material::PostProcessMaterial *>( handle.GetPtr() ) } ) {
            ( void )DrawPostProcessKind( *material, *mState );
            DrawPostProcessAdjustments( *material );
            DrawPostProcessBloom( *material );
            DrawPostProcessChromaticAberration( *material );
            if ( ImGui::Button( MKT_LOC( "fx_edit_material" ).c_str(), { -1.0f, ImGui::GetFrameHeight() } ) ) {
                mState->mOpen.mMaterial.Request( core::Ref<asset::Material>::New( handle ) );
            }
        }
    }

    auto InspectorPanel::DrawPostProcessComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        scene::PostProcessMaterialComponent &postProcessComponent{ entity.GetComponent<scene::PostProcessMaterialComponent>() };
        material::PostProcessMaterial *material{ core::checked_cast<material::PostProcessMaterial *>( postProcessComponent.GetMaterial().GetPtr() ) };

        if ( !material ) {
            return;
        }

        ( void )DrawPostProcessKind( *material, *mState );

        DrawPostProcessBloom( *material );
        DrawPostProcessChromaticAberration( *material );

        DrawPostProcessAdjustments( *material );

        if ( auto *scene{ mState->mActiveScene } ) {
            const auto accepts{ []( const scene::Actor *candidate ) {
                return candidate && candidate->HasComponent<scene::CameraComponent>() && candidate->GetComponent<scene::CameraComponent>().HasCamera();
            } };
            auto *cameraEntity{ scene->FindByID( postProcessComponent.GetCameraEntityID() ) };
            const eastl::string preview{ accepts( cameraEntity ) ? cameraEntity->GetComponent<scene::TagComponent>().GetTag()
                                                                 : MKT_LOC( "post_process_film_grain_no_camera" ) };

            // Keep entity references on the component, so reusable material assets remain scene-independent.
            if ( ImGui::BeginCombo( PropertyLabel( imgui::widget::LocalizedLabel( "post_process_film_grain_camera", "Camera" ) ).c_str(), preview.c_str() ) ) {
                if ( ImGui::Selectable( MKT_LOC( "post_process_film_grain_no_camera" ).c_str(), !accepts( cameraEntity ) ) ) {
                    postProcessComponent.SetCameraEntityID( 0 );
                }

                for ( auto &&entry: scene->GetRegistry().view<scene::TagComponent, scene::CameraComponent>().each() ) {
                    const auto handle{ std::get<0>( entry ) };
                    auto &tag{ std::get<1>( entry ) };
                    auto &camera{ std::get<2>( entry ) };

                    if ( !camera.HasCamera() ) {
                        continue;
                    }

                    ImGui::PushID( core::as<int>( handle ) );

                    if ( ImGui::Selectable( tag.GetTag().c_str(), tag.GetGuid() == postProcessComponent.GetCameraEntityID() ) ) {
                        postProcessComponent.SetCameraEntityID( tag.GetGuid() );
                    }

                    ImGui::PopID();
                }

                ImGui::EndCombo();
            }

            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_ENTITY" ) }; payload && payload->DataSize == sizeof( core::u64 ) ) {
                    auto *candidate{ scene->FindByID( *static_cast<const core::u64 *>( payload->Data ) ) };

                    if ( accepts( candidate ) ) {
                        postProcessComponent.SetCameraEntityID( candidate->GetComponent<scene::TagComponent>().GetGuid() );
                    }
                }

                ImGui::EndDragDropTarget();
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "post_process_film_grain_camera_help" ).c_str() );
            cameraEntity = scene->FindByID( postProcessComponent.GetCameraEntityID() );

            if ( accepts( cameraEntity ) ) {
                auto &camera{ cameraEntity->GetComponent<scene::CameraComponent>().GetCamera() };
                auto grain{ camera.GetFilmGrainSettings() };

                ImGui::PushID( "CameraGrainPreset" );
                if ( DrawFilmGrainSettings( grain ) ) {
                    camera.SetFilmGrainSettings( grain );
                }
                ImGui::PopID();
            }
        }

        ImGui::Spacing();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "material_open_in_graph_editor", "Open in graph editor" ).c_str(), ImVec2{ -1.0f, 0.0f } ) ) {
            mState->mOpen.mMaterial.Request( core::Ref<asset::Material>::New( postProcessComponent.GetMaterial() ) );
        }
    }

    auto InspectorPanel::DrawMeshColliderComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::MeshColliderComponent>() ) {
            return;
        }

        auto &collider{ entity.GetComponent<scene::MeshColliderComponent>() };
        core::float3 offset{ collider.GetOffset() };
        bool isTrigger{ collider.IsTrigger() };
        bool changed{};

        if ( !entity.HasComponent<scene::RigidBodyComponent>() ) {
            ImGui::TextDisabled( MKT_LOC( "inspector_static_collider_no_rigid_body" ).c_str() );
        }

        if ( mState->mActiveScene ) {
            const char *error = GetPhysicsError( mState->mActiveScene, entity );

            if ( *error ) {
                ImGui::TextWrapped( MKT_LOC( "inspector_collider_disabled" ).c_str(), error );
            }
        }

        bool convex = collider.IsConvex();
        changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_convex", "Convex" ), convex );
        collider.SetConvex( convex );
        ImGui::TextWrapped( MKT_LOC( "inspector_convex_uses_the_mesh_hull_triangle_meshes_require_a_static" ).c_str() );
        changed |= DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_offset", "Offset" ).c_str(), &offset.x, 3, { 0, 0 }, "%.3f", false );
        changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_trigger", "Trigger" ), isTrigger );

        if ( changed ) {
            collider.SetOffset( offset );
            collider.SetTrigger( isTrigger );

            if ( mState->mActiveScene ) {
                RefreshPhysics( mState->mActiveScene, entity );
            }
        }
    }

    auto InspectorPanel::DrawBoxColliderComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::BoxColliderComponent>() ) {
            return;
        }

        auto &collider{ entity.GetComponent<scene::BoxColliderComponent>() };
        core::float3 halfExtents{ collider.GetHalfExtents() };
        core::float3 offset{ collider.GetOffset() };
        bool isTrigger{ collider.IsTrigger() };
        bool changed{};

        if ( !entity.HasComponent<scene::RigidBodyComponent>() ) {
            ImGui::TextDisabled( MKT_LOC( "inspector_static_collider_no_rigid_body" ).c_str() );
        }

        if ( mState->mActiveScene ) {
            const char *error = GetPhysicsError( mState->mActiveScene, entity );

            if ( *error ) {
                ImGui::TextWrapped( MKT_LOC( "inspector_collider_disabled" ).c_str(), error );
            }
        }

        changed |= DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_half_extents", "Half Extents" ).c_str(), &halfExtents.x, 3, { 0.001f, FLT_MAX }, "%.3f", false );
        changed |= DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_offset", "Offset" ).c_str(), &offset.x, 3, { 0, 0 }, "%.3f", false );
        changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_trigger", "Trigger" ), isTrigger );

        if ( changed ) {
            collider.SetHalfExtents( halfExtents );
            collider.SetOffset( offset );
            collider.SetTrigger( isTrigger );

            if ( mState->mActiveScene ) {
                RefreshPhysics( mState->mActiveScene, entity );
            }
        }
    }

    auto InspectorPanel::DrawSphereColliderComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::SphereColliderComponent>() ) {
            return;
        }

        auto &collider{ entity.GetComponent<scene::SphereColliderComponent>() };
        float radius{ collider.GetRadius() };
        core::float3 offset{ collider.GetOffset() };
        bool isTrigger{ collider.IsTrigger() };
        bool changed{};

        if ( !entity.HasComponent<scene::RigidBodyComponent>() ) {
            ImGui::TextDisabled( MKT_LOC( "inspector_static_collider_no_rigid_body" ).c_str() );
        }

        if ( mState->mActiveScene ) {
            const char *error = GetPhysicsError( mState->mActiveScene, entity );

            if ( *error ) {
                ImGui::TextWrapped( MKT_LOC( "inspector_collider_disabled" ).c_str(), error );
            }
        }

        changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_radius", "Radius" ).c_str(), &radius, { 0.001f, FLT_MAX }, "%.3f", false );
        changed |= DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_offset", "Offset" ).c_str(), &offset.x, 3, { 0, 0 }, "%.3f", false );
        changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_trigger", "Trigger" ), isTrigger );

        if ( changed ) {
            collider.SetRadius( radius );
            collider.SetOffset( offset );
            collider.SetTrigger( isTrigger );

            if ( mState->mActiveScene ) {
                RefreshPhysics( mState->mActiveScene, entity );
            }
        }
    }

    auto InspectorPanel::DrawCapsuleColliderComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity.HasComponent<scene::CapsuleColliderComponent>() ) {
            return;
        }

        auto &collider{ entity.GetComponent<scene::CapsuleColliderComponent>() };
        float radius{ collider.GetRadius() };
        float halfHeight{ collider.GetHalfHeight() };
        core::float3 offset{ collider.GetOffset() };
        bool isTrigger{ collider.IsTrigger() };
        bool changed{};

        if ( !entity.HasComponent<scene::RigidBodyComponent>() ) {
            ImGui::TextDisabled( MKT_LOC( "inspector_static_collider_no_rigid_body" ).c_str() );
        }

        if ( mState->mActiveScene ) {
            const char *error = GetPhysicsError( mState->mActiveScene, entity );

            if ( *error ) {
                ImGui::TextWrapped( MKT_LOC( "inspector_collider_disabled" ).c_str(), error );
            }
        }

        changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_radius", "Radius" ).c_str(), &radius, { 0.001f, FLT_MAX }, "%.3f", false );
        changed |= DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_half_height", "Half Height" ).c_str(), &halfHeight, { 0.0f, FLT_MAX }, "%.3f", false );
        changed |= DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_offset", "Offset" ).c_str(), &offset.x, 3, { 0, 0 }, "%.3f", false );
        changed |= DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_trigger", "Trigger" ), isTrigger );

        if ( changed ) {
            collider.SetRadius( radius );
            collider.SetHalfHeight( halfHeight );
            collider.SetOffset( offset );
            collider.SetTrigger( isTrigger );

            if ( mState->mActiveScene ) {
                RefreshPhysics( mState->mActiveScene, entity );
            }
        }
    }

    auto InspectorPanel::GetActiveScene() const -> scene::World * {
        return mState ? mState->mActiveScene : nullptr;
    }

    template<typename ComponentType>
    auto InspectorPanel::RegisterComponent( eastl::string label, ComponentUIFunc callback, core::cstr group ) -> void {
        MKT_BEGIN_PROFILER();
        mComponentUis.push_back( ComponentUiInfo{
            .mLabel = eastl::move( label ),
            .mGroup = group,
            .mPresent = []( const scene::Actor &entity ) {
                return entity.HasComponent<ComponentType>();
            },
            .mCallback = callback,
            .mDraw = []( InspectorPanel &panel, scene::Actor &entity, eastl::string_view label, ComponentUIFunc callback ) {
                constexpr bool removable{ !eastl::is_same_v<ComponentType, scene::TransformComponent> };
                DrawComponent<ComponentType>( panel, label, entity, callback, removable );
            } } );
    }

    InspectorPanel::InspectorPanel( const InspectorPanelCreateInfo &createInfo )
        : Panel{ "Inspector", "Panel", createInfo.mGroup, createInfo.mIsToggleable },
          mState( createInfo.mState ),
          mBackgroundTasks( createInfo.mBackgroundTasks ) {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_ERROR_OUTLINE, mPanelName );

        RegisterComponent<scene::TransformComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_transform" ).c_str() ), ICON_MD_DEVICE_HUB ), &InspectorPanel::DrawTransformComponentTab, "Core" );

        RegisterComponent<scene::MeshComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_mesh" ).c_str() ), ICON_MD_VIEW_IN_AR ), &InspectorPanel::DrawRenderComponentTab, "Rendering" );

        RegisterComponent<scene::PrefabInstanceComponent>( "Prefab instance", &InspectorPanel::DrawPrefabComponentTab, "Core" );
        RegisterComponent<scene::StreamingComponent>( MKT_LOC( "inspector_streaming" ).c_str(), &InspectorPanel::DrawStreamingComponentTab, "Core" );
        RegisterComponent<scene::GroomComponent>( MKT_LOC( "inspector_groom" ).c_str(), &InspectorPanel::DrawGroomComponentTab, "Rendering" );

        // Physics
        scene::ForEachExtendedPhysicsComponent( [&]<typename T>( const char *name ) {
            eastl::string label{ name };
            label.erase( label.size() - eastl::string_view{ "Component" }.size() );
            if constexpr ( std::is_same_v<T, scene::WindAreaComponent> ) {
                RegisterComponent<T>( MKT_LOC( "wind_area" ).c_str(), &InspectorPanel::DrawWindAreaComponentTab, "Environment" );
            }
            else {
                RegisterComponent<T>( PhysicsFieldLabel( label.c_str() ), &InspectorPanel::DrawExtendedPhysicsComponentTab<T>, "Physics" );
            }
        } );
        RegisterComponent<scene::VehicleComponent>( MKT_LOC( "inspector_vehicle" ).c_str(), &InspectorPanel::DrawVehicleComponentTab, "Physics" );
        RegisterComponent<scene::VehicleWheelComponent>( MKT_LOC( "inspector_vehicle_wheel" ).c_str(), &InspectorPanel::DrawVehicleWheelComponentTab, "Physics" );
        RegisterComponent<scene::RigidBodyComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_physics" ).c_str() ), ICON_MD_FITNESS_CENTER ), &InspectorPanel::DrawPhysicsComponentTab, "Physics" );

        RegisterComponent<scene::MeshColliderComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_mesh_collider" ).c_str() ), ICON_MD_PERSON_3 ), &InspectorPanel::DrawMeshColliderComponentTab, "Physics" );

        RegisterComponent<scene::BoxColliderComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_box_collider" ).c_str() ), ICON_MD_GIF_BOX ), &InspectorPanel::DrawBoxColliderComponentTab, "Physics" );

        RegisterComponent<scene::SphereColliderComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_sphere_collider" ).c_str() ), ICON_MD_CIRCLE ), &InspectorPanel::DrawSphereColliderComponentTab, "Physics" );

        RegisterComponent<scene::CapsuleColliderComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_capsule_collider" ).c_str() ), ICON_MD_BUNGALOW ), &InspectorPanel::DrawCapsuleColliderComponentTab, "Physics" );

        // Rendering / audio / misc
        RegisterComponent<scene::LightComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_light" ).c_str() ), ICON_MD_LIGHT_MODE ), &InspectorPanel::DrawLightComponentTab, "Rendering" );

        RegisterComponent<scene::AudioListenerComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_audio_listener" ).c_str() ), ICON_MD_SPATIAL_AUDIO ), &InspectorPanel::DrawAudioListenerComponentTab, "Audio" );
        RegisterComponent<scene::SpriteRendererComponent>( string::Format( "{} {}", ICON_MD_IMAGE, MKT_LOC( "inspector_sprite_renderer" ) ), &InspectorPanel::DrawSpriteRendererComponentTab, "Rendering" );
        RegisterComponent<scene::TilemapComponent>( string::Format( "{} {}", ICON_MD_GRID_ON, MKT_LOC( "inspector_tilemap" ) ), &InspectorPanel::DrawTilemapComponentTab, "Rendering" );
        RegisterComponent<scene::DecalComponent>( string::Format( "{} {}", ICON_MDI_STICKER, MKT_LOC( "inspector_decal" ) ), &InspectorPanel::DrawDecalComponentTab, "Rendering" );
        RegisterComponent<scene::ReflectionProbeComponent>( string::Format( "{} {}", ICON_MD_PANORAMA_PHOTOSPHERE, MKT_LOC( "inspector_reflection_probe" ) ), &InspectorPanel::DrawReflectionProbeComponentTab, "Rendering" );
        RegisterComponent<scene::ProbeVolumeComponent>( string::Format( "{} {}", ICON_MD_GRAIN, MKT_LOC( "inspector_probe_volume" ) ), &InspectorPanel::DrawProbeVolumeComponentTab, "Rendering" );
        RegisterComponent<scene::SmokeComponent>( string::Format( "{} {}", ICON_MDI_SMOKE, MKT_LOC( "inspector_smoke" ) ), &InspectorPanel::DrawSmokeComponentTab, "Rendering" );
        RegisterComponent<scene::DestructibleComponent>( string::Format( "{} {}", ICON_MDI_WALL, MKT_LOC( "inspector_destructible" ) ), &InspectorPanel::DrawDestructibleComponentTab, "Physics" );
        RegisterComponent<scene::WeatherComponent>( string::Format( "{} {}", ICON_MDI_WEATHER_PARTLY_RAINY, MKT_LOC( "inspector_weather" ) ), &InspectorPanel::DrawWeatherComponentTab, "Rendering" );
        RegisterComponent<scene::SplineComponent>( string::Format( "{} {}", ICON_MD_TIMELINE, MKT_LOC( "inspector_spline" ) ), &InspectorPanel::DrawSplineComponentTab, "Rendering" );

        RegisterComponent<scene::AudioSourceComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_audio" ).c_str() ), ICON_MD_AUDIOTRACK ), &InspectorPanel::DrawAudioComponentTab, "Audio" );
        RegisterComponent<scene::VideoComponent>( string::Format( "{} {}", ICON_MD_MOVIE, MKT_LOC( "inspector_video" ) ), &InspectorPanel::DrawVideoComponentTab, "Rendering" );
        RegisterComponent<scene::AudioMixerComponent>( MKT_LOC( "audio_mixer_title" ), &InspectorPanel::DrawAudioMixerComponentTab, "Audio" );
        RegisterComponent<scene::AudioMixerGroupComponent>( MKT_LOC( "audio_group_component" ), &InspectorPanel::DrawAudioMixerGroupComponentTab, "Audio" );
        RegisterComponent<particles::ParticleSimulatorComponent>( MKT_LOC( "particle_simulator_component" ).c_str(), &InspectorPanel::DrawParticleSimulatorComponentTab, "Rendering" );
        RegisterComponent<scene::CloudComponent>( MKT_LOC( "volume_cloud" ).c_str(), &InspectorPanel::DrawVolumeComponentTab<scene::CloudComponent>, "Rendering" );
        RegisterComponent<scene::CloudInteractionComponent>( "Cloud interaction", &InspectorPanel::DrawCloudInteractionComponentTab, "Rendering" );
        RegisterComponent<scene::FogComponent>( MKT_LOC( "volume_fog" ).c_str(), &InspectorPanel::DrawVolumeComponentTab<scene::FogComponent>, "Rendering" );
        RegisterComponent<scene::TextureRenderComponent>( MKT_LOC( "texture_render" ).c_str(), &InspectorPanel::DrawTextureRenderComponentTab, "Rendering" );

        RegisterComponent<scene::TextComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_text" ).c_str() ), ICON_MD_MESSAGE ), &InspectorPanel::DrawTextComponentTab, "UI" );

        RegisterComponent<scene::CameraComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_camera" ).c_str() ), ICON_MD_CAMERA_ALT ), &InspectorPanel::DrawCameraComponentTab, "Rendering" );
        RegisterComponent<scene::SequencePlayerComponent>( string::Format( "{} {}", ICON_MDI_FILMSTRIP, MKT_LOC( "inspector_sequence_player" ) ), &InspectorPanel::DrawSequencePlayerComponentTab, "Rendering" );
        RegisterComponent<scene::SpringArmComponent>( string::Format( "{} {}", ICON_MD_VIDEOCAM, MKT_LOC( "inspector_spring_arm" ) ), &InspectorPanel::DrawSpringArmComponentTab, "Rendering" );
        RegisterComponent<scene::OutlineComponent>( string::Format( "{} {}", ICON_MD_BORDER_OUTER, MKT_LOC( "outline_component" ) ), &InspectorPanel::DrawOutlineComponentTab, "Rendering" );
        RegisterComponent<scene::CameraShakeSourceComponent>( string::Format( "{} {}", ICON_MD_VIBRATION, MKT_LOC( "camera_shake_source" ) ), &InspectorPanel::DrawCameraShakeSourceComponentTab, "Rendering" );

        RegisterComponent<scene::BehaviourComponent>( string::Format( "{} {}", ICON_MD_CODE, MKT_LOC( "inspector_behaviours" ) ), &InspectorPanel::DrawBehavioursComponentTab, "Scripting" );

        RegisterComponent<scene::NetworkActorComponent>( string::Format( "{} {}", ICON_MD_LAN, MKT_LOC( "inspector_network_actor" ) ), &InspectorPanel::DrawNetworkActorComponentTab, "Scripting" );

        RegisterComponent<scene::AnimatorComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_animator" ).c_str() ), ICON_FA_PERSON_RUNNING ), &InspectorPanel::DrawAnimatorComponentTab, "Rendering" );

        RegisterComponent<scene::SkinnedMeshRenderer>( string::Format( fmt::runtime( MKT_LOC( "inspector_skinrenderer" ).c_str() ), ICON_MD_COOKIE ), &InspectorPanel::DrawSkinMeshComponentTab, "Rendering" );

        static const eastl::string canvasIcon{ imgui::GetStringFromUnicode( 58295 ) };
        RegisterComponent<scene::CanvasComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_canvas" ).c_str() ), canvasIcon ), &InspectorPanel::DrawCanvasComponentTab, "UI" );
        RegisterComponent<scene::UiDocumentComponent>( string::Format( "{} {}", ICON_MD_WEB, MKT_LOC( "ui_document_component" ) ), &InspectorPanel::DrawUiDocumentComponentTab, "UI" );

        // Materials
        RegisterComponent<scene::MaterialComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_material" ).c_str() ), ICON_MD_INSIGHTS ), &InspectorPanel::DrawMaterialComponentTab, "Rendering" );
        RegisterComponent<scene::SkyLightComponent>( string::Format( "{} Sky Light", ICON_MD_WB_CLOUDY ), &InspectorPanel::DrawSkyLightComponentTab, "Environment" );
        RegisterComponent<scene::SkyboxMaterialComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_skybox" ).c_str() ), ICON_MD_CLOUD ), &InspectorPanel::DrawSkyboxComponentTab, "Rendering" );
        RegisterComponent<scene::PostProcessMaterialComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_post_process" ).c_str() ), ICON_MD_DRAW ), &InspectorPanel::DrawPostProcessComponentTab, "Rendering" );

        RegisterComponent<scene::PostProcessVolumeComponent>( MKT_LOC( "fx_volume" ).c_str(), &InspectorPanel::DrawPostProcessVolumeComponentTab, "Rendering" );

        RegisterComponent<WaterRenderComponent>( string::Format( fmt::runtime( MKT_LOC( "inspector_water_rendering" ).c_str() ), ICON_FA_WATER ), &InspectorPanel::DrawWaterComponentTab, "Rendering" );
        RegisterComponent<WaterInteractorComponent>( string::Format( "{} {}", ICON_FA_WATER, MKT_LOC( "component_menu_water_interactor" ) ), &InspectorPanel::DrawWaterInteractorComponentTab, "Physics" );
        RegisterComponent<WaterSimulationComponent>( string::Format( "{} {}", ICON_FA_WATER, MKT_LOC( "water_simulation" ) ), &InspectorPanel::DrawWaterSimulationComponentTab, "Rendering" );
        RegisterComponent<scene::RiverComponent>( string::Format( "{} {}", ICON_FA_WATER, MKT_LOC( "inspector_river" ) ), &InspectorPanel::DrawRiverComponentTab, "Rendering" );
        RegisterComponent<scene::DryAreaComponent>( string::Format( "{} {}", ICON_MD_CROP_FREE, MKT_LOC( "inspector_dry_area" ) ), &InspectorPanel::DrawDryAreaComponentTab, "Rendering" );
        RegisterComponent<scene::LandscapeComponent>( string::Format( "{} {}", imgui::GetStringFromUnicode( 58359 ), MKT_LOC( "hierarchy_terrain" ) ), &InspectorPanel::DrawLandscapeComponentTab, "Rendering" );

        // Prepare editor
        mTextEditor.SetReadOnly( true );
        mTextEditor.SetShowWhitespaces( false );
    }

    auto InspectorPanel::DrawComponents( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !entity || !mState->mActiveScene ) {
            return;
        }
        // Registration order defines a stable inspector layout, independent of
        // EnTT storage creation order. Each entry performs one component query.
        constexpr core::cstr groups[]{ "Core", "Rendering", "Environment", "Physics", "Audio", "Scripting", "UI" };

        for ( const auto *group: groups ) {
            bool heading{};

            for ( const auto &component: mComponentUis ) {
                if ( std::strcmp( component.mGroup, group ) != 0 || !component.mPresent( *entity ) ) {
                    continue;
                }

                if ( !heading ) {
                    ImGui::SeparatorText( group );
                    heading = true;
                }

                component.mDraw( *this, *entity, component.mLabel, component.mCallback );
            }
        }
    }

    auto InspectorPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        mMeshInfoDrawn = false;

        if ( !mPanelIsVisible ) {
            mMeshTexturePreviews.clear();
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            mMeshTexturePreviews.clear();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered();
        mPanelIsFocused = ImGui::IsWindowFocused();

        // The selected actor is captured when an edit may start and again when it ends.
        const auto captureSelected = [this]() -> eastl::optional<ActorSnapshot> {
            if ( !mState->mActiveScene || !mState->mSelectedEntity ) {
                return eastl::nullopt;
            }

            mUndoActor = mState->mSelectedEntity->GetComponent<scene::TagComponent>().GetGuid();
            return CaptureActors( *mState->mActiveScene, eastl::span<const core::u64>{ &mUndoActor, 1 } );
        };

        const auto captureEdited = [this]() -> eastl::optional<ActorSnapshot> {
            if ( !mState->mActiveScene || mUndoActor == 0 ) {
                return eastl::nullopt;
            }

            return CaptureActors( *mState->mActiveScene, eastl::span<const core::u64>{ &mUndoActor, 1 } );
        };

        mUndoGesture.Begin( mState->mUndo, captureSelected );

        if ( scene::Actor *selectedEntity{ mState->mSelectedEntity };
            selectedEntity &&
            !IsPresent<GroupComponent>( selectedEntity ) ) {
            const core::u64 id{ selectedEntity->GetComponent<scene::TagComponent>().GetGuid() };
            ImGui::PushID( static_cast<core::i32>( id >> 32 ) );
            ImGui::PushID( static_cast<core::i32>( id ) );
            DrawVisibilityCheckBox( selectedEntity );

            ImGui::SameLine();

            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - GetStaticCheckBoxWidth() );
            DrawNameTextInput( selectedEntity );

            ImGui::SameLine();
            DrawStaticCheckBox( selectedEntity );
            DrawTagAndLayer( selectedEntity );

            if ( selectedEntity ) {
                // Groups are created through World::CreateGroup, not by changing
                // a tag. Dropdown indices therefore differ from EntityType values.
                constexpr eastl::array<scene::ActorType, 10> types{
                    scene::ActorType::eEmpty, scene::ActorType::eSound, scene::ActorType::eMaterial,
                    scene::ActorType::eLight, scene::ActorType::eText, scene::ActorType::eMesh,
                    scene::ActorType::eCamera, scene::ActorType::eCanvas, scene::ActorType::eScript, scene::ActorType::eTerrain
                };
                core::i32 type{ -1 };

                for ( core::usize index{}; index < types.size(); ++index ) {
                    if ( types[index] == selectedEntity->GetType() ) {
                        type = core::as<core::i32>( index );
                        break;
                    }
                }

                const auto &elements{ MKT_LOC( "inspector_entity_types" ) };

                ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x - .8f );

                if ( ImGui::Combo( "##TagCompEntityDropdown", &type, elements.data() ) ) {
                    selectedEntity->SetType( types[type] );
                }
            }

            if ( ImGui::IsItemHovered() ) {
                ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );
            }

            if ( mState->mActiveScene ) {
                if ( const auto pending{ mState->mActiveScene->GetModelCreationProgress( id ) } ) {
                    const auto state{ pending->mState };

                    if ( state == asset::AssetState::eFailed ) {
                        ImGui::TextWrapped( MKT_LOC( "inspector_model_load_failed" ).c_str(), pending->mError.c_str() );

                        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_retry_model_load", "Retry model load" ).c_str() ) ) {
                            asset::AssetRegistryService::Get()->ReloadModel( pending->mReference );
                        }
                    }
                    else {
                        ImGui::TextDisabled( "%s", state == asset::AssetState::eReady ? MKT_LOC( "inspector_creating_model_entities" ).c_str() : MKT_LOC( "inspector_loading_model" ).c_str() );
                    }
                }
            }

            DrawSequenceKeyButton( *mState, *selectedEntity );
            DrawComponents( selectedEntity );
            ImGui::Spacing();
            DrawComponentButton( *mState, selectedEntity );

            // Submit after the component widgets so their smaller drop targets
            // take priority. This rectangle adds no layout or scroll extent.
            if ( ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem ) ) {
                auto *window{ ImGui::GetCurrentWindow() };

                if ( ImGui::BeginDragDropTargetCustom( window->InnerRect, ImGui::GetID( "##InspectorScriptDrop" ) ) ) {
                    if ( const auto *payload{ ImGui::AcceptDragDropPayload( "MIKOTO_SCRIPT_SOURCE", ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) } ) {
                        AssignScriptPayload( *selectedEntity, *payload );
                    }

                    ImGui::EndDragDropTarget();
                }
            }

            ImGui::PopID();
            ImGui::PopID();
        }
        else if ( IsPresent<GroupComponent>( selectedEntity ) ) {
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
            DrawNameTextInput( selectedEntity );
        }
        else {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_no_entity_selected" ).c_str() );
            ImGui::TextWrapped( "%s", MKT_LOC( "inspector_select_an_entity_in_the_hierarchy_or_scene_to_edit" ).c_str() );
        }

        if ( !mMeshInfoDrawn || !mPanelIsVisible ) {
            mMeshTexturePreviews.clear();
        }

        mUndoGesture.End( mState->mUndo, captureEdited, [this]( ActorSnapshot before, ActorSnapshot after ) {
            eastl::string label{ MKT_LOC( "undo_edit" ) };

            if ( const auto *actor{ mState->mActiveScene ? mState->mActiveScene->FindByID( mUndoActor ) : nullptr } ) {
                label += " ";
                label += actor->GetComponent<scene::TagComponent>().GetTag();
            }

            mState->mUndo.Push( *mState, label, eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );

        ImGui::End();
    }

    // The actor whose mesh the effect's mesh location modules emit from, and the mesh found there.
    static auto DrawParticleMeshSource( particles::ParticleSimulatorComponent &simulator, const scene::Actor &owner, scene::World &world ) -> void {
        if ( !simulator.UsesMesh() || !BeginParticleSettingsRows( "##ParticleMeshSource" ) ) {
            return;
        }

        const auto source{ simulator.GetMeshSource() };
        const auto *chosen{ source != 0 ? world.FindByID( source ) : nullptr };
        const auto ownLabel{ MKT_LOC( "particle_mesh_source_self" ) };
        const auto preview{ source == 0 ? ownLabel : chosen ? chosen->GetComponent<scene::TagComponent>().GetTag() : MKT_LOC( "particle_mesh_source_missing" ) };

        if ( ImGui::BeginCombo( ParticleControlRow( "particle_mesh_source" ).c_str(), preview.c_str() ) ) {
            if ( ImGui::Selectable( ownLabel.c_str(), source == 0 ) ) {
                simulator.SetMeshSource( 0 );
            }

            for ( const auto [entity, tag]: world.GetRegistry().view<scene::TagComponent>( entt::exclude<scene::RenderPartComponent> ).each() ) {
                ImGui::PushID( static_cast<core::i32>( entity ) );

                if ( ImGui::Selectable( tag.GetTag().c_str(), source == tag.GetGuid() ) ) {
                    simulator.SetMeshSource( tag.GetGuid() );
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        ( void )ParticleControlRow( "particle_mesh_found" );

        if ( const auto *found{ particles::FindParticleMesh( world, owner, simulator ) } ) {
            ImGui::TextDisabled( "%s", found->GetComponent<scene::TagComponent>().GetTag().c_str() );
        }
        else {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
            ImGui::TextWrapped( "%s", MKT_LOC( "particle_mesh_none" ).c_str() );
            ImGui::PopStyleColor();
        }

        ImGui::EndTable();
    }

    auto InspectorPanel::DrawParticleSimulatorComponentTab( scene::Actor &entity ) -> void {
        MKT_BEGIN_PROFILER();
        auto &simulator{ entity.GetComponent<particles::ParticleSimulatorComponent>() };
        auto &assets{ asset::AssetRegistryService::Get() };
        const auto filter{ filesystem::FileDialogPair{ MKT_LOC( "particle_effect_asset" ).c_str(), "mktpart" } };
        bool load{};
        bool edit{};
        bool save{};
        if ( BeginParticleSettingsRows( "##ParticleEffectActions" ) ) {
            core::i32 mode{ simulator.GetSimulationMode() == particles::ParticleSimulationMode::eGpu ? 1 : 0 };
            if ( ImGui::Combo( ParticleControlRow( "particle_simulation_simulation" ).c_str(), &mode,
                     MKT_LOC( "particle_simulation_cpu_gpu_compute_experimental" ).c_str() ) ) {
                simulator.SetSimulationMode( mode ? particles::ParticleSimulationMode::eGpu : particles::ParticleSimulationMode::eCpu );
            }

            ( void )ParticleControlRow( "particle_effect_asset" );
            load = ImGui::Button( imgui::widget::LocalizedLabel( "particle_simulation_load", "Load##ParticleEffect" ).c_str(), { -1, 0 } );
            ( void )ParticleControlRow( "particle_effect_edit" );
            edit = ImGui::Button( imgui::widget::LocalizedLabel( "particle_effect_edit", "Edit##ParticleEffect" ).c_str(), { -1, 0 } );
            ( void )ParticleControlRow( "particle_effect_save" );
            ImGui::BeginDisabled( !simulator.GetEffect() || mState->mViewerMode );
            save = ImGui::Button( imgui::widget::LocalizedLabel( "material_editor_save", "Save##ParticleEffect" ).c_str(), { -1, 0 } );
            ImGui::EndDisabled();
            ImGui::EndTable();
        }
        if ( load ) {
            const auto file{ filesystem::OpenFileDialog( { filter } ) };
            if ( !file.IsEmpty() ) {
                try {
                    auto effect{ assets.LoadNow<particles::ParticleEffect>( file ).Get() };
                    if ( effect ) {
                        simulator.SetEffect( eastl::move( effect ) );
                    }
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_ERROR( "Cannot load particle effect: {}", error.what() );
                }
            }
        }
        if ( edit && mState->mCommands.mEditParticleEffect ) {
            mState->mCommands.mEditParticleEffect( simulator.GetEffect() );
        }
        if ( save ) {
            const auto file{ filesystem::SaveFileDialog( "Effect.mktpart", { filter } ) };
            if ( !file.IsEmpty() ) {
                try {
                    assets.Save( *simulator.GetEffect(), file );
                } catch ( const std::exception &error ) {
                    MKT_CORE_LOGGER_ERROR( "Cannot save particle effect: {}", error.what() );
                }
            }
        }

        const auto instances{ simulator.GetInstances() };
        const bool playing{ eastl::any_of( instances.begin(), instances.end(), []( const auto &instance ) {
            return instance.GetPlayback() == particles::ParticlePlayback::ePlaying;
        } ) };
        if ( BeginParticleSettingsRows( "##ParticlePlayback" ) ) {
            ( void )ParticleControlRow( "particle_simulation_simulation" );
            if ( ImGui::Button( playing ? MKT_LOC( "inspector_pause" ).c_str() : MKT_LOC( "inspector_play_resume" ).c_str() ) ) {
                for ( auto &instance: instances ) {
                    if ( !playing ) {
                        instance.Play();
                    }
                    else if ( instance.GetPlayback() == particles::ParticlePlayback::ePlaying ) {
                        instance.Pause();
                    }
                }
            }
            ImGui::SameLine();
            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_restart", "Restart##ParticleEffect" ).c_str() ) ) {
                for ( auto &instance: instances ) {
                    instance.Restart();
                }
            }
            ( void )ParticleControlRow( "particle_simulation_emission" );
            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_stop_emitting", "Stop##ParticleEffect" ).c_str() ) ) {
                for ( auto &instance: instances ) {
                    instance.Stop( false );
                }
            }
            ImGui::SameLine();
            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_clear", "Clear##ParticleEffect" ).c_str() ) ) {
                for ( auto &instance: instances ) {
                    instance.Stop();
                }
            }
            ImGui::EndTable();
        }

        const auto entityID{ entity.GetComponent<scene::TagComponent>().GetGuid() };
        if ( mParticleScene != mState->mActiveScene || mParticleEntity != entityID ) {
            mParticleScene = mState->mActiveScene;
            mParticleEntity = entityID;
            mParticleEmitter = 0;
        }

        const auto effect{ simulator.GetEffect() };
        if ( !effect ) {
            return;
        }

        DrawParticleOverrides( simulator );

        if ( mState->mActiveScene ) {
            DrawParticleMeshSource( simulator, entity, *mState->mActiveScene );
        }

        const auto label{ []( core::usize index ) {
            return string::Format( "{} {}", MKT_LOC( "particle_simulation_particle_emitter" ), index + 1 );
        } };
        const auto &emitters{ effect->GetEmitters() };
        mParticleEmitter = emitters.empty() ? 0 : eastl::min( mParticleEmitter, emitters.size() - 1 );

        ImGui::Separator();
        if ( BeginParticleSettingsRows( "##InspectorParticleEmitters" ) ) {
            ( void )ParticleControlRow( "particle_simulation_particle_emitter" );
            const auto current{ emitters.empty() ? MKT_LOC( "particle_effect_no_emitters" ) : label( mParticleEmitter ) };
            if ( ImGui::BeginCombo( "##InspectorParticleEmitter", current.c_str() ) ) {
                for ( core::usize index{}; index < emitters.size(); ++index ) {
                    if ( ImGui::Selectable( label( index ).c_str(), index == mParticleEmitter ) ) {
                        mParticleEmitter = index;
                    }
                }
                ImGui::EndCombo();
            }

            ( void )ParticleControlRow( "particle_effect_emitters" );
            ImGui::Text( "%zu", simulator.GetInstances().size() );
            ImGui::SameLine();
            if ( imgui::widget::ToolbarIconButton( "Add##InspectorEmitter", ICON_MD_ADD, MKT_LOC( "particle_effect_add_emitter" ).c_str() ) ) {
                auto updated{ emitters };
                updated.push_back( particles::ParticleEmitterHandle::New() );
                mParticleEmitter = updated.size() - 1;
                simulator.SetEffect( particles::ParticleEffectHandle::New( eastl::move( updated ), effect->GetParameters() ) );
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( simulator.GetInstances().empty() );
            if ( imgui::widget::ToolbarIconButton( "Remove##InspectorEmitter", ICON_MD_REMOVE, MKT_LOC( "particle_effect_remove_emitter" ).c_str() ) ) {
                auto updated{ simulator.GetEffect()->GetEmitters() };
                updated.erase( updated.begin() + mParticleEmitter );
                mParticleEmitter = updated.empty() ? 0 : eastl::min( mParticleEmitter, updated.size() - 1 );
                simulator.SetEffect( particles::ParticleEffectHandle::New( eastl::move( updated ), effect->GetParameters() ) );
            }
            ImGui::EndDisabled();
            ImGui::EndTable();
        }

        if ( simulator.GetInstances().empty() ) {
            return;
        }

        const auto emitter{ simulator.GetEffect()->GetEmitters()[mParticleEmitter] };
        auto description{ emitter->GetDescription() };

        try {
            bool changed{ DrawParticleEmitterMaterial( description.mMaterial, mState->mViewerMode ) };
            changed |= DrawParticleEmitterDescription( description, simulator.GetEffect()->GetParameters() );

            if ( changed ) {
                simulator.SetEmitter( mParticleEmitter, particles::ParticleEmitterHandle::New( eastl::move( description ) ) );
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot edit particle emitter: {}", error.what() );
        }
    }

    auto InspectorPanel::DrawCanvasComponentTab( scene::Actor &entity ) -> void {
        auto &canvas = entity.GetComponent<scene::CanvasComponent>().GetCanvas();
        bool overlay = canvas.IsOverlay();

        if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_screen_overlay", "Screen overlay" ), overlay ) ) {
            canvas.SetOverlay( overlay );
        }

        auto size = canvas.GetReferenceSize();

        if ( DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_reference_resolution", "Reference resolution" ).c_str(), glm::value_ptr( size ), 2, { 1, 16384 }, "%.0f", true ) ) {
            canvas.SetReferenceSize( size );
        }

        if ( !overlay ) {
            float scale = canvas.GetWorldScale();

            if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_world_units_per_pixel", "World units per pixel" ).c_str(), &scale, { 0.000001f, 100 }, "%.6f", true ) ) {
                canvas.SetWorldScale( scale );
            }
        }

        int order = canvas.GetSortOrder();

        if ( ImGui::InputInt( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_sort_order", "Sort order" ) ).c_str(), &order ) ) {
            canvas.SetSortOrder( order );
        }

        const auto entityId{ entity.GetComponent<scene::TagComponent>().GetGuid() };

        if ( mCanvasScene != mState->mActiveScene || mCanvasEntity != entityId ) {
            mCanvasScene = mState->mActiveScene;
            mCanvasEntity = entityId;
            mCanvasElement = 0;
        }

        if ( !canvas.FindElement( mCanvasElement ) ) {
            mCanvasElement = 0;
        }

        const char *names[]{ MKT_LOC( "inspector_panel" ).c_str(), MKT_LOC( "inspector_rectangle_outline" ).c_str(), MKT_LOC( "inspector_image" ).c_str(), MKT_LOC( "inspector_text" ).c_str(), MKT_LOC( "inspector_line" ).c_str(), MKT_LOC( "inspector_button" ).c_str(), MKT_LOC( "inspector_toggle" ).c_str(), MKT_LOC( "inspector_slider" ).c_str(),
            MKT_LOC( "inspector_dropdown" ).c_str(), MKT_LOC( "inspector_list" ).c_str() };
        constexpr core::i32 kWidgetTypeCount{ static_cast<core::i32>( renderer::CanvasCommandType::eList ) + 1 };
        ImGui::TextDisabled( MKT_LOC( "inspector_widgets_belong_to_this_canvas_they_are_not_scene_entities" ).c_str() );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_add_widget", "Add widget" ).c_str() ) ) {
            ImGui::OpenPopup( "CanvasAddRoot" );
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !mCanvasElement );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_add_child", "Add child" ).c_str() ) ) {
            ImGui::OpenPopup( "CanvasAddChild" );
        }

        ImGui::EndDisabled();
        const auto addMenu = [&]( const char *popup, renderer::CanvasElementId parent ) {
            if ( ImGui::BeginPopup( popup ) ) {
                for ( core::i32 type{}; type < kWidgetTypeCount; ++type ) {
                    if ( ImGui::MenuItem( names[type] ) ) {
                        renderer::CanvasCommand command{};
                        command.mType = static_cast<renderer::CanvasCommandType>( type );
                        command.mName = names[type];
                        command.mTransform.mAnchoredPosition = parent ? core::float2{ 12, 12 } : core::float2{ 40, 40 };
                        command.mTransform.mSizeDelta = { 240, 64 };
                        command.mColor = { 0.25f, 0.45f, 0.8f, 1 };

                        if ( command.mType == renderer::CanvasCommandType::eText || command.mType == renderer::CanvasCommandType::eSprite ) {
                            command.mColor = { 1, 1, 1, 1 };
                        }

                        command.mEnd = { 240, 0 };
                        command.mThickness = 2;
                        command.mRounding = 6;

                        if ( command.mType == renderer::CanvasCommandType::eText || command.mType >= renderer::CanvasCommandType::eButton ) {
                            command.mText = names[type];
                        }

                        // A choice starts with three options to rename.
                        if ( command.mType == renderer::CanvasCommandType::eDropdown || command.mType == renderer::CanvasCommandType::eList ) {
                            command.mText = "Option 1\nOption 2\nOption 3";
                            command.mTransform.mSizeDelta.y = command.mType == renderer::CanvasCommandType::eList ? 160.0f : 48.0f;
                        }

                        mCanvasElement = canvas.AddElement( eastl::move( command ), parent );
                    }
                }

                ImGui::EndPopup();
            }
        };
        addMenu( "CanvasAddRoot", 0 );
        addMenu( "CanvasAddChild", mCanvasElement );

        // Preorder follows the renderer's painter order. Indented selectable rows
        // expose ownership without manufacturing scene entities for UI controls.
        if ( ImGui::BeginChild( "Widget hierarchy", { 0, 180 }, ImGuiChildFlags_Borders ) ) {
            const auto commands{ canvas.GetCommands() };

            for ( const auto &element: canvas.GetResolvedElements() ) {
                const auto &command{ commands[element.mCommandIndex] };
                const auto id{ string::Format( "{}", command.mId ) };
                ImGui::PushID( id.c_str() );
                const core::f32 indent{ glm::min( element.mDepth, 16u ) * 14.0f };
                ImGui::Indent( indent + 1 );
                const auto label{ string::Format( "{} ({})", command.mName.empty() ? names[static_cast<core::u32>( command.mType )] : command.mName.c_str(), command.mId ) };

                if ( ImGui::Selectable( label.c_str(), command.mId == mCanvasElement ) ) {
                    mCanvasElement = command.mId;
                }

                ImGui::Unindent( indent + 1 );
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        auto *selected{ canvas.FindElement( mCanvasElement ) };

        if ( !selected ) {
            ImGui::TextDisabled( MKT_LOC( "inspector_select_a_widget_to_edit_its_properties" ).c_str() );
            return;
        }

        // These buffers retain capacity across frames. Only the active text needs
        // copying; a large canvas no longer allocates an editor buffer per widget.
        const auto prepareBuffer = []( eastl::vector<char> &buffer, const eastl::string &text, core::usize minimum ) {
            if ( buffer.size() < text.size() + 1024 || buffer.size() < minimum ) {
                buffer.resize( eastl::max( minimum, text.size() + 1024 ) );
            }

            std::memcpy( buffer.data(), text.data(), text.size() );
            buffer[text.size()] = '\0';
        };
        auto &c{ *selected };
        prepareBuffer( mCanvasNameBuffer, c.mName, 256 );

        if ( ImGui::InputText( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_name", "Name" ) ).c_str(), mCanvasNameBuffer.data(), mCanvasNameBuffer.size() ) ) {
            c.mName = mCanvasNameBuffer.data();
        }

        ImGui::TextDisabled( MKT_LOC( "inspector_widget_id" ).c_str(), static_cast<unsigned long long>( c.mId ) );
        const auto *parent{ canvas.FindElement( c.mParentId ) };

        if ( ImGui::BeginCombo( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_parent", "Parent" ) ).c_str(), parent ? parent->mName.c_str() : MKT_LOC( "inspector_canvas_root" ).c_str() ) ) {
            if ( ImGui::Selectable( imgui::widget::LocalizedLabel( "inspector_canvas_root", "Canvas root" ).c_str(), !c.mParentId ) ) {
                canvas.SetParent( c.mId, 0 );
            }

            for ( const auto &candidate: canvas.GetCommands() ) {
                // Exclude the selected subtree; reparenting may never form a cycle.
                const renderer::CanvasCommand *ancestor{ &candidate };
                bool descendant{};

                while ( ancestor ) {
                    if ( ancestor->mId == c.mId ) {
                        descendant = true;
                        break;
                    }

                    ancestor = canvas.FindElement( ancestor->mParentId );
                }

                if ( descendant ) {
                    continue;
                }

                const auto label{ string::Format( "{} ({})", candidate.mName.c_str(), candidate.mId ) };

                if ( ImGui::Selectable( label.c_str(), c.mParentId == candidate.mId ) ) {
                    canvas.SetParent( c.mId, candidate.mId );
                }
            }

            ImGui::EndCombo();
        }

        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_visible", "Visible" ), c.mVisible );
        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enabled", "Enabled" ), c.mEnabled );
        DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_interactable", "Interactable" ), c.mInteractable );
        ImGui::TextDisabled( MKT_LOC( "inspector_tab_to_focus_enter_space_to_activate_arrows_adjust_sliders" ).c_str() );
        auto &t = c.mTransform;
        int mode = static_cast<int>( t.mLayoutMode );

        if ( ImGui::Combo( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_layout", "Layout" ) ).c_str(), &mode, MKT_LOC( "inspector_absolute_anchored_stretched" ).c_str() ) ) {
            t.mLayoutMode = static_cast<renderer::CanvasLayoutMode>( mode );
        }

        const bool image{ c.mType == renderer::CanvasCommandType::eSprite };

        if ( image ) {
            DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_enable_uniform_resize", "Enable uniform resize" ), t.mUniformResize );
        }

        auto parentSize{ canvas.GetReferenceSize() };

        if ( image ) {
            if ( mState->mActiveCamera ) {
                const auto viewport{ mState->mActiveCamera->GetViewPort() };
                parentSize = canvas.GetLayoutSize( { viewport.first, viewport.second } );
            }

            if ( c.mParentId ) {
                const auto commands{ canvas.GetCommands() };

                for ( const auto &element: canvas.GetResolvedElements( parentSize ) ) {
                    if ( commands[element.mCommandIndex].mId == c.mParentId ) {
                        parentSize = element.mRect.mSize;
                        break;
                    }
                }
            }
        }

        const auto drawResizeValues{ [&]( const char *label, core::float2 &value, float speed ) {
            const auto previous{ value };

            if ( !DrawFloatVectorProperty( label, glm::value_ptr( value ), 2, { 0, 0 }, "%.3f", false ) ) {
                return false;
            }

            if ( image && t.mUniformResize ) {
                const core::u32 axis{ value.x != previous.x ? 0u : 1u };

                if ( previous[axis] != 0.0f ) {
                    value[1 - axis] = previous[1 - axis] * ( value[axis] / previous[axis] );
                }
                else {
                    // A collapsed image has no aspect ratio; let both axes grow again.
                    value[1 - axis] += value[axis] - previous[axis];
                }
            }

            return true;
        } };

        if ( mode ) {
            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_anchor_min", "Anchor min" ).c_str(), glm::value_ptr( t.mAnchorMin ), 2, { 0, 1 }, "%.3f", false );
            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_anchor_max", "Anchor max" ).c_str(), glm::value_ptr( t.mAnchorMax ), 2, { 0, 1 }, "%.3f", false );
            t.mAnchorMax = glm::max( t.mAnchorMax, t.mAnchorMin );
        }

        if ( mode == 2 ) {
            float edges[]{ t.mEdges.mLeft, t.mEdges.mTop, t.mEdges.mRight, t.mEdges.mBottom };

            if ( DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_margins_l_t_r_b", "Margins L/T/R/B" ).c_str(), edges, 4, { 0, 0 }, "%.3f", false ) ) {
                t.mEdges = { edges[0], edges[1], edges[2], edges[3] };
            }
        }
        else {
            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_position", "Position" ).c_str(), glm::value_ptr( t.mAnchoredPosition ), 2, { 0, 0 }, "%.3f", false );

            if ( !image ) {
                DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_size", "Size" ).c_str(), glm::value_ptr( t.mSizeDelta ), 2, { 0, 0 }, "%.3f", false );
            }
        }

        if ( image ) {
            auto size{ t.Resolve( parentSize ).mSize };

            if ( drawResizeValues( imgui::widget::LocalizedLabel( "inspector_size", "Size" ).c_str(), size, 1.0f ) ) {
                t.SetSize( size, parentSize );
            }
        }

        DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_pivot", "Pivot" ).c_str(), glm::value_ptr( t.mPivot ), 2, { 0, 1 }, "%.3f", false );
        drawResizeValues( imgui::widget::LocalizedLabel( "inspector_scale", "Scale" ).c_str(), t.mScale, 0.01f );
        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_rotation", "Rotation" ).c_str(), &t.mRotation, { 0, 0 }, MKT_LOC( "inspector_deg" ).c_str(), false );
        float color[]{ c.mColor.mR, c.mColor.mG, c.mColor.mB, c.mColor.mA };

        if ( ImGui::ColorEdit4( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_color", "Color" ) ).c_str(), color ) ) {
            c.mColor = { color[0], color[1], color[2], color[3] };
        }

        DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_rounding", "Rounding" ).c_str(), &c.mRounding, { 0, 1024 }, "%.1f", true );

        if ( c.mType == renderer::CanvasCommandType::eLine || c.mType == renderer::CanvasCommandType::eRect ) {
            DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_thickness", "Thickness" ).c_str(), &c.mThickness, { 0, 1024 }, "%.1f", true );
        }

        if ( c.mType == renderer::CanvasCommandType::eLine ) {
            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_start", "Start" ).c_str(), glm::value_ptr( c.mStart ), 2, { 0, 0 }, "%.3f", false );
            DrawFloatVectorProperty( imgui::widget::LocalizedLabel( "inspector_end", "End" ).c_str(), glm::value_ptr( c.mEnd ), 2, { 0, 0 }, "%.3f", false );
        }

        if ( c.mType == renderer::CanvasCommandType::eSprite ) {
            eastl::string imagePath{ c.GetTextureAsset().GetRef().GetPath().GetC_Str() };
            ImGui::SetNextItemWidth( -FLT_MIN );
            ImGui::InputText( "##CanvasImagePath", imagePath.data(), imagePath.size() + 1,
                ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll );

            if ( !imagePath.empty() && ImGui::IsItemHovered() ) {
                imgui::widget::ItemTooltip( "%s", imagePath.c_str() );
            }

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_choose_image", "Choose image..." ).c_str() ) ) {
                std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "inspector_image" ).c_str(), "png,jpg,jpeg,tga,bmp,ktx2" } };
                const auto path = filesystem::OpenFileDialog( filters );

                if ( !path.IsEmpty() ) {
                    c.SetTexture( asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( path, rhi::TextureDimension::eTexture2D ) );
                }
            }

            ImGui::SameLine();
            ImGui::BeginDisabled( !c.GetTextureAsset() && !c.GetTexture() );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_remove_image", "Remove image" ).c_str() ) ) {
                c.SetTexture( rhi::TextureHandle{} );
            }

            ImGui::EndDisabled();

            const auto texture{ c.GetTexture() };
            ImGui::BeginDisabled( texture.IsEmpty() );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_match_texture_dimensions", "Match texture dimensions" ).c_str() ) ) {
                t.SetSize( { core::as<float>( texture->GetWidth() ), core::as<float>( texture->GetHeight() ) }, parentSize );
            }

            ImGui::EndDisabled();
        }

        if ( c.mType == renderer::CanvasCommandType::eText || c.mType >= renderer::CanvasCommandType::eButton ) {
            prepareBuffer( mCanvasTextBuffer, c.mText, 4096 );

            if ( ImGui::InputTextMultiline( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_text", "Text" ) ).c_str(), mCanvasTextBuffer.data(), mCanvasTextBuffer.size(), { 0, 90 } ) ) {
                c.mText = mCanvasTextBuffer.data();
            }

            DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_font_size", "Font size" ).c_str(), &c.mFontSize, { 1, 2048 }, "%.1f", true );
            DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_outline_width", "Outline width" ).c_str(), &c.mOutlineWidth, { 0, 8 }, "%.1f px", false );
            ImGui::TextUnformatted( imgui::widget::LocalizedLabel( "inspector_outline_colour", "Outline colour" ).c_str() );
            ImGui::SetNextItemWidth( -1.0f );
            ImGui::ColorEdit4( "##CanvasOutlineColor", glm::value_ptr( c.mOutlineColor ), ImGuiColorEditFlags_AlphaBar );

            if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_choose_font", "Choose font..." ).c_str() ) ) {
                std::initializer_list<filesystem::FileDialogPair> filters{ { MKT_LOC( "inspector_font" ).c_str(), "ttf,otf" } };
                const auto path = filesystem::OpenFileDialog( filters );

                if ( !path.IsEmpty() ) {
                    c.mFont = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( path ).GetResource();
                }
            }

            if ( !c.mFont.IsEmpty() ) {
                ImGui::TextWrapped( "%s", c.mFont->GetPath().GetC_Str() );
            }
            else {
                ImGui::TextDisabled( MKT_LOC( "inspector_default_open_sans" ).c_str() );
            }
        }

        if ( c.mType == renderer::CanvasCommandType::eSlider ) {
            auto value{ c.mValue };

            if ( DrawFloatProperty( imgui::widget::LocalizedLabel( "inspector_value", "Value" ).c_str(), &value, { 0, 1 }, "%.3f", false ) ) {
                canvas.SetValue( c.mId, value );
            }
        }

        if ( c.mType == renderer::CanvasCommandType::eDropdown || c.mType == renderer::CanvasCommandType::eList ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "inspector_options_help" ).c_str() );
            const auto current{ c.GetOption( c.mSelected ) };
            const std::string currentLabel{ current.data(), current.size() };

            if ( ImGui::BeginCombo( PropertyLabel( imgui::widget::LocalizedLabel( "inspector_selected", "Selected" ) ).c_str(), currentLabel.c_str() ) ) {
                for ( core::i32 option{}; option < c.GetOptionCount(); ++option ) {
                    const auto text{ c.GetOption( option ) };
                    const auto label{ string::Format( "{}##{}", std::string{ text.data(), text.size() }, option ) };

                    if ( ImGui::Selectable( label.c_str(), option == c.mSelected ) ) {
                        canvas.SetSelected( c.mId, option );
                    }
                }

                ImGui::EndCombo();
            }
        }

        if ( c.mType == renderer::CanvasCommandType::eToggle ) {
            bool checked = c.mValue > 0.5f;

            if ( DrawSwitchProperty( imgui::widget::LocalizedLabel( "inspector_checked", "Checked" ), checked ) ) {
                canvas.SetValue( c.mId, checked ? 1.0f : 0.0f );
            }
        }

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_remove_widget_and_children", "Remove widget and children" ).c_str() ) ) {
            canvas.RemoveElement( mCanvasElement );
            mCanvasElement = 0;
            return;
        }

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_move_earlier", "Move earlier" ).c_str() ) ) {
            canvas.MoveElement( mCanvasElement, -1 );
        }

        ImGui::SameLine();

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_move_later", "Move later" ).c_str() ) ) {
            canvas.MoveElement( mCanvasElement, 1 );
        }
    }
}// namespace mikoto::editor
