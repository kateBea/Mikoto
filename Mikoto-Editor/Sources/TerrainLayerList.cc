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

#include <cstdio>

#include <EASTL/algorithm.h>

#include <imgui.h>

#include <glm/glm.hpp>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>
#include <Application/TerrainBrushInspector.hh>
#include <Application/TerrainLayerList.hh>
#include <Application/TerrainPaths.hh>
#include <Application/TerrainProperties.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using renderer::TerrainEditLayer;
    using renderer::TerrainEditLayerKind;

    // The strength field of a row, in font sizes.
    static constexpr f32 kOpacityWidth{ 4.0f };

    // The longest an erosion layer may run, in seconds of rain or sliding.
    static constexpr f32 kLongestErosion{ 60.0f };

    // How strongly a row's icon shows while it says nothing special: hidden, or not locked.
    static constexpr f32 kQuietIconAlpha{ 0.45f };

    // A path with a depth is a river's bed or a ditch, one without a road.
    static auto GetLayerIcon( const TerrainEditLayer &layer ) -> core::cstr {
        switch ( layer.mKind ) {
            case TerrainEditLayerKind::ePath: return layer.mDepth > 0.0f ? ICON_MD_WAVES : ICON_MD_ROUTE;
            case TerrainEditLayerKind::eErosion: return ICON_MD_WATER_DROP;
            default: return ICON_MD_BRUSH;
        }
    }

    // A switch of a row: an icon without a button's frame, faded while it is quiet.
    static auto DrawRowSwitch( const core::cstr id, const core::cstr icon, const bool isQuiet, const ImVec2 size ) -> bool {
        const auto &style{ ImGui::GetStyle() };

        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
        ImGui::PushStyleVar( ImGuiStyleVar_Alpha, isQuiet ? style.Alpha * kQuietIconAlpha : style.Alpha );
        const bool wasClicked{ imgui::widget::IconButton( id, icon, size ) };
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        imgui::SetCursorHandOnLastItemHovered();

        return wasClicked;
    }

    static auto HasErosion( const eastl::vector<TerrainEditLayer> &layers ) -> bool {
        return eastl::any_of( layers.begin(), layers.end(), []( const TerrainEditLayer &layer ) {
            return layer.mKind == TerrainEditLayerKind::eErosion && layer.mIsVisible;
        } );
    }

    auto TerrainLayerList::SetLayers( EditorState &state, scene::Actor &terrain, Layers layers ) -> void {
        auto &landscape{ terrain.GetComponent<scene::LandscapeComponent>() };

        if ( !layers.empty() ) {
            landscape.SetEditLayers( eastl::move( layers ) );
            ComposeTerrain( *state.mActiveScene, terrain );
            return;
        }

        auto below{ landscape.GetMapsBelowLayers() };
        below.mHoles = landscape.GetHoleMap();
        landscape.SetEditLayers( {} );
        landscape.SetMaps( below );
    }

    auto TerrainLayerList::DrawButtons( EditorState &state, scene::Actor &terrain, Layers &layers ) -> bool {
        auto &landscape{ terrain.GetComponent<scene::LandscapeComponent>() };
        auto &chosen{ state.mTerrainTool.mEditLayer };
        const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        const bool hasChosen{ chosen < layers.size() };
        bool changed{};

        if ( imgui::widget::IconButton( "##AddTerrainLayer", ICON_MD_ADD, size ) ) {
            ImGui::OpenPopup( "##AddTerrainLayerMenu" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_add" ).c_str() );

        if ( ImGui::BeginPopup( "##AddTerrainLayerMenu" ) ) {
            static constexpr eastl::array<core::cstr, static_cast<usize>( TerrainEditLayerKind::eCount )> kNames{
                "terrain_layer_kind_sculpt", "terrain_layer_kind_path", "terrain_layer_kind_erosion" };

            for ( u32 index{}; index < kNames.size(); ++index ) {
                const auto kind{ static_cast<TerrainEditLayerKind>( index ) };
                const auto &name{ MKT_LOC( kNames[index] ) };

                if ( ImGui::MenuItem( string::Format( "{}  {}", GetLayerIcon( TerrainEditLayer{ .mKind = kind } ), name ).c_str() ) ) {
                    // A new layer goes right above the chosen one.
                    chosen = layers.empty() ? 0 : glm::min( chosen + 1, static_cast<u32>( layers.size() ) );
                    layers.insert( layers.begin() + chosen, TerrainEditLayer{
                        .mName = string::Format( "{} {}", name, layers.size() + 1 ),
                        .mKind = kind,
                    } );
                    changed = true;
                }
            }

            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !hasChosen || chosen + 1 >= layers.size() );

        if ( imgui::widget::IconButton( "##RaiseTerrainLayer", ICON_MD_ARROW_UPWARD, size ) ) {
            eastl::swap( layers[chosen], layers[chosen + 1] );
            ++chosen;
            changed = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_raise" ).c_str() );
        ImGui::SameLine();
        ImGui::BeginDisabled( !hasChosen || chosen == 0 );

        if ( imgui::widget::IconButton( "##LowerTerrainLayer", ICON_MD_ARROW_DOWNWARD, size ) ) {
            eastl::swap( layers[chosen], layers[chosen - 1] );
            --chosen;
            changed = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_lower" ).c_str() );
        ImGui::SameLine();
        ImGui::BeginDisabled( !hasChosen );

        if ( imgui::widget::IconButton( "##RemoveTerrainLayer", ICON_MD_DELETE_OUTLINE, size ) ) {
            layers.erase( layers.begin() + chosen );
            chosen = chosen > 0 ? chosen - 1 : 0;
            changed = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_remove" ).c_str() );
        ImGui::SameLine();
        ImGui::BeginDisabled( layers.empty() );

        // The ground stays as it looks; only the layers go.
        if ( ImGui::Button( MKT_LOC( "terrain_layer_merge" ).c_str() ) ) {
            landscape.SetEditLayers( {} );
            layers.clear();
            chosen = 0;
            changed = false;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_merge_help" ).c_str() );
        return changed;
    }

    auto TerrainLayerList::DrawRow( TerrainEditLayer &layer, const bool isChosen, bool &wasClicked ) -> bool {
        const ImVec2 size{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() };
        bool changed{};

        if ( DrawRowSwitch( "##Visible", layer.mIsVisible ? ICON_MD_VISIBILITY : ICON_MD_VISIBILITY_OFF, !layer.mIsVisible, size ) ) {
            layer.mIsVisible = !layer.mIsVisible;
            changed = true;
        }

        ImGui::SameLine();

        // A lock stops strokes; it doesn't change the ground, but the layer has to remember it.
        if ( DrawRowSwitch( "##Locked", layer.mIsLocked ? ICON_MD_LOCK : ICON_MD_LOCK_OPEN, !layer.mIsLocked, size ) ) {
            layer.mIsLocked = !layer.mIsLocked;
            changed = true;
        }

        ImGui::SameLine();
        const f32 opacityWidth{ ImGui::GetFontSize() * kOpacityWidth };
        const auto label{ string::Format( "{}  {}", GetLayerIcon( layer ), layer.mName ) };
        const f32 nameWidth{ glm::max( ImGui::GetContentRegionAvail().x - opacityWidth - ImGui::GetStyle().ItemSpacing.x, 1.0f ) };
        wasClicked = ImGui::Selectable( label.c_str(), isChosen, ImGuiSelectableFlags_None, { nameWidth, size.y } );

        ImGui::SameLine();
        ImGui::SetNextItemWidth( opacityWidth );
        f32 percent{ layer.mOpacity * 100.0f };

        if ( ImGui::DragFloat( "##Opacity", &percent, 0.5f, 0.0f, 100.0f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp ) ) {
            layer.mOpacity = percent / 100.0f;
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "terrain_layer_opacity" ).c_str() );
        return changed;
    }

    auto TerrainLayerList::DrawPath( EditorState &state, const scene::Actor &terrain, TerrainEditLayer &layer ) -> bool {
        auto &scene{ *state.mActiveScene };
        const auto *spline{ scene.FindByID( layer.mSpline ) };
        bool changed{};

        DrawTerrainRow( MKT_LOC( "terrain_path_spline" ).c_str() );
        const eastl::string name{ spline ? eastl::string{ spline->GetComponent<scene::TagComponent>().GetTag() } : MKT_LOC( "terrain_path_no_spline" ) };

        if ( ImGui::BeginCombo( "##TerrainPathSpline", name.c_str() ) ) {
            for ( auto [entity, component, tag]: scene.GetRegistry().view<scene::SplineComponent, scene::TagComponent>().each() ) {
                const auto id{ static_cast<u64>( tag.GetGuid() ) };
                const eastl::string label{ tag.GetTag() };
                ImGui::PushID( static_cast<int>( static_cast<u32>( entity ) ) );

                if ( ImGui::Selectable( label.c_str(), id == layer.mSpline ) ) {
                    layer.mSpline = id;
                    changed = true;
                }

                ImGui::PopID();
            }

            ImGui::EndCombo();
        }

        DrawTerrainRow( "" );

        if ( ImGui::Button( MKT_LOC( "terrain_path_new_spline" ).c_str(), { -1.0f, 0.0f } ) ) {
            if ( auto *actor{ scene.CreateActor( scene::ActorCreateInfo{ .mName = layer.mName, .mEntityType = scene::ActorType::eEmpty } ) } ) {
                const auto &landscape{ terrain.GetComponent<scene::LandscapeComponent>() };
                const auto world{ landscape.GetWorldDescription() };
                const auto size{ world.GetWorldSize() };

                // Across the middle of the terrain, on its ground.
                const auto getPoint{ [&]( const float2 uv ) {
                    const auto height{ landscape.GetHeightmap() ? landscape.GetHeightmap()->Sample( uv ) * world.mHeightScale : 0.0f };
                    return float3{ world.mOrigin.x + uv.x * size.x, world.mBaseElevation + height, world.mOrigin.y + uv.y * size.y };
                } };

                actor->GetComponent<scene::TransformComponent>().SetTransform( terrain.GetComponent<scene::TransformComponent>().GetWorldTransform() );
                actor->AddComponent<scene::SplineComponent>().SetPoints( {
                    { .mPosition = getPoint( { 0.25f, 0.5f } ) },
                    { .mPosition = getPoint( { 0.5f, 0.45f } ) },
                    { .mPosition = getPoint( { 0.75f, 0.5f } ) },
                } );

                RecordCreatedActor( state, *actor );
                layer.mSpline = static_cast<u64>( actor->GetComponent<scene::TagComponent>().GetGuid() );
                changed = true;
            }
        }

        changed |= DrawTerrainNumber( "terrain_path_width", layer.mWidth, { 0.1f, 500.0f }, "%.1f m" );
        changed |= DrawTerrainNumber( "terrain_path_falloff", layer.mFalloff, { 0.0f, 500.0f }, "%.1f m" );
        changed |= DrawTerrainNumber( "terrain_path_depth", layer.mDepth, { 0.0f, 100.0f }, "%.1f m", "terrain_path_depth_help" );
        DrawTerrainRow( MKT_LOC( "terrain_path_paints" ).c_str() );
        changed |= imgui::widget::ToggleSwitch( "##TerrainPathPaints", layer.mPaints );

        if ( layer.mPaints ) {
            const auto &materials{ terrain.GetComponent<scene::LandscapeComponent>().GetSurfaceSettings().mLayers };
            DrawTerrainRow( MKT_LOC( "terrain_path_material" ).c_str() );

            if ( ImGui::BeginCombo( "##TerrainPathMaterial", materials[layer.mPaintLayer].mName.c_str() ) ) {
                for ( u32 index{}; index < materials.size(); ++index ) {
                    ImGui::PushID( static_cast<int>( index ) );

                    if ( ImGui::Selectable( materials[index].mName.c_str(), index == layer.mPaintLayer ) ) {
                        layer.mPaintLayer = index;
                        changed = true;
                    }

                    ImGui::PopID();
                }

                ImGui::EndCombo();
            }
        }

        return changed;
    }

    auto TerrainLayerList::DrawErosion( TerrainEditLayer &layer ) -> bool {
        static constexpr eastl::array<core::cstr, 2> kKinds{ "terrain_tool_erosion", "terrain_tool_hydro" };
        const auto before{ layer };
        u32 kind{ layer.mIsRain ? 1u : 0u };

        if ( DrawTerrainChoice( "terrain_layer_erosion_kind", kind, kKinds ) ) {
            layer.mIsRain = kind == 1;
        }

        DrawTerrainNumber( "terrain_layer_erosion_seconds", layer.mSeconds, { 0.0f, kLongestErosion }, "%.1f s" );

        for ( const bool isRare: { false, true } ) {
            if ( layer.mIsRain ) {
                DrawTerrainErosion( layer.mRain, isRare );
            }
            else {
                DrawTerrainErosion( layer.mSlide, isRare );
            }
        }

        return !( layer == before );
    }

    auto TerrainLayerList::Draw( EditorState &state, scene::Actor &terrain ) -> void {
        if ( !ImGui::CollapsingHeader( MKT_LOC( "terrain_edit_layers" ).c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            return;
        }

        ImGui::PushID( "##TerrainEditLayers" );
        auto &landscape{ terrain.GetComponent<scene::LandscapeComponent>() };
        auto &chosen{ state.mTerrainTool.mEditLayer };
        auto layers{ landscape.GetEditLayers() };
        bool changed{ DrawButtons( state, terrain, layers ) };

        // The last applied layer is on top, as it lies over the others.
        for ( auto index{ static_cast<u32>( layers.size() ) }; index-- > 0; ) {
            bool wasClicked{};
            ImGui::PushID( static_cast<int>( index ) );
            changed |= DrawRow( layers[index], index == chosen, wasClicked );
            ImGui::PopID();
            chosen = wasClicked ? index : chosen;
        }

        if ( layers.empty() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "terrain_edit_layers_help" ).c_str() );
        }
        else if ( chosen < layers.size() && BeginTerrainTable( "##TerrainEditLayer" ) ) {
            auto &layer{ layers[chosen] };
            eastl::array<char, 128> name{};
            std::snprintf( name.data(), name.size(), "%s", layer.mName.c_str() );
            DrawTerrainRow( MKT_LOC( "terrain_layer_name" ).c_str() );

            if ( ImGui::InputText( "##TerrainEditLayerName", name.data(), name.size() ) ) {
                layer.mName = name.data();
                changed = true;
            }

            if ( layer.mKind == TerrainEditLayerKind::ePath ) {
                changed |= DrawPath( state, terrain, layer );
            }
            else if ( layer.mKind == TerrainEditLayerKind::eErosion ) {
                changed |= DrawErosion( layer );
            }

            ImGui::EndTable();
        }

        ImGui::PopID();

        if ( changed && HasErosion( layers ) && ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            landscape.SetEditLayers( eastl::move( layers ) );
            mIsWaiting = true;
        }
        else if ( changed ) {
            SetLayers( state, terrain, eastl::move( layers ) );
            mIsWaiting = false;
        }
        else if ( mIsWaiting && !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            ComposeTerrain( *state.mActiveScene, terrain );
            mIsWaiting = false;
        }
    }
}// namespace mikoto::editor
