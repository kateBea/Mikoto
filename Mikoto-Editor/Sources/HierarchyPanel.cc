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

#include <filesystem>

#include <imgui.h>
#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/iterator.h>
#include <EASTL/memory.h>
#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Application/EditorApp.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Prefab.hh>

#include <Core/Core.hh>
#include <Text/LocalizationService.hh>
#include <Core/Profiler.hh>
#include <Engine/RuntimeConsole.hh>
#include <Core/Types.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsFontAwesome6.h>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Application/AnimationAssignment.hh>
#include <Application/AnimeMaterials.hh>
#include <Application/EditorPaths.hh>
#include <Application/InterfaceTemplates.hh>
#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/TagsAndLayersEditor.hh>

#include <Memory/Allocator.hh>

#include <Panels/ComponentMenu.hh>
#include <Panels/HierarchyPanel.hh>

#include <Scene/Component.hh>
#include <Scene/Actor.hh>
#include <Scene/World.hh>

#include <Scripting/ScriptingService.hh>
#include <Scripting/Behaviour/LuaDebugger.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Threading/TaskService.hh>

namespace mikoto::editor {

    using namespace mikoto::imgui;
    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::graphics;


    // The columns, from left to right. The components stay hidden until the headings' menu shows them.
    static constexpr int kVisibilityColumn{ 0 };
    static constexpr int kNameColumn{ 1 };
    static constexpr int kStaticColumn{ 2 };
    static constexpr int kLockedColumn{ 3 };
    static constexpr int kLayerColumn{ 4 };
    static constexpr int kTagColumn{ 5 };
    static constexpr int kComponentsColumn{ 6 };
    static constexpr int kColumnCount{ 7 };

    // Beside a script with breakpoints, times the text's height.
    static constexpr f32 kBreakpointDot{ 0.25f };

    // Their widths, in heights of the text. The name takes what the others leave, and never less than its own.
    static constexpr core::f32 kIconWidth{ 1.6f };
    static constexpr core::f32 kNameMinimumWidth{ 11.0f };
    static constexpr core::f32 kLayerWidth{ 5.4f };
    static constexpr core::f32 kTagWidth{ 4.6f };

    // How much further in an actor is than the one above it, in heights of the text.
    static constexpr core::f32 kIndentWidth{ 0.9f };

    // The tick box of a static or locked actor: its size and corners, in heights of the text.
    static constexpr core::f32 kTickBoxSize{ 0.82f };
    static constexpr core::f32 kTickBoxRounding{ 0.15f };

    // How strong a switch at rest shows, in the row under the mouse only. The accent color of a selected row takes more.
    static constexpr core::f32 kIdleSwitchAlpha{ 0.35f };
    static constexpr core::f32 kSelectedSwitchAlpha{ 0.6f };

    // The dark text color behind a list in a selected row, at rest and under the mouse.
    static constexpr core::f32 kSelectedListAlpha{ 0.12f };
    static constexpr core::f32 kSelectedListHoveredAlpha{ 0.24f };

    // The bar around the add button and the search field, at the default font size.
    static constexpr core::f32 kSearchBarInset{ 3.0f };
    static constexpr core::f32 kSearchBarRounding{ 4.0f };

    // The rounded bar behind a heading: brighter under the mouse.
    static auto GetBarColor( const ImGuiCol color, const bool hovered ) -> ImU32 {
        return ImGui::GetColorU32( hovered ? ImGuiCol_HeaderHovered : color );
    }

    // A heading that opens and closes, as wide as the rows below it: ImGui's own framed ones reach past them.
    static auto DrawSectionHeading( const core::cstr label ) -> bool {
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 maximum{ minimum.x + ImGui::GetContentRegionAvail().x, minimum.y + ImGui::GetFrameHeight() };
        const bool hovered{ ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect( minimum, maximum ) };
        ImGui::GetWindowDrawList()->AddRectFilled( minimum, maximum, GetBarColor( ImGuiCol_Header, hovered ), ImGui::GetStyle().FrameRounding );

        const imgui::ImGuiScopedColor hoveredColor{ ImGuiCol_HeaderHovered, ImVec4{} };
        const imgui::ImGuiScopedColor activeColor{ ImGuiCol_HeaderActive, ImVec4{} };
        return ImGui::TreeNodeEx( label, ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_SpanAvailWidth );
    }

    // Which columns a panel has room for, and how wide they are without their padding.
    struct HierarchyColumns {
        eastl::array<float, kColumnCount> mWidths{};
        eastl::array<bool, kColumnCount> mFits{};
        bool mShowsWords{}; // Icons stand for Static and Locked otherwise.
    };

    // The name goes first: the columns it leaves no room for hide until the panel is wider.
    MKT_NODISCARD static auto FitColumns( const float available ) -> HierarchyColumns {
        // The first to go comes first.
        constexpr eastl::array<int, 3> kOptionalColumns{ kComponentsColumn, kTagColumn, kLayerColumn };

        const auto &style{ ImGui::GetStyle() };
        const float lineHeight{ ImGui::GetTextLineHeight() };
        const float icon{ lineHeight * kIconWidth };
        const auto getWordWidth{ [&style]( const core::cstr key ) {
            return ImGui::CalcTextSize( MKT_LOC( key ).c_str() ).x + style.CellPadding.x;
        } };

        HierarchyColumns columns{};
        columns.mFits.fill( true );
        columns.mWidths = { icon, lineHeight * kNameMinimumWidth, icon, icon, lineHeight * kLayerWidth, lineHeight * kTagWidth, getWordWidth( "hierarchy_components" ) };

        // Those the user hid in the headings' menu need no room.
        const auto *table{ ImGui::GetCurrentTable() };
        const auto getSpare{ [&columns, &style, table, available] {
            float spare{ available };

            for ( int column{}; column < kColumnCount; ++column ) {
                if ( columns.mFits[column] && table->Columns[column].IsUserEnabled ) {
                    spare -= columns.mWidths[column] + 2.0f * style.CellPadding.x;
                }
            }

            return spare;
        } };

        for ( const int column: kOptionalColumns ) {
            columns.mFits[column] = getSpare() >= 0.0f;
        }

        auto words{ columns };
        words.mShowsWords = true;
        words.mWidths[kStaticColumn] = getWordWidth( "inspector_static" );
        words.mWidths[kLockedColumn] = getWordWidth( "hierarchy_locked" );
        eastl::swap( columns, words );

        return getSpare() >= 0.0f ? columns : words;
    }

    // Declares the columns of the current table, @p available wide.
    static auto SetupColumns( const float available ) -> HierarchyColumns {
        constexpr eastl::array<core::cstr, kColumnCount> kNames{
            "hierarchy_visibility", "hierarchy_name", "inspector_static", "hierarchy_locked", "inspector_layer", "inspector_tag", "hierarchy_components"
        };
        constexpr eastl::array<ImGuiTableColumnFlags, kColumnCount> kFlags{
            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize,
            ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide,
            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize,
            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize,
            ImGuiTableColumnFlags_WidthFixed,
            ImGuiTableColumnFlags_WidthFixed,
            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultHide
        };

        const auto columns{ FitColumns( available ) };
        auto *table{ ImGui::GetCurrentTable() };
        float spare{ available };

        for ( int column{}; column < kColumnCount; ++column ) {
            // Not the user's choice, so the headings' menu keeps its own.
            const ImGuiTableColumnFlags hidden{ columns.mFits[column] ? ImGuiTableColumnFlags_None : ImGuiTableColumnFlags_Disabled };
            const float width{ column == kNameColumn ? 0.0f : columns.mWidths[column] };
            ImGui::TableSetupColumn( MKT_LOC( kNames[column] ).c_str(), kFlags[column] | hidden, width );

            if ( columns.mFits[column] && table->Columns[column].IsUserEnabled ) {
                spare -= columns.mWidths[column] + 2.0f * ImGui::GetStyle().CellPadding.x;
            }
        }

        // A column can be dragged wider, but not into the room of the name.
        for ( const int column: { kLayerColumn, kTagColumn, kComponentsColumn } ) {
            auto &request{ table->Columns[column].WidthRequest };

            if ( columns.mFits[column] && table->Columns[column].IsUserEnabled ) {
                request = eastl::min( request, columns.mWidths[column] + eastl::max( spare, 0.0f ) );
                spare -= eastl::max( request - columns.mWidths[column], 0.0f );
            }
        }

        return columns;
    }

    // A list in a table cell: flat, with a small arrow. Without a frame, only the mouse shows that it is one.
    static auto BeginCellCombo( const core::cstr id, const core::cstr preview, const bool showFrame, const bool isSelected ) -> bool {
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const float width{ ImMax( ImGui::GetContentRegionAvail().x, 1.0f ) };
        const float height{ ImGui::GetFrameHeight() };
        ImGui::SetNextItemWidth( width );

        const imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 0.0f };
        const auto &accentText{ imgui::GetColor( imgui::ThemeColor::eAccentText ) };
        const auto shade{ [&accentText]( const float opacity ) {
            return ImVec4{ accentText.x, accentText.y, accentText.z, accentText.w * opacity };
        } };

        // Only for the cell: the open list looks like any other.
        const imgui::ImGuiScopedColor text{ ImGuiCol_Text, isSelected ? accentText : ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        const imgui::ImGuiScopedColor hovered{ ImGuiCol_FrameBgHovered, isSelected ? shade( kSelectedListHoveredAlpha ) : ImGui::GetStyleColorVec4( ImGuiCol_FrameBgHovered ) };
        const imgui::ImGuiScopedColor frame{ ImGuiCol_FrameBg, !showFrame ? ImVec4{} : isSelected ? shade( kSelectedListAlpha ) : ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) };
        const bool open{ ImGui::BeginCombo( id, preview, ImGuiComboFlags_NoArrowButton ) };

        // The open list is a window of its own, so the arrow goes to the one below it.
        if ( showFrame && !open && ImGui::IsItemVisible() ) {
            imgui::widget::DrawCenteredIcon( ICON_MD_ARROW_DROP_DOWN, { minimum.x + width - height, minimum.y }, { minimum.x + width, minimum.y + height } );
        }

        return open;
    }

    // A ticked box in the middle of the cell for @p ticked, an empty one while the row is under the mouse.
    static auto DrawTickBox( const core::cstr id, const bool ticked, const bool rowHovered, const bool isSelected ) -> bool {
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 cell{ ImMax( ImGui::GetContentRegionAvail().x, 1.0f ), ImGui::GetFrameHeight() };
        const bool clicked{ ImGui::InvisibleButton( id, cell ) };

        if ( !ticked && !rowHovered ) {
            return clicked;
        }

        const float side{ ImFloor( ImGui::GetFontSize() * kTickBoxSize ) };
        const float rounding{ side * kTickBoxRounding };
        const ImVec2 corner{ ImFloor( minimum.x + ( cell.x - side ) * 0.5f ), ImFloor( minimum.y + ( cell.y - side ) * 0.5f ) };
        const ImVec2 end{ corner.x + side, corner.y + side };
        auto *draw{ ImGui::GetWindowDrawList() };

        if ( ticked ) {
            const float inset{ ImFloor( side * 0.2f ) };
            draw->AddRectFilled( corner, end, ImGui::GetColorU32( ImGuiCol_Text ), rounding );

            // The color of the row shows through the box.
            const auto check{ isSelected ? imgui::GetColorU32( imgui::ThemeColor::eAccent ) : ImGui::GetColorU32( ImGuiCol_WindowBg ) };
            ImGui::RenderCheckMark( draw, { corner.x + inset, corner.y + inset }, check, side - 2.0f * inset );
        }
        else {
            draw->AddRect( corner, end, ImGui::GetColorU32( ImGuiCol_Text, isSelected ? kSelectedSwitchAlpha : kIdleSwitchAlpha ), rounding );
        }

        return clicked;
    }

    static auto GetHierarchyTypeLabel( scene::ActorType type ) -> const eastl::string & {
        constexpr eastl::array<core::cstr, core::as<core::usize>( scene::ActorType::eCount )> labels{
            "hierarchy_type_empty",
            "hierarchy_type_sound",
            "content_browser_material",
            "editor_layer_light",
            "hierarchy_text",
            "component_menu_mesh",
            "hierarchy_camera",
            "hierarchy_canvas",
            "hierarchy_group",
            "component_menu_script",
            "hierarchy_type_water",
            "hierarchy_terrain"
        };

        const auto index{ core::as<core::usize>( type ) };
        return MKT_LOC( index < labels.size() ? labels[index] : "stats_unknown" );
    }

    static auto DrawHierarchyComponentIcons( const scene::Actor &entity, const ImVec4 &tooltipTextColor ) -> void {
        struct ComponentIcon {
            core::cstr mGlyph;
            core::cstr mLabel;
            bool mPresent;
            bool mUseMergedFont{};
        };

        // The hierarchy already shows the entity name, nesting and visibility.
        // Use this cell for authored components beyond the common transform and bookkeeping.
        const ComponentIcon icons[]{
            { ICON_MDI_CUBE_OUTLINE, "component_menu_mesh", entity.HasComponent<scene::MeshComponent>(), true },
            { ICON_MD_LIGHT_MODE, "editor_layer_light", entity.HasComponent<scene::LightComponent>() },
            { ICON_MD_CAMERA_ALT, "hierarchy_camera", entity.HasComponent<scene::CameraComponent>() },
            { ICON_MD_PALETTE, "content_browser_material", entity.HasComponent<scene::MaterialComponent>() },
            { ICON_MD_AUTO_AWESOME, "component_menu_post_process_material", entity.HasComponent<scene::PostProcessMaterialComponent>() },
            { ICON_MD_VIEW_IN_AR, "fx_volume", entity.HasComponent<scene::PostProcessVolumeComponent>() },
            { ICON_MD_IMAGE, "component_menu_texture_render", entity.HasComponent<scene::TextureRenderComponent>() },
            { ICON_MD_LANDSCAPE, "hierarchy_terrain", entity.HasComponent<scene::LandscapeComponent>() },
            { ICON_MDI_WATER, "hierarchy_type_water", entity.HasComponent<scene::WaterRenderComponent>(), true },
            { ICON_MD_WAVES, "water_simulation", entity.HasComponent<scene::WaterSimulationComponent>() },
            { ICON_MD_TIMELINE, "inspector_river", entity.HasComponent<scene::RiverComponent>() },
            { ICON_MD_CROP_FREE, "inspector_dry_area", entity.HasComponent<scene::DryAreaComponent>() },
            { ICON_MD_AIR, "Wind area", entity.HasComponent<scene::WindAreaComponent>() },
            { ICON_MD_WB_CLOUDY, "Sky Light", entity.HasComponent<scene::SkyLightComponent>() },
            { ICON_MD_CLOUD, "volume_cloud", entity.HasComponent<scene::CloudComponent>() },
            { ICON_MD_BLUR_ON, "volume_fog", entity.HasComponent<scene::FogComponent>() },
            { ICON_MD_GRAIN, "particle_simulator_component", entity.HasComponent<particles::ParticleSimulatorComponent>() },
            { ICON_MDI_SMOKE, "inspector_smoke", entity.HasComponent<scene::SmokeComponent>() },
            { ICON_MDI_WALL, "inspector_destructible", entity.HasComponent<scene::DestructibleComponent>() },
            { ICON_MDI_WEATHER_PARTLY_RAINY, "inspector_weather", entity.HasComponent<scene::WeatherComponent>() },
            { ICON_MD_TEXT_FIELDS, "hierarchy_text", entity.HasComponent<scene::TextComponent>() },
            { ICON_MD_DASHBOARD, "hierarchy_canvas", entity.HasComponent<scene::CanvasComponent>() },
            { ICON_MD_MOVIE, "hierarchy_video", entity.HasComponent<scene::VideoComponent>() },
            { ICON_MD_AUDIOTRACK, "hierarchy_type_sound", entity.HasComponent<scene::AudioSourceComponent>() },
            { ICON_MD_HEARING, "hierarchy_audio_listener", entity.HasComponent<scene::AudioListenerComponent>() },
            { ICON_MD_QUEUE_MUSIC, "inspector_music", entity.HasComponent<scene::MusicComponent>() },
            { ICON_MD_SURROUND_SOUND, "inspector_echo_area", entity.HasComponent<scene::EchoAreaComponent>() },
            { ICON_MD_EQUALIZER, "audio_mixer_title", entity.HasComponent<scene::AudioMixerComponent>() },
            { ICON_MD_TUNE, "audio_group_component", entity.HasComponent<scene::AudioMixerGroupComponent>() },
            { ICON_MD_CODE, "inspector_behaviours", entity.HasComponent<scene::BehaviourComponent>() },
            { ICON_FA_PERSON_RUNNING, "component_menu_animator", entity.HasComponent<scene::AnimatorComponent>(), true },
            { ICON_MDI_FILMSTRIP, "inspector_sequence_player", entity.HasComponent<scene::SequencePlayerComponent>() },
            { ICON_MD_ACCESSIBILITY_NEW, "SkinnedMeshRenderer", entity.HasComponent<scene::SkinnedMeshRenderer>() },
            { ICON_MD_FACE, "inspector_morph_targets", entity.HasComponent<scene::MorphTargetsComponent>() },
            { ICON_MD_FITNESS_CENTER, "RigidBody", entity.HasComponent<scene::RigidBodyComponent>() },
            { ICON_MD_POLYLINE, "MeshCollider", entity.HasComponent<scene::MeshColliderComponent>() },
            { ICON_MD_CROP_SQUARE, "BoxCollider", entity.HasComponent<scene::BoxColliderComponent>() },
            { ICON_MD_CIRCLE, "SphereCollider", entity.HasComponent<scene::SphereColliderComponent>() },
            { ICON_MD_BUNGALOW, "CapsuleCollider", entity.HasComponent<scene::CapsuleColliderComponent>() },
            { ICON_MD_TERRAIN, "HeightFieldCollider", entity.HasComponent<scene::HeightFieldColliderComponent>() },
            { ICON_MD_WIDGETS, "CompoundCollider", entity.HasComponent<scene::CompoundColliderComponent>() },
            { ICON_MD_STORAGE, "CylinderCollider", entity.HasComponent<scene::CylinderColliderComponent>() },
            { ICON_MD_VACCINES, "TaperedCapsuleCollider", entity.HasComponent<scene::TaperedCapsuleColliderComponent>() },
            { ICON_MD_FILTER_ALT, "TaperedCylinderCollider", entity.HasComponent<scene::TaperedCylinderColliderComponent>() },
            { ICON_MD_REMOVE, "PlaneCollider", entity.HasComponent<scene::PlaneColliderComponent>() },
            { ICON_MD_STRAIGHTEN, "DistanceJoint", entity.HasComponent<scene::DistanceJointComponent>() },
            { ICON_MD_LINK, "FixedJoint", entity.HasComponent<scene::FixedJointComponent>() },
            { ICON_MD_ADJUST, "PointJoint", entity.HasComponent<scene::PointJointComponent>() },
            { ICON_MD_TURN_RIGHT, "HingeJoint", entity.HasComponent<scene::HingeJointComponent>() },
            { ICON_MD_SWAP_HORIZ, "SliderJoint", entity.HasComponent<scene::SliderJointComponent>() },
            { ICON_MD_CHANGE_HISTORY, "ConeJoint", entity.HasComponent<scene::ConeJointComponent>() },
            { ICON_MD_SYNC_ALT, "SwingTwistJoint", entity.HasComponent<scene::SwingTwistJointComponent>() },
            { ICON_MD_OPEN_WITH, "SixDofJoint", entity.HasComponent<scene::SixDofJointComponent>() },
            { ICON_MD_ALT_ROUTE, "PathJoint", entity.HasComponent<scene::PathJointComponent>() },
            { ICON_MD_SETTINGS, "GearJoint", entity.HasComponent<scene::GearJointComponent>() },
            { ICON_MD_SETTINGS_INPUT_COMPONENT, "RackAndPinionJoint", entity.HasComponent<scene::RackAndPinionJointComponent>() },
            { ICON_MD_SWAP_VERT, "PulleyJoint", entity.HasComponent<scene::PulleyJointComponent>() },
            { ICON_MD_DIRECTIONS_CAR, "inspector_vehicle", entity.HasComponent<scene::VehicleComponent>() },
            { ICON_MD_TRIP_ORIGIN, "inspector_vehicle_wheel", entity.HasComponent<scene::VehicleWheelComponent>() },
            { ICON_MD_LINEAR_SCALE, "BridgeSegment", entity.HasComponent<scene::BridgeSegmentComponent>() },
            { ICON_MD_DIRECTIONS_WALK, "CharacterController", entity.HasComponent<scene::CharacterControllerComponent>() },
            { ICON_MD_ACCESSIBILITY, "Ragdoll", entity.HasComponent<scene::RagdollComponent>() },
            { ICON_MD_BUBBLE_CHART, "SoftBody", entity.HasComponent<scene::SoftBodyComponent>() },
            { ICON_MD_TEXTURE, "Cloth", entity.HasComponent<scene::ClothComponent>() },
            { ICON_MD_VERTICAL_ALIGN_TOP, "Buoyancy", entity.HasComponent<scene::BuoyancyComponent>() },
            { ICON_MD_WATER_DROP, "WaterVolume", entity.HasComponent<scene::WaterVolumeComponent>() },
        };

        // Material Icons and Font Awesome share private-use code points.
        // Choose this face explicitly so a light glyph cannot become a plane.
        auto *interfaceFont{ ImGui::GetFont() };
        const filesystem::Path iconFont{ GetEditorPaths().mFonts / "Icons/MaterialIcons-Regular.ttf" };
        const auto materialIcons{ imgui::ImGuiService::Get()->PushFont( iconFont ) };
        const core::f32 spacing{ ImGui::GetStyle().ItemInnerSpacing.x };
        core::f32 totalWidth{};
        for ( const auto &icon: icons ) {
            if ( icon.mPresent ) {
                const imgui::ImGuiScopedTextFont glyphFont{ icon.mUseMergedFont ? interfaceFont : nullptr };
                totalWidth += ImGui::CalcTextSize( icon.mGlyph ).x + spacing;
            }
        }

        if ( totalWidth == 0.0f ) {
            return;
        }

        const core::f32 available{ ImGui::GetContentRegionAvail().x };
        const bool useOverflow{ totalWidth - spacing > available };
        const core::f32 overflowWidth{ ImGui::CalcTextSize( ICON_MD_MORE_HORIZ ).x };
        core::f32 usedWidth{};
        core::usize next{};

        // Keep one line per entity. The overflow tooltip lists the icons clipped by the column width.
        for ( ; next < eastl::size( icons ); ++next ) {
            const auto &icon{ icons[next] };
            if ( !icon.mPresent ) {
                continue;
            }

            // Supplementary-plane cube glyphs come from the merged icon face;
            // other component icons retain the explicit Material Icons face.
            const imgui::ImGuiScopedTextFont glyphFont{ icon.mUseMergedFont ? interfaceFont : nullptr };
            const core::f32 width{ ImGui::CalcTextSize( icon.mGlyph ).x };
            if ( useOverflow && usedWidth + width + spacing + overflowWidth > available ) {
                break;
            }

            if ( usedWidth > 0.0f ) {
                ImGui::SameLine( 0.0f, spacing );
            }

            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( icon.mGlyph );
            if ( ImGui::BeginItemTooltip() ) {
                {
                    const imgui::ImGuiScopedTextFont textFont{ interfaceFont };
                    ImGui::PushStyleColor( ImGuiCol_Text, tooltipTextColor );
                    ImGui::TextUnformatted( MKT_LOC( icon.mLabel ).c_str() );
                    ImGui::PopStyleColor();
                }
                ImGui::EndTooltip();
            }

            usedWidth += width + spacing;
        }

        if ( useOverflow ) {
            if ( usedWidth > 0.0f ) {
                ImGui::SameLine( 0.0f, spacing );
            }

            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted( ICON_MD_MORE_HORIZ );
            if ( ImGui::BeginItemTooltip() ) {
                ImGui::PushStyleColor( ImGuiCol_Text, tooltipTextColor );
                {
                    const imgui::ImGuiScopedTextFont textFont{ interfaceFont };
                    ImGui::SeparatorText( MKT_LOC( "hierarchy_more_components" ).c_str() );
                }
                for ( ; next < eastl::size( icons ); ++next ) {
                    const auto &icon{ icons[next] };
                    if ( icon.mPresent ) {
                        const imgui::ImGuiScopedTextFont glyphFont{ icon.mUseMergedFont ? interfaceFont : nullptr };
                        ImGui::TextUnformatted( icon.mGlyph );
                        ImGui::SameLine();
                        const imgui::ImGuiScopedTextFont textFont{ interfaceFont };
                        ImGui::TextUnformatted( MKT_LOC( icon.mLabel ).c_str() );
                    }
                }
                ImGui::PopStyleColor();
                ImGui::EndTooltip();
            }
        }
    }

    auto HierarchyPanel::ObserveScene() -> void {
        auto *scene{ mEditorState->mActiveScene };
        const auto signal{ scene ? scene->GetHierarchySignal() : nullptr };
        // Comparing the signal also detects replacement at the same scene address.
        if ( mHierarchySignal != signal ) {
            // Entity payloads contain IDs scoped to the scene they came from.
            if ( const auto *payload{ ImGui::GetDragDropPayload() }; payload && payload->IsDataType( kEntityDragPayload ) ) {
                ImGui::ClearDragDrop();
            }

            mReparentEntity = 0;
            mReparentTarget = 0;

            mHierarchyConnection.release();
            mHierarchySignal = signal;
            mExpandedEntities.clear();
            mContextEntityID = 0;
            mRenameEntityID = 0;
            mFocusRename = false;
            mRowsDirty = mSearchDirty = true;

            if ( mHierarchySignal ) {
                mHierarchyConnection = entt::sink{ *mHierarchySignal }.connect<&HierarchyPanel::OnHierarchyChanged>( this );
            }
        }
    }

    auto HierarchyPanel::OnHierarchyChanged( bool structureChanged ) -> void {
        mSearchDirty = true;
        mRowsDirty |= structureChanged || HasActiveFilter() || mSortOrder != SortOrder::eIgnore;
    }

    auto HierarchyPanel::BeginRename( scene::Actor &entity ) -> void {
        const auto &tag{ entity.GetComponent<scene::TagComponent>() };
        mRenameEntityID = tag.GetGuid();
        mRenameBuffer.resize( eastl::max<core::usize>( 256, tag.GetTag().size() + 1 ) );
        eastl::copy( tag.GetTag().begin(), tag.GetTag().end(), mRenameBuffer.begin() );
        mRenameBuffer[tag.GetTag().size()] = '\0';
        mFocusRename = true;
        mEditorState->SelectEntity( &entity );

        // A selection made in the viewport may live beneath collapsed hierarchy nodes.
        auto parent{ mEditorState->mActiveScene->GetHierarchyParent( mRenameEntityID ) };

        while ( parent ) {
            mExpandedEntities.insert( parent );
            parent = mEditorState->mActiveScene->GetHierarchyParent( parent );
        }

        mRowsDirty = true;
    }

    auto HierarchyPanel::DrawRenameInput( scene::TagComponent &tag, const ImVec2 &position ) -> void {
        ImGui::SetCursorScreenPos( position );
        ImGui::SetNextItemWidth( eastl::max( ImGui::GetContentRegionAvail().x, 1.0f ) );

        if ( mFocusRename ) {
            ImGui::SetKeyboardFocusHere();
        }

        const auto resize{ []( ImGuiInputTextCallbackData *data ) -> int {
            auto &buffer{ *static_cast<eastl::vector<char> *>( data->UserData ) };
            buffer.resize( core::as<core::usize>( data->BufSize ) );
            data->Buf = buffer.data();
            return 0;
        } };
        constexpr ImGuiInputTextFlags flags{ ImGuiInputTextFlags_AutoSelectAll |
                                             ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackResize };
        const bool submitted{ ImGui::InputText( "##RenameEntity", mRenameBuffer.data(), mRenameBuffer.size(), flags, resize, &mRenameBuffer ) };

        if ( mFocusRename ) {
            ImGui::SetScrollHereY( 0.5f );
            mFocusRename = !ImGui::IsItemActive();
        }

        // Keep the draft local until submission or focus loss, so Escape never changes the entity.
        if ( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
            mRenameEntityID = 0;
            mFocusRename = false;
        }
        else if ( submitted || ImGui::IsItemDeactivated() ) {
            if ( mRenameBuffer[0] != '\0' && tag.GetTag() != mRenameBuffer.data() ) {
                const core::u64 id{ tag.GetGuid() };
                const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_rename" ), eastl::span<const core::u64>{ &id, 1 } };
                tag.SetTag( mRenameBuffer.data() );
            }

            mRenameEntityID = 0;
            mFocusRename = false;
        }
    }

    auto HierarchyPanel::BuildVisibleRows() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mRowsDirty ) {
            return;
        }

        mRowsDirty = false;

        auto *scene{ mEditorState->mActiveScene };

        mVisibleRows.clear();
        mPendingRows.clear();
        mVisitedEntities.clear();
        mDisplayChildren.clear();

        if ( !scene ) {
            return;
        }

        const bool filtering{ HasActiveFilter() };
        const bool filteringByType{ mTypeFilter != scene::ActorType::eCount };
        const auto sortRows{ [&]( auto first, auto last ) {
            if ( mSortOrder == SortOrder::eIgnore || last - first < 2 ) {
                return;
            }

            const bool ascending{ mSortOrder == SortOrder::eNameAscending };
            eastl::stable_sort( first, last, [&]( const VisibleRow &left, const VisibleRow &right ) {
                const auto &leftName{ scene->FindByID( left.mEntityID )->GetComponent<scene::TagComponent>().GetTag() };
                const auto &rightName{ scene->FindByID( right.mEntityID )->GetComponent<scene::TagComponent>().GetTag() };
                const auto order{ leftName.comparei( rightName ) };
                return ascending ? order < 0 : order > 0;
            } );
        } };

        // Rebuild the display order only when the hierarchy view changes.
        for ( const auto &entry: scene->GetActors() ) {
            const auto &id{ entry.first };

            if ( const auto parent{ scene->GetHierarchyParent( id ) } ) {
                mDisplayChildren[parent].push_back( id );
            }
        }

        for ( auto *root: scene->GetRootActors() ) {
            const auto id{ root->GetComponent<scene::TagComponent>().GetGuid() };

            if ( !scene->GetHierarchyParent( id ) && !mEditorState->mOpenPrefab.mSurroundings.contains( id ) ) {
                mPendingRows.push_back( { id, 0 } );
            }
        }
        if ( !filteringByType ) {
            sortRows( mPendingRows.begin(), mPendingRows.end() );
        }

        // Reverse each sibling batch for the traversal, which pops from the back.
        eastl::reverse( mPendingRows.begin(), mPendingRows.end() );

        while ( !mPendingRows.empty() ) {
            const auto row{ mPendingRows.back() };
            mPendingRows.pop_back();
            auto *entity{ scene->FindByID( row.mEntityID ) };

            if ( !entity || !mVisitedEntities.insert( row.mEntityID ).second ) {
                continue;
            }

            if ( !filtering || mSearchResults.contains( row.mEntityID ) ) {
                mVisibleRows.push_back( row );
            }
            else if ( !filteringByType ) {
                continue;
            }

            if ( filtering || mExpandedEntities.contains( row.mEntityID ) ) {
                const auto firstChild{ mPendingRows.size() };
                const core::u32 depth{ filteringByType ? 0 : row.mDepth + 1 };

                if ( const auto children{ mDisplayChildren.find( row.mEntityID ) }; children != mDisplayChildren.end() ) {
                    for ( const auto child: children->second ) {
                        mPendingRows.push_back( { child, depth } );
                    }
                }

                if ( !filteringByType ) {
                    sortRows( mPendingRows.begin() + firstChild, mPendingRows.end() );
                }

                eastl::reverse( mPendingRows.begin() + firstChild, mPendingRows.end() );
            }
        }

        if ( filteringByType ) {
            sortRows( mVisibleRows.begin(), mVisibleRows.end() );
        }

        // Keep expansion storage bounded when a large subtree is deleted.
        for ( auto it{ mExpandedEntities.begin() }; it != mExpandedEntities.end(); ) {
            if ( !scene->FindByID( *it ) ) {
                it = mExpandedEntities.erase( it );
            }
            else {
                ++it;
            }
        }
    }

    auto HierarchyPanel::AcceptEntityDrop( core::u64 targetID ) -> void {
        const auto *payload{ ImGui::AcceptDragDropPayload( kEntityDragPayload, ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) };

        if ( payload && payload->IsDelivery() && payload->Data && payload->DataSize == sizeof( core::u64 ) ) {
            mReparentEntity = *static_cast<const core::u64 *>( payload->Data );
            mReparentTarget = targetID;
        }
    }

    // How much a placed prefab has for itself, at the end of its row if there is room after its name.
    static auto DrawPrefabNote( EditorState &state, const scene::Actor &actor, const core::f32 textEnd, const core::f32 y ) -> void {
        const auto *prefab{ state.mPlacedPrefabs.Find( state, actor ) };

        if ( !prefab || ( prefab->mChanges.empty() && prefab->mBase.empty() ) || prefab->mRoot != actor.GetComponent<scene::TagComponent>().GetGuid() ) {
            return;
        }

        const auto note{ prefab->mChanges.empty() ? MKT_LOC( "hierarchy_prefab_variant" ) : string::Format( fmt::runtime( MKT_LOC( "hierarchy_prefab_changed" ).c_str() ), prefab->mChanges.size() ) };
        const auto *table{ ImGui::GetCurrentTable() };
        const core::f32 end{ table->Columns[table->CurrentColumn].WorkMaxX };
        const core::f32 start{ end - ImGui::CalcTextSize( note.c_str() ).x };

        if ( start > textEnd + ImGui::GetStyle().ItemSpacing.x * 2.0f ) {
            ImGui::GetWindowDrawList()->AddText( { start, y }, ImGui::GetColorU32( ImGuiCol_Text, 0.7f ), note.c_str() );
        }
    }

    auto HierarchyPanel::DrawNodeTree( const VisibleRow &row, float rowHeight ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        const core::u64 entityID{ row.mEntityID };

        scene::Actor *entity{ mEditorState->mActiveScene->FindByID( entityID ) };

        if ( entity == nullptr ) {
            return;
        }

        scene::TagComponent &tagComponent{ entity->GetComponent<scene::TagComponent>() };

        ImGui::PushID( static_cast<core::i32>( entityID >> 32 ) );
        ImGui::PushID( static_cast<core::i32>( entityID ) );
        ImGui::TableNextRow( ImGuiTableRowFlags_None, rowHeight );
        const bool rowSubmitted{ ImGui::TableSetColumnIndex( kNameColumn ) };

        // By its bounds: a hovered switch or list would hide the row from ImGui's own test.
        const auto *rowTable{ ImGui::GetCurrentTable() };
        const ImRect rowBounds{ rowTable->WorkRect.Min.x, rowTable->RowPosY1, rowTable->WorkRect.Max.x, rowTable->RowPosY1 + rowHeight };
        const bool rowHovered{ ImGui::IsWindowHovered() && rowBounds.Contains( ImGui::GetMousePos() ) };

        scene::Actor *currentSelection{ mEditorState->mSelectedEntity };
        const bool isGroup{ entity->HasComponent<scene::GroupComponent>() };
        const bool isPrefab{ entity->HasComponent<scene::PrefabInstanceComponent>() };

        const auto thisEntityIsSelected{ eastl::find( mEditorState->mSelectedEntityIDs.begin(),
                                             mEditorState->mSelectedEntityIDs.end(), entityID ) != mEditorState->mSelectedEntityIDs.end() };
        const bool renaming{ mRenameEntityID == entityID };
        const ImVec4 normalText{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        const bool fades{ !tagComponent.IsActive() && !thisEntityIsSelected };

        if ( thisEntityIsSelected ) {
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eAccentText ) );

            // SpanAllColumns paints one gold selection across the complete entity row.
            ImGui::PushStyleColor( ImGuiCol_Header, imgui::GetColor( imgui::ThemeColor::eAccent ) );
            ImGui::PushStyleColor( ImGuiCol_HeaderHovered, imgui::GetColor( imgui::ThemeColor::eAccent ) );
            ImGui::PushStyleColor( ImGuiCol_HeaderActive, imgui::GetColor( imgui::ThemeColor::eAccent ) );
        }

        const bool filteringByType{ mTypeFilter != scene::ActorType::eCount };
        const ImGuiTreeNodeFlags styleFlags{
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_OpenOnDoubleClick |
            ImGuiTreeNodeFlags_SpanAllColumns |
            ImGuiTreeNodeFlags_AllowOverlap |
            ImGuiTreeNodeFlags_FramePadding |
            ImGuiTreeNodeFlags_NoTreePushOnOpen |
            ( filteringByType || !mDisplayChildren.contains( entityID ) ? ImGuiTreeNodeFlags_Leaf : ImGuiTreeNodeFlags_None ) |
            ( thisEntityIsSelected ? ImGuiTreeNodeFlags_Selected : ImGuiTreeNodeFlags_None )
        };

        // Preserve the chosen code point for each entity type and encode once.
        static const eastl::string soundIcon{ imgui::GetStringFromUnicode( 57421 ) };
        static const eastl::string materialIcon{ imgui::GetStringFromUnicode( 59248 ) };
        static const eastl::string lightIcon{ imgui::GetStringFromUnicode( 58414 ) };
        static const eastl::string textIcon{ imgui::GetStringFromUnicode( 59618 ) };
        static const eastl::string cameraIcon{ imgui::GetStringFromUnicode( 58386 ) };
        static const eastl::string canvasIcon{ imgui::GetStringFromUnicode( 58295 ) };
        static const eastl::string terrainIcon{ imgui::GetStringFromUnicode( 58359 ) };

        core::cstr icon{ ICON_MDI_CUBE_OUTLINE };

        switch ( entity->GetType() ) {
            case scene::ActorType::eSound:
                icon = soundIcon.c_str();
                break;
            case scene::ActorType::eMaterial:
                icon = materialIcon.c_str();
                break;
            case scene::ActorType::eLight:
                icon = lightIcon.c_str();
                break;
            case scene::ActorType::eText:
                icon = textIcon.c_str();
                break;
            case scene::ActorType::eCanvas:
                icon = canvasIcon.c_str();
                break;
            case scene::ActorType::eMesh:
                icon = ICON_MDI_CUBE_OUTLINE;
                break;
            case scene::ActorType::eCamera:
                icon = cameraIcon.c_str();
                break;
            case scene::ActorType::eScript:
                icon = ICON_FA_CODE;
                break;
            case scene::ActorType::eWater:
                icon = ICON_FA_WATER;
                break;
            case scene::ActorType::eTerrain:
                icon = terrainIcon.c_str();
                break;
            case scene::ActorType::eEmpty:
            default:
                break;
        }

        if ( isPrefab ) {
            icon = ICON_MDI_PACKAGE_VARIANT_CLOSED;

            if ( !thisEntityIsSelected ) {
                ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::ePrefab ) );
            }
        }

        // A hidden actor's name is faint.
        ImGui::PushStyleVar( ImGuiStyleVar_Alpha, fades ? ImGui::GetStyle().Alpha * ImGui::GetStyle().DisabledAlpha : ImGui::GetStyle().Alpha );

        const auto rowPosition{ ImGui::GetCursorScreenPos() };
        const auto &style{ ImGui::GetStyle() };
        // The scene is a heading, so its actors line up with it.
        const core::f32 indentWidth{ ImGui::GetTextLineHeight() * kIndentWidth };
        const core::f32 indentation{ core::as<core::f32>( row.mDepth ) * indentWidth };
        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + indentation );
        ImGui::SetNextItemOpen( HasActiveFilter() || mExpandedEntities.contains( entityID ), ImGuiCond_Always );
        const ImVec2 labelStart{ ImGui::GetCursorScreenPos().x + ImGui::GetTreeNodeToLabelSpacing(),
            ImGui::GetCursorScreenPos().y + ImGui::GetStyle().FramePadding.y };
        const bool open{ isGroup && !isPrefab ? ImGui::TreeNodeEx( "##Entity", styleFlags, " " )
                                 : ImGui::TreeNodeEx( "##Entity", styleFlags, "%s %s", icon, renaming ? "" : tagComponent.GetTag().c_str() ) };
        const bool expanded{ open && !filteringByType };

        // The lists opened from the row use these colors too, for their own items.
        if ( thisEntityIsSelected ) {
            ImGui::PopStyleColor( 3 );
        }

        if ( isGroup && !isPrefab ) {
            const auto folder{ expanded ? ICON_FA_FOLDER_OPEN : ICON_FA_FOLDER };
            const ImVec4 color{ thisEntityIsSelected ? ImGui::GetStyleColorVec4( ImGuiCol_Text ) : imgui::GetColor( expanded ? imgui::ThemeColor::eFolder : imgui::ThemeColor::eFolderClosed ) };
            auto *draw{ ImGui::GetWindowDrawList() };
            draw->AddText( labelStart, ImGui::GetColorU32( color ), folder );

            if ( !renaming ) {
                draw->AddText( { labelStart.x + ImGui::CalcTextSize( folder ).x + 6.0f, labelStart.y },
                    ImGui::GetColorU32( ImGuiCol_Text ), tagComponent.GetTag().c_str() );
            }
        }

        if ( rowSubmitted && isPrefab && thisEntityIsSelected && !renaming ) {
            const auto textEnd{ labelStart.x + ImGui::CalcTextSize( icon ).x + ImGui::CalcTextSize( " " ).x + ImGui::CalcTextSize( tagComponent.GetTag().c_str() ).x };
            DrawPrefabNote( *mEditorState, *entity, textEnd, labelStart.y );
        }

        // A skipped table cell leaves the previous widget as ImGui's last item.
        if ( rowSubmitted ) {
            imgui::SetCursorHandOnLastItemHovered();
        }

        if ( rowSubmitted && !renaming && ImGui::BeginDragDropSource() ) {
            ImGui::SetDragDropPayload( kEntityDragPayload, &entityID, sizeof( entityID ) );

            // Restore the text color while the drag tooltip is still open.
            {
                const imgui::ImGuiScopedColor textColor{ ImGuiCol_Text, normalText };
                ImGui::TextUnformatted( tagComponent.GetTag().c_str() );
            }

            ImGui::EndDragDropSource();
        }

        if ( rowSubmitted && !renaming && ImGui::BeginDragDropTarget() ) {
            AcceptEntityDrop( entityID );
            AcceptActorAnimationDrop( *mEditorState, entityID );
            ImGui::EndDragDropTarget();
        }

        if ( rowSubmitted && !renaming && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            // Match viewport selection: a double-click selects the immediate parent.
            auto *selected{ entity };
            const auto parentID{ mEditorState->mActiveScene->GetHierarchyParent( entityID ) };

            if ( parentID && !isGroup ) {
                if ( auto *parent{ mEditorState->mActiveScene->FindByID( parentID ) } ) {
                    selected = parent;
                }
            }

            mEditorState->SelectEntity( selected );
        }
        else if ( rowSubmitted && !renaming && ImGui::IsItemClicked( ImGuiMouseButton_Left ) && !ImGui::IsItemToggledOpen() ) {
            mEditorState->SelectEntity( entity );
        }

        if ( rowSubmitted && !HasActiveFilter() && ImGui::IsItemToggledOpen() ) {
            mRowsDirty = true;

            if ( expanded ) {
                mExpandedEntities.insert( entityID );
            }
            else {
                mExpandedEntities.erase( entityID );
            }
        }

        if ( rowSubmitted && !renaming && ImGui::IsItemHovered() && ImGui::IsMouseReleased( ImGuiMouseButton_Right ) ) {
            mContextEntityID = entityID;
            mOpenEntityPopup = true;
        }

        if ( rowSubmitted && renaming ) {
            const imgui::ImGuiScopedColor textColor{ ImGuiCol_Text, normalText };
            const auto nameIcon{ isGroup && !isPrefab ? ( expanded ? ICON_FA_FOLDER_OPEN : ICON_FA_FOLDER ) : icon };
            const float gap{ isGroup && !isPrefab ? 6.0f : ImGui::CalcTextSize( " " ).x };
            DrawRenameInput( tagComponent, { labelStart.x + ImGui::CalcTextSize( nameIcon ).x + gap, rowPosition.y } );
        }

        ImGui::PopStyleVar();

        if ( isPrefab && !thisEntityIsSelected ) {
            ImGui::PopStyleColor();
        }

        DrawSwitches( *entity, rowHovered, thisEntityIsSelected );

        {
            // The lists and icons have colors of their own, also in a selected row.
            const imgui::ImGuiScopedColor textColor{ ImGuiCol_Text, normalText };
            DrawTagAndLayer( *entity, rowHovered, thisEntityIsSelected );

            if ( ImGui::TableSetColumnIndex( kComponentsColumn ) ) {
                DrawHierarchyComponentIcons( *entity, normalText );
            }
        }

        if ( thisEntityIsSelected ) {
            ImGui::PopStyleColor();
        }

        // Finish every cell before measuring the row, so adjacent guides share their endpoints.
        ImGui::TableSetColumnIndex( kNameColumn );
        const auto *table{ ImGui::GetCurrentTable() };
        auto *draw{ ImGui::GetWindowDrawList() };
        const float guideX{ rowPosition.x + style.FramePadding.x + ImGui::GetFontSize() * 0.5f };
        const auto guideColor{ imgui::GetColorU32( imgui::ThemeColor::eTreeGuide ) };
        constexpr float guideWidth{ 1.0f };

        // Pixel-aligned filled strips avoid the wider fringe of anti-aliased strokes.
        // One from the arrow of each actor above.
        for ( core::u32 depth{}; depth < row.mDepth; ++depth ) {
            const float x{ ImFloor( guideX + core::as<float>( depth ) * indentWidth ) };
            draw->AddRectFilled( { x, ImFloor( table->RowPosY1 ) },
                { x + guideWidth, ImFloor( table->RowPosY2 ) }, guideColor );
        }

        ImGui::PopID();
        ImGui::PopID();
    }

    auto HierarchyPanel::GetEditedActors( const core::u64 id ) const -> eastl::vector<core::u64> {
        const auto &selected{ mEditorState->mSelectedEntityIDs };
        eastl::vector<core::u64> ids{};

        if ( eastl::find( selected.begin(), selected.end(), id ) == selected.end() ) {
            ids.push_back( id );
            return ids;
        }

        for ( const auto candidate: selected ) {
            if ( mEditorState->mActiveScene->FindByID( candidate ) ) {
                ids.push_back( candidate );
            }
        }

        return ids;
    }

    auto HierarchyPanel::DrawSwitches( scene::Actor &entity, const bool rowHovered, const bool isSelected ) -> void {
        auto &tag{ entity.GetComponent<scene::TagComponent>() };
        const core::u64 id{ tag.GetGuid() };

        if ( ImGui::TableSetColumnIndex( kVisibilityColumn ) ) {
            const bool visible{ tag.IsActiveSelf() };
            const ImVec2 size{ ImMax( ImGui::GetContentRegionAvail().x, 1.0f ), ImGui::GetFrameHeight() };

            if ( ImGui::InvisibleButton( "Visibility", size ) ) {
                const ScopedActorEdit edit{ *mEditorState, MKT_LOC( visible ? "undo_hide" : "undo_show" ), eastl::span<const core::u64>{ &id, 1 } };
                tag.SetActive( !visible );
            }

            imgui::SetCursorHandOnLastItemHovered();

            // Every hidden actor shows its eye, a visible one only under the mouse.
            if ( !visible || rowHovered ) {
                const float idle{ isSelected ? kSelectedSwitchAlpha : kIdleSwitchAlpha };
                const imgui::ImGuiScopedStyleVar alpha{ ImGuiStyleVar_Alpha, visible ? ImGui::GetStyle().Alpha * idle : ImGui::GetStyle().Alpha };
                imgui::widget::DrawCenteredIcon( visible ? ICON_MD_VISIBILITY : ICON_MD_VISIBILITY_OFF, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
            }
        }

        if ( ImGui::TableSetColumnIndex( kStaticColumn ) ) {
            const bool isStatic{ tag.IsStatic() };

            if ( DrawTickBox( "Static", isStatic, rowHovered, isSelected ) ) {
                const auto ids{ GetEditedActors( id ) };
                const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_set_static" ), ids };

                for ( const auto actor: ids ) {
                    mEditorState->mActiveScene->FindByID( actor )->GetComponent<scene::TagComponent>().SetStatic( !isStatic );
                }
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "inspector_static_help" ).c_str() );
            imgui::SetCursorHandOnLastItemHovered();
        }

        if ( ImGui::TableSetColumnIndex( kLockedColumn ) ) {
            const bool pickable{ tag.IsPickable() };

            if ( DrawTickBox( "Locked", !pickable, rowHovered, isSelected ) ) {
                const auto ids{ CollectActorTree( *mEditorState->mActiveScene, id ) };
                const ScopedActorEdit edit{ *mEditorState, MKT_LOC( pickable ? "undo_make_unpickable" : "undo_make_pickable" ), ids };

                for ( const auto actor: ids ) {
                    mEditorState->mActiveScene->FindByID( actor )->GetComponent<scene::TagComponent>().SetPickable( !pickable );
                }
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( pickable ? "hierarchy_pickable" : "hierarchy_unpickable" ).c_str() );
            imgui::SetCursorHandOnLastItemHovered();
        }
    }

    auto HierarchyPanel::DrawTagAndLayer( scene::Actor &entity, const bool rowHovered, const bool isSelected ) -> void {
        const auto &tag{ entity.GetComponent<scene::TagComponent>() };
        const core::u64 id{ tag.GetGuid() };
        auto &scene{ *mEditorState->mActiveScene };

        if ( ImGui::TableSetColumnIndex( kLayerColumn ) ) {
            const auto layer{ tag.GetLayer() };
            const auto &name{ scene::ProjectTagsAndLayers::Get().mLayers[layer] };
            const auto preview{ name.empty() ? string::Format( "{}", layer ) : name };

            if ( BeginCellCombo( "##Layer", preview.c_str(), true, isSelected ) ) {
                if ( const auto picked{ DrawLayerChoices( layer ) } ) {
                    const auto ids{ GetEditedActors( id ) };
                    const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_set_layer" ), ids };

                    for ( const auto actor: ids ) {
                        scene.FindByID( actor )->GetComponent<scene::TagComponent>().SetLayer( *picked );
                    }
                }

                ImGui::EndCombo();
            }
        }

        if ( ImGui::TableSetColumnIndex( kTagColumn ) ) {
            const eastl::string current{ tag.GetActorTag() };

            if ( BeginCellCombo( "##Tag", current.c_str(), rowHovered, isSelected ) ) {
                if ( const auto picked{ DrawTagChoices( current ) } ) {
                    const auto ids{ GetEditedActors( id ) };
                    const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_set_tag" ), ids };

                    for ( const auto actor: ids ) {
                        scene.FindByID( actor )->GetComponent<scene::TagComponent>().SetActorTag( *picked );
                    }
                }

                ImGui::EndCombo();
            }
        }
    }

    auto HierarchyPanel::OnEntityRightClickMenu( scene::Actor *entity ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( entity == nullptr ) {
            return;
        }

        imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, 1.0f };
        imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 11.0f, 11.0f } };
        imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 12.0f, 12.0f } };

        if ( ImGui::BeginPopup( "##HierarchyEntityMenu" ) ) {
            if ( imgui::widget::MenuItem( "Save hierarchy as prefab...", nullptr, false, !mEditorState->mRuntimeActive ) ) {
                const auto filename{ string::Format( "{}.mktprefab", entity->GetComponent<TagComponent>().GetTag() ) };
                const auto path{ filesystem::SaveFileDialog( filename.c_str(), { { "Mikoto prefab", "mktprefab" } } ) };

                if ( !path.IsEmpty() ) {
                    mEditorState->mPlacedPrefabs.Save( entity->GetComponent<TagComponent>().GetGuid(), path );
                }
            }

            const auto *instance{ entity->HasComponent<PrefabInstanceComponent>() ? &entity->GetComponent<PrefabInstanceComponent>() : nullptr };
            const bool isLinked{ instance && instance->IsLinked() && instance->GetMissing().empty() && !mEditorState->mRuntimeActive };

            if ( isLinked && imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "prefab_open" ).c_str() ) ) {
                mEditorState->mOpen.mPrefab.Request( instance->GetSourcePath() );
            }

            if ( isLinked && imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "prefab_save_variant" ).c_str() ) ) {
                const auto filename{ string::Format( "{}.mktprefab", entity->GetComponent<TagComponent>().GetTag() ) };

                if ( const auto path{ filesystem::SaveFileDialog( filename.c_str(), { { "Mikoto prefab", "mktprefab" } } ) }; !path.IsEmpty() ) {
                    mEditorState->mPlacedPrefabs.SaveVariant( entity->GetComponent<TagComponent>().GetGuid(), path );
                }
            }

            if ( instance && imgui::widget::MenuItem( "Unpack prefab instance" ) ) {
                const core::u64 id{ entity->GetComponent<TagComponent>().GetGuid() };
                const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_unpack_prefab" ), eastl::span<const core::u64>{ &id, 1 } };
                entity->RemoveComponent<PrefabInstanceComponent>();
                mEditorState->mActiveScene->NotifyHierarchyChanged( false );
            }

            if ( CanBecomeAnime( *mEditorState, *entity ) && imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "hierarchy_make_anime" ).c_str() ) ) {
                MakeAnimeCharacter( *mEditorState, *entity );
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "hierarchy_rename", "Rename" ).c_str(), "F2" ) ) {
                BeginRename( *entity );
            }

            if ( !entity->HasComponent<scene::GroupComponent>() && imgui::widget::BeginMenu( imgui::widget::LocalizedLabel( "hierarchy_add_component", "Add component" ).c_str() ) ) {
                DrawAddComponentMenu( *mEditorState, entity );
                ImGui::EndMenu();
            }

            if ( imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "hierarchy_remove_object", "Remove object" ).c_str() ) ) {
                const core::u64 id{ entity->GetComponent<scene::TagComponent>().GetGuid() };
                DeleteActors( *mEditorState, eastl::span<const core::u64>{ &id, 1 } );
                ImGui::EndPopup();
                return;
            }

            const auto entityID{ entity->GetComponent<scene::TagComponent>().GetGuid() };

            if ( mEditorState->mActiveScene->GetActorGroup( entityID ) &&
                 imgui::widget::MenuItem( imgui::widget::LocalizedLabel( "hierarchy_remove_from_group" ).c_str() ) ) {
                const core::u64 id{ entityID };
                const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_remove_from_group" ), eastl::span<const core::u64>{ &id, 1 } };
                mEditorState->mActiveScene->SetActorGroup( entityID, 0 );
            }

            ImGui::Separator();
            DrawCreateMenu( entity );
            ImGui::EndPopup();
        }
    }

    auto HierarchyPanel::HasActiveFilter() const -> bool {
        return mSearchFilter.IsActive() || mTypeFilter != scene::ActorType::eCount;
    }

    auto HierarchyPanel::BuildSearchResults() -> void {
        MKT_BEGIN_PROFILER();

        if ( !mSearchDirty ) {
            return;
        }

        mSearchDirty = false;
        mSearchResults.clear();

        if ( !HasActiveFilter() || !mEditorState->mActiveScene ) {
            return;
        }

        const auto scene{ mEditorState->mActiveScene };
        const bool filteringByType{ mTypeFilter != scene::ActorType::eCount };

        for ( const auto &entry: scene->GetActors() ) {
            const auto &id{ entry.first };
            const auto &candidate{ entry.second };

            if ( ( filteringByType && candidate->GetType() != mTypeFilter ) ||
                 !mSearchFilter.PassFilter( candidate->GetComponent<scene::TagComponent>().GetTag().c_str() ) ) {
                continue;
            }

            // A type filter lists exact matches. Text search alone keeps their parent paths.
            if ( filteringByType ) {
                mSearchResults.insert( id );
                continue;
            }

            // Include the path to each match. Stop on an already visited ancestor,
            // which also protects search from malformed cyclic parent relations.
            auto entity{ candidate.get() };

            while ( entity ) {
                if ( !mSearchResults.insert( entity->GetComponent<scene::TagComponent>().GetGuid() ).second ) {
                    break;
                }

                const auto parent{ scene->GetHierarchyParent( entity->GetComponent<scene::TagComponent>().GetGuid() ) };
                entity = parent ? scene->FindByID( parent ) : nullptr;
            }
        }
    }

    auto HierarchyPanel::DrawSearchBar() -> void {
        MKT_BEGIN_PROFILER();

        const float scale{ ImGui::GetFontSize() / 17.0f };
        const float inset{ kSearchBarInset * scale };
        const auto buttonHeight{ ImGui::GetFrameHeight() };
        const ImVec2 minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, buttonHeight + 2.0f * inset };

        // One bar for all of it; what is on it has no frame of its own.
        ImGui::GetWindowDrawList()->AddRectFilled( minimum, { minimum.x + size.x, minimum.y + size.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ), kSearchBarRounding * scale );
        ImGui::SetCursorScreenPos( { minimum.x + inset, minimum.y + inset } );

        DrawSearchBarItems( size.x - 2.0f * inset );

        ImGui::SetCursorScreenPos( minimum );
        ImGui::Dummy( size );
    }

    auto HierarchyPanel::DrawSearchBarItems( const core::f32 width ) -> void {
        const imgui::ImGuiScopedColor button{ ImGuiCol_Button, ImVec4{} };
        const imgui::ImGuiScopedColor field{ ImGuiCol_FrameBg, ImVec4{} };
        const imgui::ImGuiScopedStyleVar border{ ImGuiStyleVar_FrameBorderSize, 0.0f };
        const core::f32 left{ ImGui::GetCursorPosX() };

        ImGui::BeginDisabled( !mEditorState->mActiveScene );

        if ( ImGui::Button( ICON_MD_ADD " " ICON_MD_EXPAND_MORE "##HierarchyAdd" ) ) {
            ImGui::OpenPopup( "##HierarchyAddMenu" );
        }

        ImGui::EndDisabled();

        if ( ImGui::BeginPopup( "##HierarchyAddMenu" ) ) {
            if ( mEditorState->mActiveScene ) {
                DrawCreateMenu();
            }

            ImGui::EndPopup();
        }

        ImGui::SameLine();

        const auto buttonHeight{ ImGui::GetFrameHeight() };
        const ImVec2 buttonSize{ buttonHeight, buttonHeight };
        const core::f32 spacing{ ImGui::GetStyle().ItemSpacing.x };
        const core::f32 searchWidth{ left + width - ImGui::GetCursorPosX() - 2.0f * ( buttonHeight + spacing ) };
        const auto divider{ ImGui::GetCursorScreenPos() };
        ImGui::GetWindowDrawList()->AddLine( { divider.x - spacing * 0.5f, divider.y + 2.0f },
            { divider.x - spacing * 0.5f, divider.y + buttonHeight - 2.0f }, ImGui::GetColorU32( ImGuiCol_TableBorderLight ) );

        if ( imgui::widget::SearchFilter( "##HierarchyPanelFilter", mSearchFilter, MKT_LOC( "hierarchy_search_filter" ), eastl::max( searchWidth, 1.0f ) ) ) {
            mSearchDirty = mRowsDirty = true;
        }

        ImGui::SameLine();

        if ( imgui::widget::ToggleIconButton( "HierarchyFilter", ICON_MD_FILTER_ALT, mTypeFilter != scene::ActorType::eCount, buttonSize ) ) {
            ImGui::OpenPopup( "##HierarchyFilterMenu" );
        }

        imgui::widget::TooltipText( MKT_LOC( "hierarchy_filter_entities" ) );

        if ( ImGui::BeginPopup( "##HierarchyFilterMenu" ) ) {
            auto filter{ mTypeFilter };

            if ( imgui::widget::MenuItem( MKT_LOC( "inspector_none" ).c_str(), nullptr, filter == scene::ActorType::eCount ) ) {
                filter = scene::ActorType::eCount;
            }

            if ( ImGui::BeginMenu( MKT_LOC( "hierarchy_filter_by_type" ).c_str() ) ) {
                for ( core::usize index{}; index < core::as<core::usize>( scene::ActorType::eCount ); ++index ) {
                    const auto type{ core::as<scene::ActorType>( index ) };

                    if ( imgui::widget::MenuItem( GetHierarchyTypeLabel( type ).c_str(), nullptr, filter == type ) ) {
                        filter = type;
                    }
                }

                ImGui::EndMenu();
            }

            if ( filter != mTypeFilter ) {
                mTypeFilter = filter;
                mSearchDirty = mRowsDirty = true;
            }

            ImGui::EndPopup();
        }

        ImGui::SameLine();

        if ( imgui::widget::ToggleIconButton( "HierarchySort", ICON_MD_SORT, mSortOrder != SortOrder::eIgnore, buttonSize ) ) {
            ImGui::OpenPopup( "##HierarchySortMenu" );
        }

        imgui::widget::TooltipText( MKT_LOC( "hierarchy_sort_entities" ) );

        if ( ImGui::BeginPopup( "##HierarchySortMenu" ) ) {
            const auto sortOption{ [&]( SortOrder order, core::cstr label ) {
                if ( imgui::widget::MenuItem( MKT_LOC( label ).c_str(), nullptr, mSortOrder == order ) && mSortOrder != order ) {
                    mSortOrder = order;
                    mRowsDirty = true;
                }
            } };

            sortOption( SortOrder::eIgnore, "hierarchy_sort_ignore" );
            sortOption( SortOrder::eNameAscending, "hierarchy_sort_name_ascending" );
            sortOption( SortOrder::eNameDescending, "hierarchy_sort_name_descending" );
            ImGui::EndPopup();
        }
    }

    auto HierarchyPanel::AddEntityWithModel( eastl::string_view uri, scene::Actor *root ) -> void {
        MKT_BEGIN_PROFILER();
        threading::TaskService::Get()->ExecuteWorkerTask( [this, root, path = filesystem::Path{ uri }]() -> void {
            asset::ModelLoadDescription description{
                .mFile = filesystem::FileService::Get()->LoadFile( path ),
                .mExtractTextures = true,
            };
            const asset::ModelHandle model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( description ).Get() };

            if ( model.IsEmpty() ) {
                return;
            }

            const scene::ActorCreateInfo entityCreateInfo{
                .mRoot = root,
                .mName{ description.mFile->GetName() },
                .mModel = model,
                .mEntityType = scene::ActorType::eMesh,
            };

            ( void )PushActor( *mEditorState, entityCreateInfo );
        } );
    }

    auto HierarchyPanel::AddEntityWithModel( const asset::AssetRef<asset::Model> &model, scene::Actor *root ) -> void {
        MKT_BEGIN_PROFILER();
        ( void )PushActor( *mEditorState, {
            .mRoot = root,
            .mName = eastl::string{ model.GetPath().GetStem() },
            .mModelAsset = model,
            .mEntityType = scene::ActorType::eMesh,
        } );
    }

    auto HierarchyPanel::AddEntityWithModel( scene::Actor *root ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        threading::TaskService::Get()->ExecuteWorkerTask( [this, root]() -> void {
            const std::initializer_list<filesystem::FileDialogPair> filters{
                { MKT_LOC( "hierarchy_model_files" ).c_str(), "obj,gltf,fbx,glb" },
                { MKT_LOC( "hierarchy_obj_files" ).c_str(), "obj" },
                { MKT_LOC( "hierarchy_gltf_files" ).c_str(), "gltf" },
                { MKT_LOC( "hierarchy_fbx_files" ).c_str(), "fbx" },
                { MKT_LOC( "hierarchy_glb_files" ).c_str(), "glb" }
            };

            const filesystem::Path path{ filesystem::OpenFileDialog( filters ) };

            if ( path.IsEmpty() ) {
                return;
            }

            asset::ModelLoadDescription description{
                .mFile = filesystem::FileService::Get()->LoadFile( path ),
                .mExtractTextures = true,
            };

            asset::ModelHandle model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( description ).Get() };

            if ( model.IsEmpty() ) {
                return;
            }

            const scene::ActorCreateInfo entityCreateInfo{
                .mRoot = root,
                .mName{ description.mFile->GetName() },
                .mModel = model,
                .mEntityType = scene::ActorType::eMesh,
            };

            ( void )PushActor( *mEditorState, entityCreateInfo );
        } );
    }

    auto HierarchyPanel::CreateGroup( scene::Actor *container ) -> void {
        const auto label{ MKT_LOC( "undo_create_group" ) };
        const ScopedUndoTransaction transaction{ mEditorState->mUndo, *mEditorState, label };
        const core::u64 containerID{ container ? container->GetComponent<scene::TagComponent>().GetGuid() : 0 };

        // The container's membership changes with the new group.
        eastl::optional<ScopedActorEdit> containerEdit{};

        if ( containerID != 0 ) {
            containerEdit.emplace( *mEditorState, label, eastl::span<const core::u64>{ &containerID, 1 } );
        }

        auto *group{ mEditorState->mActiveScene->CreateGroup( MKT_LOC( "hierarchy_group" ), container ) };
        containerEdit.reset();

        if ( group ) {
            RecordCreatedActor( *mEditorState, *group );
            mEditorState->SelectEntity( group );

            if ( container ) {
                mExpandedEntities.insert( container->GetComponent<scene::TagComponent>().GetGuid() );
            }

            mRowsDirty = true;
        }
    }

    auto HierarchyPanel::BlankSpacePopupMenu() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        imgui::ImGuiScopedStyleVar popupBorder{ ImGuiStyleVar_PopupBorderSize, 1.0f };
        imgui::ImGuiScopedStyleVar itemSpacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 11.0f, 11.0f } };
        imgui::ImGuiScopedStyleVar windowPadding{ ImGuiStyleVar_WindowPadding, ImVec2{ 12.0f, 12.0f } };

        constexpr ImGuiPopupFlags popupWindowFlags{
            ImGuiPopupFlags_NoOpenOverItems |
            ImGuiPopupFlags_MouseButtonRight
        };

        if ( ImGui::BeginPopupContextWindow( "##HierarchyPanel::BlankSpacePopupMenu:HierarchyMenuOptions", popupWindowFlags ) ) {
            DrawCreateMenu();
            ImGui::EndPopup();
        }
    }

    // =================================================
    // Creating actors

    auto HierarchyPanel::CreateEmpty( scene::Actor *parent ) -> void {
        ( void )PushActor( *mEditorState, {
            .mRoot = parent,
            .mName = MKT_LOC( "hierarchy_empty_name" ).c_str(),
        } );
    }

    template<typename Component>
    auto HierarchyPanel::CreateWith( const cstr nameKey, const scene::ActorType type, scene::Actor *parent ) -> void {
        auto *actor{ mEditorState->mActiveScene->CreateActor( scene::ActorCreateInfo{
            .mRoot = parent,
            .mName = MKT_LOC( nameKey ).c_str(),
            .mEntityType = type,
        } ) };

        if ( !actor ) {
            return;
        }

        ( void )scene::AddDefaultComponent<Component>( *actor );
        RecordCreatedActor( *mEditorState, *actor );
        mEditorState->SelectEntity( actor );

        if ( parent ) {
            mExpandedEntities.insert( parent->GetComponent<scene::TagComponent>().GetGuid() );
        }

        mRowsDirty = true;
    }

    auto HierarchyPanel::CreateText( const bool isInWorld, scene::Actor *parent ) -> void {
        ( void )PushActor( *mEditorState, {
            .mRoot = parent,
            .mName = MKT_LOC( "hierarchy_text" ).c_str(),
            .mEntityType = scene::ActorType::eText,
            .mIsWorldText = isInWorld,
            .mTextSize = scene::TextComponent::GetMinLetterSize(),
            .mTextSpacing = scene::TextComponent::GetMinLetterSpacing(),
            .mInitialContents = "Example",
        } );
    }

    // Two moods that only need their sounds.
    auto HierarchyPanel::CreateMusic( scene::Actor *parent ) -> void {
        auto &world{ *mEditorState->mActiveScene };
        auto *actor{ world.CreateActor( scene::ActorCreateInfo{ .mRoot = parent, .mName = MKT_LOC( "inspector_music" ).c_str() } ) };

        if ( !actor ) {
            return;
        }

        const auto &firstMood{ MKT_LOC( "music_calm" ) };
        actor->AddComponent<scene::MusicComponent>().mMood = firstMood;
        eastl::vector<u64> created{ actor->GetComponent<scene::TagComponent>().GetGuid() };
        mExpandedEntities.insert( created.front() );

        for ( const auto &name: { firstMood, MKT_LOC( "music_fight" ) } ) {
            auto *mood{ world.CreateActor( scene::ActorCreateInfo{ .mRoot = actor, .mName = name.c_str(), .mEntityType = scene::ActorType::eSound } ) };

            if ( !mood ) {
                continue;
            }

            auto &source{ scene::AddDefaultComponent<scene::AudioSourceComponent>( *mood ) };
            auto settings{ source.GetSettings() };
            settings.mLooping = true;
            settings.mSpatialized = false;
            source.SetSettings( settings );
            created.push_back( mood->GetComponent<scene::TagComponent>().GetGuid() );
        }

        RecordCreatedActors( *mEditorState, MKT_LOC( "inspector_music" ), created );
        mEditorState->SelectEntity( actor );

        if ( parent ) {
            mExpandedEntities.insert( parent->GetComponent<scene::TagComponent>().GetGuid() );
        }

        mRowsDirty = true;
    }

    // A lamp a little in front of a flat picture, where the camera looks or at its parent.
    auto HierarchyPanel::CreateFlatLight( scene::Actor *parent ) -> void {
        static constexpr f32 kDistance{ 1.5f };
        static constexpr f32 kRadius{ 8.0f };

        auto *actor{ mEditorState->mActiveScene->CreateActor( scene::ActorCreateInfo{
            .mRoot = parent,
            .mName = MKT_LOC( "hierarchy_2d_light" ).c_str(),
            .mEntityType = scene::ActorType::eLight,
            .mLightType = graphics::LightType::ePoint,
        } ) };

        if ( !actor ) {
            return;
        }

        const auto *camera{ mEditorState->mActiveCamera };
        const auto place{ !parent && camera ? mEditorState->mActiveScene->GetOrigin() + double3{ camera->GetPosition() } : double3{} };
        actor->GetComponent<scene::TransformComponent>().SetTranslation( { place.x, place.y, kDistance } );

        auto &light{ actor->GetComponent<scene::LightComponent>().Get<graphics::PointLight>() };
        light.SetRadius( kRadius );
        light.SetIsShadowCaster( true );

        RecordCreatedActor( *mEditorState, *actor );
        mEditorState->SelectEntity( actor );
        mRowsDirty = true;
    }

    auto HierarchyPanel::DrawObjectMenu( scene::Actor *parent ) -> void {
        struct Shape {
            cstr mNameKey{};
            PrefabModelType mModel{};
        };

        static constexpr eastl::array kShapes{
            Shape{ "hierarchy_cube", PrefabModelType::eCube },
            Shape{ "hierarchy_sphere", PrefabModelType::eSphere },
            Shape{ "hierarchy_cylinder", PrefabModelType::eCylinder },
            Shape{ "hierarchy_cone", PrefabModelType::eCone },
        };

        if ( !widget::BeginMenu( widget::LocalizedLabel( "hierarchy_3d_object" ).c_str() ) ) {
            return;
        }

        for ( const auto &shape: kShapes ) {
            if ( widget::MenuItem( widget::LocalizedLabel( shape.mNameKey ).c_str() ) ) {
                AddEntityWithModel( mEditorState->GetPrefabReference( shape.mModel ), parent );
            }
        }

        ImGui::Separator();

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_text_3d" ).c_str() ) ) {
            CreateText( true, parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_terrain" ).c_str() ) ) {
            mRowsDirty |= CreateTerrain( *mEditorState, parent ) != nullptr;
        }

        ImGui::EndMenu();
    }

    auto HierarchyPanel::DrawLightMenu( scene::Actor *parent ) -> void {
        struct Light {
            cstr mNameKey{};
            graphics::LightType mType{};
        };

        static constexpr eastl::array kLights{
            Light{ "hierarchy_directional_light", graphics::LightType::eDirectional },
            Light{ "hierarchy_point_light", graphics::LightType::ePoint },
            Light{ "hierarchy_spot_light", graphics::LightType::eSpot },
            Light{ "hierarchy_area_light", graphics::LightType::eAreaLight },
            Light{ "hierarchy_sky_light", graphics::LightType::eSkyLight },
        };

        if ( !widget::BeginMenu( widget::LocalizedLabel( "editor_layer_light" ).c_str() ) ) {
            return;
        }

        for ( const auto &light: kLights ) {
            if ( widget::MenuItem( widget::LocalizedLabel( light.mNameKey ).c_str() ) ) {
                ( void )PushActor( *mEditorState, {
                    .mRoot = parent,
                    .mName = MKT_LOC( light.mNameKey ).c_str(),
                    .mEntityType = scene::ActorType::eLight,
                    .mLightType = light.mType,
                } );
            }
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_2d_light" ).c_str() ) ) {
            CreateFlatLight( parent );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "hierarchy_2d_light_help" ).c_str() );
        ImGui::EndMenu();
    }

    auto HierarchyPanel::DrawSimulationMenu( scene::Actor *parent ) -> void {
        if ( !widget::BeginMenu( widget::LocalizedLabel( "hierarchy_simulation" ).c_str() ) ) {
            return;
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_simulation_particles" ).c_str() ) ) {
            CreateWith<particles::ParticleSimulatorComponent>( "hierarchy_simulation_particles", scene::ActorType::eEmpty, parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_simulation_water" ).c_str() ) ) {
            ( void )PushActor( *mEditorState, {
                .mRoot = parent,
                .mName = MKT_LOC( "hierarchy_simulation_water" ).c_str(),
                .mEntityType = scene::ActorType::eWater,
            } );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "inspector_river" ).c_str() ) ) {
            CreateWith<scene::RiverComponent>( "inspector_river", scene::ActorType::eEmpty, parent );
        }

        ImGui::EndMenu();
    }

    auto HierarchyPanel::DrawAudioMenu( scene::Actor *parent ) -> void {
        if ( !widget::BeginMenu( widget::LocalizedLabel( "hierarchy_audio" ).c_str() ) ) {
            return;
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_audio_source" ).c_str() ) ) {
            CreateWith<scene::AudioSourceComponent>( "hierarchy_audio_source", scene::ActorType::eSound, parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_audio_listener" ).c_str() ) ) {
            CreateWith<scene::AudioListenerComponent>( "hierarchy_audio_listener", scene::ActorType::eSound, parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "inspector_music" ).c_str() ) ) {
            CreateMusic( parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "inspector_echo_area" ).c_str() ) ) {
            CreateWith<scene::EchoAreaComponent>( "inspector_echo_area", scene::ActorType::eEmpty, parent );
        }

        ImGui::EndMenu();
    }

    auto HierarchyPanel::DrawInterfaceMenu( scene::Actor *parent ) -> void {
        if ( !widget::BeginMenu( widget::LocalizedLabel( "hierarchy_interface" ).c_str() ) ) {
            return;
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_canvas" ).c_str() ) ) {
            ( void )PushActor( *mEditorState, {
                .mRoot = parent,
                .mName = MKT_LOC( "hierarchy_canvas" ).c_str(),
                .mEntityType = scene::ActorType::eCanvas,
            } );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_text" ).c_str() ) ) {
            CreateText( false, parent );
        }

        using CreateTemplate = auto ( * )( EditorState &, scene::Actor * ) -> scene::Actor *;

        struct Template {
            cstr mNameKey{};
            cstr mHelpKey{};
            CreateTemplate mCreate{};
        };

        static constexpr Template kTemplates[]{
            { "hierarchy_controls_menu", "hierarchy_controls_menu_help", &CreateControlsMenu },
            { "hierarchy_corner_map", "hierarchy_corner_map_help", &CreateCornerMap },
        };

        ImGui::Separator();

        for ( const auto &[nameKey, helpKey, create]: kTemplates ) {
            if ( widget::MenuItem( widget::LocalizedLabel( nameKey ).c_str() ) ) {
                try {
                    if ( create( *mEditorState, parent ) ) {
                        mNextScriptRefresh = 0;
                        mRowsDirty = true;
                    }
                } catch ( const std::exception &error ) {
                    engine::RuntimeConsole::Get()->Error( error.what() );
                }
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( helpKey ).c_str() );
        }

        ImGui::EndMenu();
    }

    auto HierarchyPanel::DrawCreateMenu( scene::Actor *parent ) -> void {
        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_empty_object" ).c_str() ) ) {
            CreateEmpty( parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_create_group" ).c_str() ) ) {
            CreateGroup( parent );
        }

        ImGui::Separator();
        DrawObjectMenu( parent );
        DrawLightMenu( parent );
        DrawSimulationMenu( parent );
        DrawAudioMenu( parent );
        DrawInterfaceMenu( parent );

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_camera" ).c_str() ) ) {
            CreateWith<scene::CameraComponent>( "hierarchy_camera", scene::ActorType::eCamera, parent );
        }

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_video" ).c_str() ) ) {
            CreateWith<scene::VideoComponent>( "hierarchy_video", scene::ActorType::eEmpty, parent );
        }

        ImGui::Separator();

        if ( widget::MenuItem( widget::LocalizedLabel( "hierarchy_load_model" ).c_str() ) ) {
            AddEntityWithModel( parent );
        }
    }

    HierarchyPanel::HierarchyPanel( const HierarchyPanelCreateInfo &createInfo )
        : Panel{ "Hierarchy", "Panel", createInfo.mGroup, createInfo.mIsToggleable },
          mEditorState{ createInfo.mState },
          mScriptEditor{ *createInfo.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_MERGE, mPanelName );
    }

    auto HierarchyPanel::GetScriptEditor() -> ScriptEditor & {
        return mScriptEditor;
    }

    auto HierarchyPanel::RefreshProjectScripts() -> void {
        // Every language's scripts folder is under Assets/Scripts ( ProjectScripts ).
        const filesystem::Path directory{ scripting::ProjectScripts::GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / "Scripts" };

        if ( mScriptDirectory != directory ) {
            mScriptDirectory = directory;
            mScriptRequests.clear();
            mProjectScripts.clear();
            mScriptEditor.CloseAll();
            mNextScriptRefresh = 0;
        }

        if ( ImGui::GetTime() < mNextScriptRefresh ) {
            return;
        }

        mNextScriptRefresh = ImGui::GetTime() + 1.0;
        mProjectScripts.clear();
        mScriptListError.clear();

        try {
            const auto root{ directory.GetPathTyped<std::filesystem::path>() };

            if ( !std::filesystem::exists( root ) ) {
                return;
            }

            for ( auto it{ std::filesystem::recursive_directory_iterator{ root } }; it != std::filesystem::recursive_directory_iterator{}; ++it ) {
                if ( it->is_directory() ) {
                    const auto name{ it->path().filename() };

                    if ( name == "bin" || name == "obj" || filesystem::CacheDirectories::IsReserved( name ) || name == ".git" ) {
                        it.disable_recursion_pending();
                    }

                    continue;
                }

                if ( !it->is_regular_file() ) {
                    continue;
                }

                const filesystem::Path path{ it->path() };
                const auto extension{ path.GetNormalizedExtension() };

                if ( scripting::ProjectScripts::IsLuaExtension( extension ) || extension == "cs" || extension == "cpp" || extension == "hh" ) {
                    mProjectScripts.push_back( path.GetAbsolute() );
                }
            }

            eastl::sort( mProjectScripts.begin(), mProjectScripts.end() );
            // Drop cached requests for deleted or renamed sources.
            for ( auto it{ mScriptRequests.begin() }; it != mScriptRequests.end(); ) {
                if ( !eastl::binary_search( mProjectScripts.begin(), mProjectScripts.end(), it->first ) ) {
                    it = mScriptRequests.erase( it );
                }
                else {
                    ++it;
                }
            }
        } catch ( const std::exception &error ) {
            mScriptListError = error.what();
        }
    }

    auto HierarchyPanel::DrawScripts() -> void {
        imgui::UnindentScoped unindent{};

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "inspector_create_script", "Create script" ).c_str() ) ) {
            ImGui::OpenPopup( "CreateProjectScript" );
        }

        // The project's scripts in the editor chosen in Preferences ( VS Code by default ): Visual
        // Studio opens the solution, VS Code its folder, so every language's scripts are there.
        ImGui::SameLine();
        ImGui::BeginDisabled( mEditorState->mScriptSolution.IsEmpty() );

        if ( ImGui::Button( imgui::widget::LocalizedLabel( "preferences_open_script_project" ).c_str() ) &&
             !filesystem::OpenInTextEditor( mEditorState->mScriptSolution, mEditorState->mExternalEditor ) ) {
            engine::RuntimeConsole::Get()->Error( MKT_LOC( "preferences_script_project_open_failed" ).c_str() );
        }

        ImGui::EndDisabled();

        if ( ImGui::BeginPopup( "CreateProjectScript" ) ) {
            constexpr scripting::ScriptLanguage languages[]{ scripting::ScriptLanguage::eNative, scripting::ScriptLanguage::eLua, scripting::ScriptLanguage::eCSharp };
            const char *labels[]{ "Native (C++)", "Lua", "C# (.NET)" };

            for ( int index{}; index < 3; ++index ) {
                if ( ImGui::MenuItem( labels[index] ) ) {
                    try {
                        const auto path{ scripting::ScriptingService::Get()->CreateScript( languages[index] ) };

                        if ( !path.IsEmpty() ) {
                            mNextScriptRefresh = 0;
                            RefreshProjectScripts();
                            mScriptEditor.Open( path );
                        }
                    } catch ( const std::exception &error ) {
                        engine::RuntimeConsole::Get()->Error( error.what() );
                    }
                }
            }

            ImGui::EndPopup();
        }

        RefreshProjectScripts();
        const auto &paths{ mProjectScripts };

        if ( !mScriptListError.empty() ) {
            ImGui::TextWrapped( "%s", mScriptListError.c_str() );
        }

        bool shown{};
        constexpr ImGuiTableFlags tableFlags{ ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV };

        if ( !ImGui::BeginTable( "HierarchyScriptsTable", 3, tableFlags ) ) {
            return;
        }

        ImGui::TableSetupColumn( MKT_LOC( "hierarchy_name" ).c_str(), ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide );
        ImGui::TableSetupColumn( MKT_LOC( "hierarchy_language" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetTextLineHeight() * 4.0f );
        ImGui::TableSetupColumn( MKT_LOC( "hierarchy_status" ).c_str(), ImGuiTableColumnFlags_WidthFixed, ImGui::GetTextLineHeight() * 5.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, ImVec2{ 6.0f, 4.0f } );
        ImGui::TableHeadersRow();
        ImGui::PopStyleVar();

        for ( const auto &value: paths ) {
            if ( !mSearchFilter.PassFilter( value.c_str() ) ) {
                continue;
            }

            shown = true;
            const filesystem::Path path{ value };
            const bool sourceFile{ scripting::ProjectScripts::IsLuaExtension( path.GetNormalizedExtension() ) || path.GetNormalizedExtension() == "cs" || path.GetNormalizedExtension() == "cpp" };

            if ( sourceFile && mScriptRequests[value].GetState() == asset::AssetState::eUnloaded ) {
                mScriptRequests[value] = asset::AssetRegistryService::Get()->Load<asset::ScriptSource>( asset::ScriptLoadDescription{ .mPath = path } );
            }

            const auto state{ sourceFile ? mScriptRequests[value].GetState() : asset::AssetState::eFailed };
            const eastl::string name{ path.GetFilename() };
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex( 0 );
            ImGui::PushID( value.c_str() );
            const bool selected{ mScriptEditor.IsShowing( path ) };

            if ( ImGui::Selectable( name.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick ) &&
                 ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                mScriptEditor.Open( path );
            }

            // The game may stop in it.
            if ( !scripting::LuaDebugger::Get().GetBreakpoints( path.GetAbsolute().c_str() ).empty() ) {
                const auto end{ ImGui::GetItemRectMax() };
                const f32 radius{ kBreakpointDot * ImGui::GetTextLineHeight() };
                const ImVec2 dot{ end.x - 2.0f * radius, 0.5f * ( ImGui::GetItemRectMin().y + end.y ) };
                ImGui::GetWindowDrawList()->AddCircleFilled( dot, radius, imgui::GetColorU32( imgui::ThemeColor::eError ) );
            }

            if ( ImGui::BeginPopupContextItem( "ScriptRowMenu" ) ) {
                if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "content_browser_open_in_script_editor" ).c_str(), nullptr, false, sourceFile ) ) {
                    ( void )filesystem::OpenInTextEditor( path, mEditorState->mExternalEditor );
                }

                ImGui::EndPopup();
            }

            if ( state == asset::AssetState::eReady && ImGui::BeginDragDropSource() ) {
                ImGui::SetDragDropPayload( "MIKOTO_SCRIPT_SOURCE", value.c_str(), value.size() + 1 );
                ImGui::TextUnformatted( name.c_str() );
                ImGui::EndDragDropSource();
            }

            if ( ImGui::IsItemHovered() ) {
                mikoto::imgui::widget::ItemTooltip( "%s", value.c_str() );
            }

            ImGui::TableSetColumnIndex( 1 );
            ImGui::TextUnformatted( imgui::TextEditor::GetLanguageName( ScriptEditor::GetLanguage( path ) ) );
            ImGui::TableSetColumnIndex( 2 );

            if ( sourceFile && state == asset::AssetState::eFailed ) {
                if ( ImGui::SmallButton( imgui::widget::LocalizedLabel( "hierarchy_retry", "Retry" ).c_str() ) ) {
                    asset::AssetRegistryService::Get()->ReloadScriptSource( path );
                    mScriptRequests[value] = asset::AssetRegistryService::Get()->Load<asset::ScriptSource>( asset::ScriptLoadDescription{ .mPath = path } );
                }

                if ( ImGui::IsItemHovered() ) {
                    mikoto::imgui::widget::ItemTooltip( "%s", mScriptRequests[value].GetError().c_str() );
                }
            }
            else if ( sourceFile && state != asset::AssetState::eReady ) {
                ImGui::TextDisabled( "%s", state == asset::AssetState::eQueued ? MKT_LOC( "hierarchy_queued" ).c_str() : MKT_LOC( "hierarchy_loading" ).c_str() );
            }
            else {
                // A header has nothing to load.
                ImGui::TextDisabled( "%s", MKT_LOC( "hierarchy_ready" ).c_str() );
            }

            ImGui::PopID();
        }

        ImGui::EndTable();

        if ( !shown ) {
            ImGui::TextDisabled( "%s", paths.empty() ? MKT_LOC( "hierarchy_no_scripts_in_this_project" ).c_str() : MKT_LOC( "hierarchy_no_matching_scripts" ).c_str() );
        }
    }

    auto HierarchyPanel::DrawSceneHierarchy() -> void {
        constexpr ImGuiTableFlags tableFlags{ ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX };

        if ( auto &prefab{ mEditorState->mOpenPrefab }; prefab.IsOpen() ) {
            const ImVec2 size{ ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() };

            if ( imgui::widget::IconLabelButton( "##LeavePrefab", ICON_MD_ARROW_BACK, GetLeavePrefabLabel( *mEditorState ), false, size ) ) {
                prefab.mWantsBack = true;
            }

            ImGui::Spacing();
        }

        const float available{ ImGui::GetContentRegionAvail().x };

        if ( !ImGui::BeginTable( "HierarchyActors", kColumnCount, tableFlags ) ) {
            return;
        }

        const float scale{ ImGui::GetFontSize() / 17.0f };
        const float rounding{ 2.0f * scale };
        const float lineHeight{ ImGui::GetTextLineHeight() };

        // Behind the whole row, in place of the color of every other row.
        const auto drawFrame{ []( ImU32 color, float radius ) {
            ImGui::TableSetColumnIndex( 0 );
            ImGui::TableSetBgColor( ImGuiTableBgTarget_RowBg0, 0 );
            const auto *table{ ImGui::GetCurrentTable() };
            ImGui::TablePushBackgroundChannel();
            ImGui::GetWindowDrawList()->AddRectFilled( { table->WorkRect.Min.x, table->RowPosY1 }, { table->WorkRect.Max.x, table->RowPosY2 }, color, radius );
            ImGui::TablePopBackgroundChannel();
        } };

        const auto columns{ SetupColumns( available ) };

        {
            const imgui::ImGuiScopedStyleVar headerPadding{ ImGuiStyleVar_CellPadding, ImVec2{ 6.0f * scale, 7.0f * scale } };
            ImGui::TableNextRow( ImGuiTableRowFlags_Headers, lineHeight + 14.0f * scale );
            drawFrame( ImGui::GetColorU32( ImGuiCol_TableHeaderBg ), rounding );

            for ( int column{}; column < kColumnCount; ++column ) {
                if ( !ImGui::TableSetColumnIndex( column ) ) {
                    continue;
                }

                // An icon stands for a narrow column, whose name is in the headings' menu.
                const bool isSwitch{ column == kStaticColumn || column == kLockedColumn };
                const core::cstr name{ ImGui::TableGetColumnName( column ) };
                const core::cstr label{ column == kVisibilityColumn        ? ICON_MD_VISIBILITY
                                        : !isSwitch || columns.mShowsWords ? name
                                        : column == kStaticColumn          ? ICON_MDI_PIN
                                                                           : ICON_MD_LOCK };

                if ( column == kVisibilityColumn || isSwitch ) {
                    const float offset{ ( ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize( label ).x ) * 0.5f };
                    ImGui::SetCursorPosX( ImGui::GetCursorPosX() + eastl::max( offset, 0.0f ) );
                }

                ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
                ImGui::TableHeader( label );
                ImGui::PopStyleColor();

                if ( isSwitch ) {
                    imgui::widget::ItemTooltip( "%s\n%s", name, MKT_LOC( column == kStaticColumn ? "inspector_static_help" : "hierarchy_locked_help" ).c_str() );
                }

                // Keep hover inside the outer corners instead of letting a square cell fill leak out.
                ImGui::TableSetBgColor( ImGuiTableBgTarget_CellBg, 0 );

                if ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
                    const auto *table{ ImGui::GetCurrentTable() };
                    const auto bounds{ ImGui::TableGetCellBgRect( table, column ) };

                    const bool first{ column == table->LeftMostEnabledColumn };
                    const bool last{ column == table->RightMostEnabledColumn };

                    const auto corners{ first ? ImDrawFlags_RoundCornersLeft : last ? ImDrawFlags_RoundCornersRight
                                                                                    : ImDrawFlags_RoundCornersNone };
                    ImGui::TablePushBackgroundChannel();
                    ImGui::GetWindowDrawList()->AddRectFilled( bounds.Min, bounds.Max,
                        ImGui::GetColorU32( ImGui::IsItemActive() ? ImGuiCol_HeaderActive : ImGuiCol_HeaderHovered ), rounding, corners );
                    ImGui::TablePopBackgroundChannel();
                }
            }

            ImGui::TablePushBackgroundChannel();
            const auto *table{ ImGui::GetCurrentTable() };

            for ( int column{ 1 }; column < kColumnCount; ++column ) {
                if ( !table->Columns[column].IsEnabled ) {
                    continue;
                }

                ImGui::GetWindowDrawList()->AddLine( { table->Columns[column].MinX, table->RowPosY1 },
                    { table->Columns[column].MinX, table->RowPosY2 }, ImGui::GetColorU32( ImGuiCol_TableBorderLight ) );
            }

            ImGui::TablePopBackgroundChannel();
        }

        {
            const imgui::ImGuiScopedStyleVar gapPadding{ ImGuiStyleVar_CellPadding, ImVec2{ 0, 0 } };
            ImGui::TableNextRow( ImGuiTableRowFlags_None, 3.0f * scale );
            drawFrame( ImGui::GetColorU32( ImGuiCol_WindowBg ), 0.0f );
        }

        ImGui::TableNextRow( ImGuiTableRowFlags_None, ImGui::GetFrameHeight() + 2.0f * ImGui::GetStyle().CellPadding.y );
        const auto *table{ ImGui::GetCurrentTable() };
        const ImRect rootBounds{ table->WorkRect.Min.x, table->RowPosY1, table->WorkRect.Max.x, table->RowPosY2 };
        const bool rootHovered{ ImGui::IsWindowHovered() && rootBounds.Contains( ImGui::GetMousePos() ) };
        drawFrame( GetBarColor( ImGuiCol_MenuBarBg, rootHovered ), rounding );
        const bool rootSubmitted{ ImGui::TableSetColumnIndex( kNameColumn ) };

        if ( HasActiveFilter() || mRenameEntityID ) {
            ImGui::SetNextItemOpen( true, ImGuiCond_Always );
        }

        // Saved scenes follow their file identity, including files created from the starter template.
        const auto &openPrefab{ mEditorState->mOpenPrefab };
        const eastl::string_view sceneName{ mEditorState->mActiveScenePath.IsEmpty() ? mEditorState->mActiveScene->GetName() : mEditorState->mActiveScenePath.GetStem() };
        const auto name{ openPrefab.IsOpen() ? eastl::string_view{ openPrefab.mName } : sceneName };
        constexpr ImGuiTreeNodeFlags sceneFlags{
            ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
            ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_SpanAllColumns |
            ImGuiTreeNodeFlags_LabelSpanAllColumns | ImGuiTreeNodeFlags_NoTreePushOnOpen
        };

        ImGui::PushStyleColor( ImGuiCol_HeaderHovered, ImVec4{} );
        ImGui::PushStyleColor( ImGuiCol_HeaderActive, ImVec4{} );

        static const eastl::string icon{ imgui::GetStringFromUnicode( 59248 ) };
        const bool expanded{ ImGui::TreeNodeEx( "##ActiveScene", sceneFlags,
            "%s %.*s", openPrefab.IsOpen() ? ICON_MDI_PACKAGE_VARIANT_CLOSED : icon.c_str(), core::as<int>( name.size() ), name.data() ) };
        ImGui::PopStyleColor( 2 );

        if ( rootSubmitted ) {
            imgui::SetCursorHandOnLastItemHovered();

            if ( ImGui::BeginDragDropTarget() ) {
                AcceptEntityDrop( 0 );
                ImGui::EndDragDropTarget();
            }
        }

        if ( expanded ) {
            const imgui::ImGuiScopedStyleVar cellPadding{
                ImGuiStyleVar_CellPadding, ImVec2{ ImGui::GetStyle().CellPadding.x, 1.0f * scale }
            };
            BuildVisibleRows();
            // Reserve the same pixel-aligned height in the table and clipper. The switches
            // inherit the tree's text baseline, which adds to their otherwise unpadded height.
            const auto &style{ ImGui::GetStyle() };
            const float rowHeight{ ImCeil( ImGui::GetFrameHeight() + style.FramePadding.y + style.CellPadding.y * 2.0f ) };
            ImGuiListClipper clipper{};
            clipper.Begin( core::as<int>( mVisibleRows.size() ), rowHeight );

            if ( mRenameEntityID ) {
                // Keep the edit submitted even when its row scrolls outside the visible range.
                for ( core::usize index{}; index < mVisibleRows.size(); ++index ) {
                    if ( mVisibleRows[index].mEntityID == mRenameEntityID ) {
                        clipper.IncludeItemByIndex( core::as<int>( index ) );
                        break;
                    }
                }
            }
            while ( clipper.Step() ) {
                for ( int index{ clipper.DisplayStart }; index < clipper.DisplayEnd; ++index ) {
                    DrawNodeTree( mVisibleRows[index], rowHeight );
                }
            }
        }
        else {
            mRenameEntityID = 0;
            mFocusRename = false;
        }

        ImGui::EndTable();
    }

    auto HierarchyPanel::DrawScriptEditor() -> void {
        if ( const auto renamed{ mEditorState->mOpen.mScriptRename.Take() } ) {
            mScriptEditor.FollowRename( *renamed );
        }

        if ( const auto requested{ mEditorState->mOpen.mScript.Take() } ) {
            mScriptEditor.Open( *requested );
        }

        if ( const auto requested{ mEditorState->mOpen.mScriptLine.Take() } ) {
            mScriptEditor.ShowLine( requested->mScript, requested->mLine );
        }

        mScriptEditor.Draw();
    }

    auto HierarchyPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        ObserveScene();

        if ( !mPanelIsVisible ) {
            mRenameEntityID = 0;
            mFocusRename = false;
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            mRenameEntityID = 0;
            mFocusRename = false;
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered();
        mPanelIsFocused = ImGui::IsWindowFocused();

        const float scale{ ImGui::GetFontSize() / 17.0f };
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{ 6.0f * scale, ImGui::GetStyle().FramePadding.y } );
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, ImVec2{ 6.0f * scale, 3.0f * scale } );

        DrawSearchBar();
        BuildSearchResults();

        if ( mRenameEntityID && ( !mEditorState->mActiveScene || !mEditorState->mActiveScene->FindByID( mRenameEntityID ) ||
                                    ( HasActiveFilter() && !mSearchResults.contains( mRenameEntityID ) ) ) ) {
            mRenameEntityID = 0;
            mFocusRename = false;
        }

        if ( mPanelIsFocused && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
             ImGui::IsKeyPressed( ImGuiKey_F2, false ) && mEditorState->mSelectedEntity ) {
            const auto id{ mEditorState->mSelectedEntity->GetComponent<scene::TagComponent>().GetGuid() };

            if ( !HasActiveFilter() || mSearchResults.contains( id ) ) {
                BeginRename( *mEditorState->mSelectedEntity );
            }
        }

        if ( DrawSectionHeading( imgui::widget::LocalizedLabel( "hierarchy_scripts", "Scripts" ).c_str() ) ) {
            imgui::SetCursorHandOnLastItemHovered();
            DrawScripts();
            ImGui::TreePop();
        }
        // If node is not opened
        imgui::SetCursorHandOnLastItemHovered();

        if ( mEditorState->mActiveScene ) {
            DrawSceneHierarchy();
        }

        if ( mEditorState->mActiveScene ) {
            if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() ) {
                mEditorState->SelectEntity( nullptr );
            }

            // Keep the drop ID stable as rows expand or the panel resizes.
            const ImVec2 dropSize{ ImGui::GetContentRegionAvail() };
            const ImVec2 dropStart{ ImGui::GetCursorScreenPos() };
            const ImRect dropArea{ dropStart, { dropStart.x + dropSize.x, dropStart.y + dropSize.y } };

            if ( dropSize.x > 0.0f && dropSize.y > 0.0f &&
                 ImGui::BeginDragDropTargetCustom( dropArea, ImGui::GetID( "##HierarchyRootDrop" ) ) ) {
                AcceptEntityDrop( 0 );
                ImGui::EndDragDropTarget();
            }

            if ( mReparentEntity ) {
                auto *scene{ mEditorState->mActiveScene };

                const bool ungrouping{ !mReparentTarget && scene->GetActorGroup( mReparentEntity ) != 0 };
                {
                    const core::u64 id{ mReparentEntity };
                    const ScopedActorEdit edit{ *mEditorState, MKT_LOC( "undo_reparent" ), eastl::span<const core::u64>{ &id, 1 } };
                    scene->MoveActorInHierarchy( mReparentEntity, mReparentTarget );
                }
                const bool moved{ scene->FindByID( mReparentEntity ) &&
                    ( ungrouping ? scene->GetActorGroup( mReparentEntity ) == 0 :
                                   scene->GetHierarchyParent( mReparentEntity ) == mReparentTarget ) };

                if ( moved ) {
                    if ( mReparentTarget ) {
                        mExpandedEntities.insert( mReparentTarget );
                    }
                }
                else {
                    engine::RuntimeConsole::Get()->Warning( MKT_LOC( "hierarchy_move_rejected" ) );
                }

                mReparentEntity = 0;
                mReparentTarget = 0;
            }

            BlankSpacePopupMenu();

            // Submit the popup outside clipped rows so it remains usable if
            // its owning row scrolls out of view while the menu is open.
            if ( mOpenEntityPopup ) {
                ImGui::OpenPopup( "##HierarchyEntityMenu" );
                mOpenEntityPopup = false;
            }

            OnEntityRightClickMenu( mEditorState->mActiveScene->FindByID( mContextEntityID ) );
        }

        ImGui::PopStyleVar( 2 );
        ImGui::End();
    }
}// namespace mikoto::editor
