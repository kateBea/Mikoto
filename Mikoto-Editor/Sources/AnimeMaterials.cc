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

#include <ankerl/unordered_dense.h>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <glm/glm.hpp>

#include <Application/AnimeMaterials.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    using material::AnimePart;
    using material::AnimeSettings;
    using material::MapType;
    using material::SurfaceMaterial;

    static constexpr float2 kUnit{ 0.0f, 1.0f };
    static constexpr float2 kSoftnessRange{ 0.0f, 0.25f };
    static constexpr float2 kBrightnessRange{ 0.0f, 4.0f };
    static constexpr float2 kOutlineRange{ 0.0f, 6.0f };
    static constexpr float2 kLensRange{ -0.25f, 0.25f };
    static constexpr float2 kStrengthRange{ 0.0f, 2.0f };

    // In AnimePart order.
    static constexpr cstr kPartLabels[static_cast<usize>( AnimePart::eCount )]{
        "anime_part_face", "anime_part_skin", "anime_part_hair", "anime_part_cloth", "anime_part_eyes", "anime_part_lens" };

    MKT_NODISCARD static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    MKT_NODISCARD static auto BeginGroup( const cstr key ) -> bool {
        return ImGui::CollapsingHeader( Label( key ).c_str(), ImGuiTreeNodeFlags_DefaultOpen );
    }

    static auto Explain( const cstr key ) -> void {
        imgui::widget::ItemTooltip( "%s", MKT_LOC( key ).c_str() );
    }

    static auto DrawSlider( const cstr key, f32 &value, const float2 &range, const cstr help ) -> bool {
        const bool changed{ DrawFloatProperty( Label( key ), &value, range, "%.3f", true ) };
        Explain( help );
        return changed;
    }

    static auto DrawSwitch( const cstr key, bool &value, const cstr help ) -> bool {
        const bool changed{ DrawSwitchProperty( Label( key ), value ) };
        Explain( help );
        return changed;
    }

    static auto DrawTexture( const MaterialTextureSlot &slot, const MapType type, const cstr key ) -> void {
        if ( slot ) {
            ImGui::PushID( static_cast<i32>( type ) );
            slot( type, MKT_LOC( key ).c_str() );
            ImGui::PopID();
        }
    }

    // A part brings its own edge, tints and outline; what doesn't depend on it stays.
    static auto DrawPart( AnimeSettings &settings ) -> bool {
        eastl::string parts{};

        for ( const auto *label: kPartLabels ) {
            parts += MKT_LOC( label );
            parts += '\0';
        }

        i32 part{ static_cast<i32>( settings.mPart ) };
        const bool changed{ DrawComboProperty( Label( "anime_part" ), &part, parts.c_str() ) };
        Explain( "anime_part_help" );

        if ( changed ) {
            auto chosen{ material::GetAnimeSettings( static_cast<AnimePart>( part ) ) };
            chosen.mBrightness = settings.mBrightness;
            chosen.mOwnLight = settings.mOwnLight;
            settings = chosen;
        }

        return changed;
    }

    static auto DrawFaceMap( const SurfaceMaterial &material, AnimeSettings &settings, const MaterialTextureSlot &slot, const eastl::function<void()> &paintFace ) -> bool {
        const auto before{ material.GetTexturePath( MapType::eFaceShadow ) };
        DrawTexture( slot, MapType::eFaceShadow, "openpbr_role_face_shadow" );
        const auto path{ material.GetTexturePath( MapType::eFaceShadow ) };
        bool changed{};

        // Maps from elsewhere know one side.
        if ( path != before && settings.mFaceMapHasBothSides ) {
            settings.mFaceMapHasBothSides = false;
            changed = true;
        }

        if ( path.IsEmpty() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", MKT_LOC( "anime_face_without_map" ).c_str() );
            ImGui::PopStyleColor();
        }
        else {
            changed |= DrawSwitch( "anime_face_both_sides", settings.mFaceMapHasBothSides, "anime_face_both_sides_help" );
        }

        ImGui::BeginDisabled( !paintFace );

        if ( imgui::widget::AccentButton( Label( path.IsEmpty() ? "anime_paint_map" : "anime_edit_map" ).c_str(), { ImGui::GetContentRegionAvail().x, 0.0f } ) ) {
            paintFace();
        }

        ImGui::EndDisabled();
        Explain( paintFace ? "anime_paint_map_help" : "anime_paint_map_no_actor" );
        return changed;
    }

    static auto DrawLight( const SurfaceMaterial &material, AnimeSettings &settings, const MaterialTextureSlot &slot, const eastl::function<void()> &paintFace ) -> bool {
        const bool isAlwaysLit{ settings.mPart == AnimePart::eEyes || settings.mPart == AnimePart::eLens };

        if ( isAlwaysLit || !BeginGroup( "anime_light" ) ) {
            return false;
        }

        ImGui::PushID( "AnimeLight" );
        bool changed{ DrawSlider( "anime_edge", settings.mEdge, kUnit, "anime_edge_help" ) };
        changed |= DrawSlider( "anime_softness", settings.mSoftness, kSoftnessRange, "anime_softness_help" );

        // Without a light map only the first tint is ever chosen.
        const bool hasLightMap{ !material.GetTexturePath( MapType::eLightMap ).IsEmpty() && material.IsTextureUsed( MapType::eLightMap ) };

        for ( usize index{}; index < ( hasLightMap ? settings.mShadowTints.size() : 1 ); ++index ) {
            ImGui::PushID( static_cast<i32>( index ) );
            const auto label{ hasLightMap ? string::Format( "{} {}###Tint", MKT_LOC( "anime_tint" ), index + 1 ) : Label( "anime_tint" ) };
            changed |= DrawColorProperty( label, &settings.mShadowTints[index].x );
            Explain( "anime_tint_help" );
            ImGui::PopID();
        }

        changed |= DrawSwitch( "anime_finds_skin", settings.mFindsSkin, "anime_finds_skin_help" );

        if ( settings.mFindsSkin ) {
            changed |= DrawColorProperty( Label( "anime_skin_tint" ), &settings.mSkinTint.x );
        }

        changed |= DrawSlider( "anime_highlight", settings.mHighlight, kStrengthRange, "anime_highlight_help" );

        if ( settings.mHighlight > 0.0f ) {
            changed |= DrawSlider( "anime_highlight_size", settings.mHighlightSize, kUnit, "anime_highlight_help" );
        }

        changed |= DrawSlider( "anime_edge_light", settings.mEdgeLight, kUnit, "anime_edge_light_help" );
        DrawTexture( slot, MapType::eLightMap, "openpbr_role_light_map" );

        if ( settings.mPart == AnimePart::eFace ) {
            changed |= DrawFaceMap( material, settings, slot, paintFace );
        }

        ImGui::PopID();
        return changed;
    }

    static auto DrawOutline( AnimeSettings &settings ) -> bool {
        if ( !BeginGroup( "anime_outline" ) ) {
            return false;
        }

        ImGui::PushID( "AnimeOutline" );
        bool changed{ DrawSwitch( "anime_outline_shown", settings.mHasOutline, "anime_outline_shown_help" ) };
        ImGui::BeginDisabled( !settings.mHasOutline );
        changed |= DrawSlider( "anime_outline_width", settings.mOutlineWidth, kOutlineRange, "anime_outline_width_help" );
        changed |= DrawSwitch( "anime_outline_own_color", settings.mHasOutlineColor, "anime_outline_own_color_help" );

        if ( settings.mHasOutlineColor ) {
            changed |= DrawColorProperty( Label( "openpbr_color" ), &settings.mOutlineColor.x );
        }
        else {
            changed |= DrawSlider( "anime_outline_shade", settings.mOutlineShade, kUnit, "anime_outline_shade_help" );
        }

        ImGui::EndDisabled();
        ImGui::PopID();
        return changed;
    }

    static auto DrawThroughHair( AnimeSettings &settings ) -> bool {
        if ( settings.mPart != AnimePart::eEyes || !BeginGroup( "anime_through_hair" ) ) {
            return false;
        }

        ImGui::PushID( "AnimeThroughHair" );
        bool changed{ DrawSwitch( "anime_through_hair_shown", settings.mShowsThroughHair, "anime_through_hair_help" ) };
        ImGui::BeginDisabled( !settings.mShowsThroughHair );
        changed |= DrawSlider( "anime_strength", settings.mThroughHairStrength, kUnit, "anime_through_hair_help" );
        ImGui::EndDisabled();
        ImGui::PopID();
        return changed;
    }

    static auto DrawLens( AnimeSettings &settings, const MaterialTextureSlot &slot ) -> bool {
        if ( settings.mPart != AnimePart::eLens || !BeginGroup( "anime_part_lens" ) ) {
            return false;
        }

        ImGui::PushID( "AnimeLens" );
        DrawTexture( slot, MapType::eEmission, "anime_lens_picture" );
        bool changed{ DrawSlider( "anime_lens_depth", settings.mLensDepth, kLensRange, "anime_lens_depth_help" ) };
        changed |= DrawSlider( "anime_strength", settings.mLensStrength, kStrengthRange, "anime_lens_strength_help" );
        ImGui::PopID();
        return changed;
    }

    auto DrawAnimeProperties( SurfaceMaterial &material, const MaterialTextureSlot &textureSlot, const eastl::function<void()> &paintFace ) -> bool {
        auto settings{ material.GetAnime() };
        auto parameters{ material.GetOpenPbr() };
        bool changed{};

        if ( BeginGroup( "openpbr_model_anime" ) ) {
            ImGui::PushID( "Anime" );
            changed |= DrawPart( settings );

            if ( DrawColorProperty( Label( "openpbr_color" ), &parameters.mBase.mColor.x ) ) {
                material.SetOpenPbr( parameters );
                changed = true;
            }

            DrawTexture( textureSlot, MapType::eBaseColor, "openpbr_map_color" );
            changed |= DrawSlider( "anime_brightness", settings.mBrightness, kBrightnessRange, "anime_brightness_help" );
            changed |= DrawSlider( "anime_own_light", settings.mOwnLight, kUnit, "anime_own_light_help" );
            ImGui::PopID();
        }

        changed |= DrawLight( material, settings, textureSlot, paintFace );
        changed |= DrawOutline( settings );
        changed |= DrawThroughHair( settings );
        changed |= DrawLens( settings, textureSlot );

        if ( changed ) {
            material.SetAnime( settings );
        }

        return changed;
    }

    auto FindActorWithMaterial( EditorState &state, const SurfaceMaterial &material ) -> u64 {
        u64 found{};

        if ( !state.mActiveScene ) {
            return found;
        }

        for ( const auto &[id, actor]: state.mActiveScene->GetActors() ) {
            if ( actor->HasComponent<scene::MeshComponent>() && actor->HasComponent<scene::MaterialComponent>() &&
                 actor->GetComponent<scene::MaterialComponent>().GetMaterial().GetPtr() == &material ) {
                // The same one every time: the map has no order.
                found = found == 0 ? id : glm::min( found, id );
            }
        }

        return found;
    }

    // Every actor of a character whose material can take the look, itself first.
    MKT_NODISCARD static auto CollectSurfaces( EditorState &state, scene::Actor &actor ) -> eastl::vector<scene::Actor *> {
        eastl::vector<scene::Actor *> surfaces{};

        const auto add{ [&surfaces]( scene::Actor &part ) {
            if ( part.HasComponent<scene::MeshComponent>() && part.HasComponent<scene::MaterialComponent>() &&
                 dynamic_cast<const SurfaceMaterial *>( part.GetComponent<scene::MaterialComponent>().GetMaterial().GetPtr() ) ) {
                surfaces.push_back( &part );
            }
        } };

        add( actor );
        state.mActiveScene->ApplyToChildren( &actor, [&add]( scene::Actor *child, scene::Actor * ) { add( *child ); } );
        return surfaces;
    }

    MKT_NODISCARD static auto IsAnime( const SurfaceMaterial &material ) -> bool {
        return material.GetModel() == material::SurfaceModel::eAnime && material.HasAnimeSettings();
    }

    auto CanBecomeAnime( EditorState &state, scene::Actor &actor ) -> bool {
        const auto surfaces{ CollectSurfaces( state, actor ) };
        return eastl::any_of( surfaces.begin(), surfaces.end(), []( const scene::Actor *part ) {
            return !IsAnime( *static_cast<const SurfaceMaterial *>( part->GetComponent<scene::MaterialComponent>().GetMaterial().GetPtr() ) );
        } );
    }

    auto MakeAnimeCharacter( EditorState &state, scene::Actor &actor ) -> void {
        const auto surfaces{ CollectSurfaces( state, actor ) };
        eastl::vector<u64> ids{};

        for ( const auto *part: surfaces ) {
            ids.push_back( part->GetComponent<scene::TagComponent>().GetGuid() );
        }

        const ScopedActorEdit edit{ state, MKT_LOC( "undo_make_anime" ), ids };
        ankerl::unordered_dense::map<const material::IMaterial *, material::SurfaceMaterialHandle> copies{};

        for ( auto *part: surfaces ) {
            auto &component{ part->GetComponent<scene::MaterialComponent>() };
            const auto *source{ static_cast<const SurfaceMaterial *>( component.GetMaterial().GetPtr() ) };

            if ( IsAnime( *source ) ) {
                continue;
            }

            auto &copy{ copies[source] };

            if ( !copy ) {
                copy = material::SurfaceMaterialHandle::New( *source );
                copy->MakeAnime();
            }

            component.SetMaterial( copy );
            component.SetIsInternal( false );
        }
    }
}// namespace mikoto::editor
