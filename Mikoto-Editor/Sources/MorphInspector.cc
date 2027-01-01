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

#include <imgui.h>

#include <Application/MorphInspector.hh>
#include <Application/PropertyWidgets.hh>

#include <Assets/AssetModel.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Systems/MorphSystem.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // A face has up to two hundred targets: more rows than these scroll.
    static constexpr usize kMostRows{ 14 };
    static constexpr usize kMostListRows{ 10 };
    static constexpr usize kFewestToSearch{ 8 };

    static constexpr f32 kSecondsSpeed{ 0.01f };
    static constexpr f32 kMostInterval{ 120.0f };
    static constexpr f32 kMostDuration{ 5.0f };
    static constexpr f32 kMostMouth{ 4.0f };
    static constexpr f32 kMostSmoothing{ 1.0f };

    static auto DrawNote( const eastl::string &text ) -> void {
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", text.c_str() );
        ImGui::PopStyleColor();
    }

    static auto GetListHeight( const usize rows, const usize mostRows ) -> f32 {
        return static_cast<f32>( eastl::min( rows, mostRows ) ) * ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y;
    }

    // One filter for the component that is open, and one for the menus.
    static auto DrawSearch( const cstr id, ImGuiTextFilter &filter, const usize count, const f32 width ) -> void {
        if ( count >= kFewestToSearch ) {
            ( void )imgui::widget::SearchFilter( id, filter, MKT_LOC( "morph_search" ), width );
        }
        else {
            filter.Clear();
        }
    }

    static auto DrawWeight( scene::MorphTargetsComponent &component, const scene::World &world, const scene::Actor &actor, const eastl::string &name ) -> bool {
        const auto buttonWidth{ ImGui::GetFrameHeight() };
        const auto *set{ component.FindWeight( name ) };
        const bool isSet{ set != nullptr };
        auto value{ isSet ? *set : scene::MorphSystem::GetModelWeight( world, actor, name ) };
        bool isChanged{};

        if ( ImGui::SliderFloat( PropertyLabel( name, buttonWidth + ImGui::GetStyle().ItemInnerSpacing.x ).c_str(), &value, 0.0f, 1.0f, "%.2f" ) ) {
            component.SetWeight( name, value );
            isChanged = true;
        }

        ImGui::SameLine( 0.0f, ImGui::GetStyle().ItemInnerSpacing.x );
        ImGui::BeginDisabled( !isSet );

        if ( imgui::widget::IconButton( "##Reset", ICON_MDI_RESTORE, { buttonWidth, buttonWidth } ) ) {
            component.ResetWeight( name );
            isChanged = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "morph_reset_help" ).c_str() );
        return isChanged;
    }

    auto MorphInspector::DrawMorphTargets( scene::World &world, scene::Actor &actor ) -> bool {
        static ImGuiTextFilter sFilter{};
        auto &component{ actor.GetComponent<scene::MorphTargetsComponent>() };
        const auto names{ scene::MorphSystem::GetNames( world, actor ) };

        if ( names.empty() ) {
            DrawNote( MKT_LOC( "morph_none" ) );
            return false;
        }

        bool isChanged{};
        ImGui::PushID( "MorphTargets" );

        const auto resetWidth{ imgui::widget::IconLabelButtonWidth( ICON_MDI_RESTORE, MKT_LOC( "morph_reset_all" ) ) };
        DrawSearch( "##MorphSearch", sFilter, names.size(), -( resetWidth + ImGui::GetStyle().ItemSpacing.x ) );

        if ( names.size() >= kFewestToSearch ) {
            ImGui::SameLine();
        }

        ImGui::BeginDisabled( component.GetWeights().empty() );

        if ( imgui::widget::IconLabelButton( "##ResetAll", ICON_MDI_RESTORE, MKT_LOC( "morph_reset_all" ), false, { resetWidth, ImGui::GetFrameHeight() } ) ) {
            component.ResetWeights();
            isChanged = true;
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "morph_reset_all_help" ).c_str() );

        eastl::vector<usize> shown{};

        for ( usize index{}; index < names.size(); ++index ) {
            if ( sFilter.PassFilter( names[index].c_str() ) ) {
                shown.push_back( index );
            }
        }

        if ( shown.empty() ) {
            DrawNote( MKT_LOC( "morph_no_match" ) );
        }
        else if ( ImGui::BeginChild( "##Weights", { 0.0f, GetListHeight( shown.size(), kMostRows ) } ) ) {
            ImGuiListClipper clipper{};
            clipper.Begin( static_cast<int>( shown.size() ) );

            while ( clipper.Step() ) {
                for ( auto row{ clipper.DisplayStart }; row < clipper.DisplayEnd; ++row ) {
                    ImGui::PushID( row );
                    isChanged |= DrawWeight( component, world, actor, names[shown[static_cast<usize>( row )]] );
                    ImGui::PopID();
                }
            }
        }

        if ( !shown.empty() ) {
            ImGui::EndChild();
        }

        ImGui::PopID();
        return isChanged;
    }

    auto MorphInspector::GetNames( const asset::Model &model ) -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> names{};

        for ( usize index{}; index < model.GetMeshNodeCount(); ++index ) {
            const auto &mesh{ model.GetMeshNode( index ).GetRenderData() };
            const auto *targets{ mesh ? mesh->GetMorphTargets() : nullptr };

            for ( const auto &name: targets ? targets->GetNames() : eastl::span<const eastl::string>{} ) {
                if ( eastl::find( names.begin(), names.end(), name ) == names.end() ) {
                    names.push_back( name );
                }
            }
        }

        return names;
    }

    auto MorphInspector::DrawTargetList( const eastl::span<const eastl::string> names ) -> const eastl::string * {
        static ImGuiTextFilter sFilter{};
        static constexpr f32 kWidth{ 220.0f };

        if ( ImGui::IsWindowAppearing() ) {
            sFilter.Clear();
        }

        DrawSearch( "##TargetSearch", sFilter, names.size(), kWidth );
        const eastl::string *picked{};

        if ( ImGui::BeginChild( "##Targets", { kWidth, GetListHeight( names.size(), kMostListRows ) } ) ) {
            for ( usize index{}; index < names.size(); ++index ) {
                if ( sFilter.PassFilter( names[index].c_str() ) && ImGui::Selectable( string::Format( "{}##{}", names[index], index ).c_str() ) ) {
                    picked = &names[index];
                }
            }
        }

        ImGui::EndChild();
        return picked;
    }

    // Which targets a component moves: those found by their names, or those with a tick.
    static auto DrawTargets( const cstr labelKey, const cstr helpKey, eastl::vector<eastl::string> &targets, const eastl::span<const eastl::string> names, const eastl::vector<eastl::string> &found ) -> bool {
        static ImGuiTextFilter sFilter{};

        const auto join{ []( const eastl::vector<eastl::string> &list ) {
            eastl::string text{};

            for ( const auto &name: list ) {
                text += text.empty() ? name : string::Format( ", {}", name );
            }

            return text;
        } };
        const auto automatic{ found.empty() ? MKT_LOC( "morph_automatic_none" ) : string::Format( fmt::runtime( MKT_LOC( "morph_automatic" ).c_str() ), join( found ) ) };
        bool isChanged{};

        const bool isOpen{ ImGui::BeginCombo( PropertyLabel( MKT_LOC( labelKey ) ).c_str(), ( targets.empty() ? automatic : join( targets ) ).c_str(), ImGuiComboFlags_HeightLargest ) };

        if ( !isOpen ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( helpKey ).c_str() );
            return false;
        }

        if ( ImGui::IsWindowAppearing() ) {
            sFilter.Clear();
        }

        if ( ImGui::Selectable( automatic.c_str(), targets.empty(), ImGuiSelectableFlags_NoAutoClosePopups ) ) {
            targets.clear();
            isChanged = true;
        }

        ImGui::Separator();
        DrawSearch( "##TickSearch", sFilter, names.size(), -1.0f );

        if ( ImGui::BeginChild( "##Ticks", { 0.0f, GetListHeight( names.size(), kMostListRows ) } ) ) {
            for ( usize index{}; index < names.size(); ++index ) {
                const auto &name{ names[index] };

                if ( !sFilter.PassFilter( name.c_str() ) ) {
                    continue;
                }

                const auto place{ eastl::find( targets.begin(), targets.end(), name ) };
                bool isOn{ place != targets.end() };
                ImGui::PushID( static_cast<int>( index ) );

                if ( imgui::widget::CheckBox( name, isOn ) ) {
                    if ( isOn ) {
                        targets.push_back( name );
                    }
                    else {
                        targets.erase( place );
                    }

                    isChanged = true;
                }

                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        ImGui::EndCombo();
        return isChanged;
    }

    static auto DrawSeconds( const cstr key, f32 &value, const f32 least, const f32 most ) -> bool {
        const bool isChanged{ ImGui::DragFloat( PropertyLabel( MKT_LOC( key ) ).c_str(), &value, kSecondsSpeed, least, most, "%.2f s", ImGuiSliderFlags_AlwaysClamp ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( string::Format( "{}_help", key ).c_str() ).c_str() );
        return isChanged;
    }

    static auto DrawMissing( const scene::Actor &actor, const eastl::span<const eastl::string> names ) -> void {
        if ( names.empty() ) {
            DrawNote( MKT_LOC( "morph_none" ) );
        }
        else if ( !actor.HasComponent<scene::MorphTargetsComponent>() ) {
            DrawNote( MKT_LOC( "morph_needs_component" ) );
        }
    }

    auto MorphInspector::DrawBlink( scene::World &world, scene::Actor &actor ) -> bool {
        static constexpr f32 kLeastInterval{ 0.2f };
        static constexpr f32 kLeastDuration{ 0.02f };
        auto &blink{ actor.GetComponent<scene::BlinkComponent>() };
        const auto names{ scene::MorphSystem::GetNames( world, actor ) };
        const eastl::span<const eastl::string> all{ names.data(), names.size() };
        bool isChanged{};
        ImGui::PushID( "Blink" );

        isChanged |= DrawTargets( "blink_targets", "blink_targets_help", blink.mTargets, all, scene::FindBlinkTargets( all ) );
        isChanged |= DrawSeconds( "blink_interval", blink.mInterval, kLeastInterval, kMostInterval );
        isChanged |= DrawSeconds( "blink_duration", blink.mDuration, kLeastDuration, kMostDuration );
        isChanged |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "blink_amount" ) ).c_str(), &blink.mAmount, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "blink_amount_help" ).c_str() );
        DrawMissing( actor, all );

        if ( isChanged ) {
            blink.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }

    auto MorphInspector::DrawLipSync( scene::World &world, scene::Actor &actor ) -> bool {
        auto &mouth{ actor.GetComponent<scene::LipSyncComponent>() };
        const auto names{ scene::MorphSystem::GetNames( world, actor ) };
        const eastl::span<const eastl::string> all{ names.data(), names.size() };
        bool isChanged{};
        ImGui::PushID( "LipSync" );

        isChanged |= DrawTargets( "lip_targets", "lip_targets_help", mouth.mTargets, all, scene::FindMouthTargets( all ) );
        isChanged |= DrawActorCombo( PropertyLabel( MKT_LOC( "lip_source" ) ).c_str(), world, mouth.mSource, MKT_LOC( "lip_source_own" ) );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "lip_source_help" ).c_str() );
        isChanged |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "lip_amount" ) ).c_str(), &mouth.mAmount, 0.0f, kMostMouth, "%.2f", ImGuiSliderFlags_AlwaysClamp );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "lip_amount_help" ).c_str() );
        isChanged |= DrawSeconds( "lip_smoothing", mouth.mSmoothing, 0.0f, kMostSmoothing );
        DrawMissing( actor, all );

        if ( isChanged ) {
            mouth.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }
}// namespace mikoto::editor
