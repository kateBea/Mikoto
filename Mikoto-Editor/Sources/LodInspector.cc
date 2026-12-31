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

#include <EASTL/algorithm.h>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>

#include <Logging/Logger.hh>

#include <Text/LocalizationService.hh>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Impostor.hh>

#include <Renderer/Core/ImpostorBaker.hh>
#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/VirtualGeometry/VirtualMesh.hh>

#include <Scene/Actor.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>

#include <Application/EditorState.hh>
#include <Application/LodInspector.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr f32 kBarHeight{ 1.8f };   // in lines of text
    static constexpr f32 kBorderReach{ 5.0f }; // pixels a border can be grabbed from
    static constexpr f32 kSmallestHeight{ 0.0005f };
    static constexpr f32 kBorderGap{ 0.95f };  // a level's border stays below this share of the one before
    static constexpr float2 kQualityBounds{ 0.25f, 4.0f };
    static constexpr float2 kCardBounds{ 0.5f, 50.0f };// percent
    static constexpr float2 kStandInBounds{ 128.0f, 100'000.0f };// triangles
    static constexpr f32 kAtlasSide{ 8.0f };   // in lines of text
    static constexpr f32 kPercent{ 100.0f };
    static constexpr f32 kCentimeters{ 100.0f };

    // The bar is stretched toward the small end, where the levels are.
    static auto ToBar( f32 height ) -> f32 {
        return 1.0f - glm::sqrt( glm::clamp( height, 0.0f, 1.0f ) );
    }

    static auto FromBar( f32 place ) -> f32 {
        const auto height{ 1.0f - glm::clamp( place, 0.0f, 1.0f ) };
        return height * height;
    }

    static auto GetLevelColor( usize level, bool isCard ) -> ImU32 {
        static constexpr f32 kFirstHue{ 0.33f };
        static constexpr f32 kHueStep{ 0.07f };
        return isCard ? ImGui::GetColorU32( ImGuiCol_PlotHistogram )
                      : static_cast<ImU32>( ImColor::HSV( kFirstHue + kHueStep * as<f32>( level ), 0.45f, 0.5f ) );
    }

    // The share of the view's height an actor's box takes now, as GetScreenHeight in GeometryCull_Comp.slang.
    static auto GetScreenHeight( const EditorState &state, const scene::Actor &actor, const renderer::MeshRenderData &mesh ) -> f32 {
        if ( !state.mEditorCamera || !actor.HasComponent<scene::TransformComponent>() ) {
            return 0.0f;
        }

        const auto localToClip{ state.mEditorCamera->GetViewProjection() * actor.GetComponent<scene::TransformComponent>().GetWorldTransform() };
        const auto center{ localToClip * float4{ mesh.GetSortCenter(), 1.0f } };
        const auto extent{ mesh.GetBoundsExtent() };
        const auto height{ glm::abs( localToClip[0][1] ) * extent.x + glm::abs( localToClip[1][1] ) * extent.y + glm::abs( localToClip[2][1] ) * extent.z };
        return center.w > 0.0f ? glm::min( height / center.w, 1.0f ) : 1.0f;
    }

    auto LodInspector::Select( const EditorState &state, const filesystem::Path &model ) -> void {
        if ( model == mModel && mRevision == state.mImportSettingsRevision ) {
            return;
        }

        mModel = model;
        mRevision = state.mImportSettingsRevision;
        mDraggedBorder = -1;

        try {
            mSettings = asset::ImportConfiguration::Load( model );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "Import settings of {}: {}", model.GetC_Str(), error.what() );
            mSettings = {};
        }
    }

    auto LodInspector::Apply() -> void {
        try {
            mSettings.Save( mModel );
            asset::AssetRegistryService::Get()->ReloadModel( asset::AssetRef<asset::Model>{ mModel } );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Import settings of {}: {}", mModel.GetC_Str(), error.what() );
        }
    }

    // A level that follows its error takes over where the error is as large as the renderer allows:
    //
    //   h = allowed pixels / view height * box height / error
    auto GetLevelHeights( const renderer::MeshRenderData &mesh, const renderer::MeshLodSettings &lods, const renderer::SceneRenderSettings &settings ) -> eastl::vector<f32> {
        const auto levels{ mesh.GetLods() };
        const auto viewHeight{ as<f32>( renderer::rhi::GetRenderDimensions( settings.mQuality.mResolution ).y ) };
        const auto size{ mesh.GetBoundsExtent().y * 2.0f };
        eastl::vector<f32> heights( eastl::max<usize>( levels.size(), 1 ), 1.0f );

        for ( usize level{ 1 }; level < levels.size(); ++level ) {
            const auto automatic{ levels[level].mError > 0.0f ? settings.mQuality.mLodError / viewHeight * size / levels[level].mError : 1.0f };
            const auto height{ lods.mMode == renderer::MeshLodMode::eCustom ? lods.mScreenHeights[level] : automatic };
            heights[level] = glm::clamp( height, kSmallestHeight, heights[level - 1] );
        }

        return heights;
    }

    auto DrawLevelBar( const ImVec2 &origin, const ImVec2 &size, const eastl::span<const f32> heights, const f32 card ) -> void {
        auto *list{ ImGui::GetWindowDrawList() };
        const auto place{ [&]( const f32 height ) { return origin.x + ToBar( height ) * size.x; } };

        for ( usize level{}; level < heights.size(); ++level ) {
            const auto start{ glm::max( heights[level], card ) };
            const auto end{ glm::max( level + 1 < heights.size() ? heights[level + 1] : 0.0f, card ) };

            if ( start <= end ) {
                continue;
            }

            const ImVec2 first{ place( start ), origin.y };
            const ImVec2 last{ place( end ), origin.y + size.y };
            list->AddRectFilled( first, last, GetLevelColor( level, false ) );

            const auto name{ string::Format( "{}", level ) };

            if ( ImGui::CalcTextSize( name.c_str() ).x < last.x - first.x ) {
                list->AddText( { first.x + ImGui::GetStyle().FramePadding.x, first.y + ( size.y - ImGui::GetTextLineHeight() ) * 0.5f }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );
            }
        }

        if ( card > 0.0f ) {
            list->AddRectFilled( { place( card ), origin.y }, { origin.x + size.x, origin.y + size.y }, GetLevelColor( 0, true ) );
        }
    }

    auto LodInspector::GetBorders( const EditorState &state, const renderer::MeshRenderData &mesh ) const -> Borders {
        const auto heights{ GetLevelHeights( mesh, mSettings.mLods, state.mEditorRenderer->GetSettings() ) };
        Borders borders{ .mCount = heights.size() };
        eastl::copy( heights.begin(), heights.end(), borders.mHeights.begin() );
        return borders;
    }

    auto LodInspector::DrawMode( const Borders &borders ) -> bool {
        auto mode{ static_cast<i32>( mSettings.mLods.mMode ) };

        if ( !DrawComboProperty( MKT_LOC( "lod_levels" ), &mode, MKT_LOC( "lod_modes" ).c_str() ) ) {
            return false;
        }

        // Setting heights by hand starts from what the errors gave.
        if ( static_cast<renderer::MeshLodMode>( mode ) == renderer::MeshLodMode::eCustom ) {
            for ( usize level{ 1 }; level < borders.mCount; ++level ) {
                if ( mSettings.mLods.mScreenHeights[level] <= 0.0f ) {
                    mSettings.mLods.mScreenHeights[level] = borders.mHeights[level];
                }
            }
        }

        mSettings.mLods.mMode = static_cast<renderer::MeshLodMode>( mode );
        return true;
    }

    // From filling the view on the left to nothing on the right; borders can be dragged when set by hand.
    auto LodInspector::DrawBar( const Borders &borders, f32 current, bool hasCard ) -> bool {
        const auto origin{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ ImGui::GetContentRegionAvail().x, ImGui::GetTextLineHeight() * kBarHeight };
        const auto place{ [&]( f32 height ) {
            return origin.x + ToBar( height ) * size.x;
        } };
        auto *list{ ImGui::GetWindowDrawList() };
        const auto card{ hasCard ? mSettings.mImpostor.mScreenHeight : 0.0f };

        ImGui::InvisibleButton( "##LodBar", size );
        const bool isHovered{ ImGui::IsItemHovered() };
        const auto mouse{ ImGui::GetIO().MousePos.x };

        DrawLevelBar( origin, size, { borders.mHeights.data(), borders.mCount }, card );

        if ( current > 0.0f ) {
            const auto x{ place( current ) };
            list->AddLine( { x, origin.y }, { x, origin.y + size.y }, ImGui::GetColorU32( ImGuiCol_Text ), 2.0f );
        }

        if ( mSettings.mLods.mMode != renderer::MeshLodMode::eCustom ) {
            return false;
        }

        const auto findBorder{ [&]() -> i32 {
            for ( usize level{ 1 }; level < borders.mCount; ++level ) {
                if ( glm::abs( mouse - place( borders.mHeights[level] ) ) <= kBorderReach ) {
                    return as<i32>( level );
                }
            }

            return -1;
        } };

        const auto hovered{ isHovered ? findBorder() : -1 };

        if ( ImGui::IsItemActivated() ) {
            mDraggedBorder = hovered;
        }

        if ( hovered >= 0 || mDraggedBorder >= 0 ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
        }

        if ( mDraggedBorder < 0 ) {
            return false;
        }

        const auto level{ as<usize>( mDraggedBorder ) };
        const auto lower{ level + 1 < borders.mCount ? borders.mHeights[level + 1] / kBorderGap : kSmallestHeight };
        const auto upper{ borders.mHeights[level - 1] * kBorderGap };
        mSettings.mLods.mScreenHeights[level] = glm::clamp( FromBar( ( mouse - origin.x ) / glm::max( size.x, 1.0f ) ), glm::min( lower, upper ), upper );

        if ( ImGui::IsItemActive() ) {
            return false;
        }

        mDraggedBorder = -1;
        return true;
    }

    auto LodInspector::DrawLevels( const renderer::MeshRenderData &mesh, const Borders &borders ) const -> void {
        if ( !ImGui::BeginTable( "##LodLevels", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        for ( const auto *key: { "lod_level", "lod_triangles", "lod_error", "lod_from" } ) {
            ImGui::TableSetupColumn( MKT_LOC( key ).c_str() );
        }

        ImGui::TableHeadersRow();
        const auto levels{ mesh.GetLods() };

        for ( usize level{}; level < borders.mCount; ++level ) {
            const auto triangles{ ( level == 0 ? mesh.GetIndices().size() : levels[level].mIndexCount ) / 3 };
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( string::Format( "{}", level ).c_str() );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( string::Format( "{}", triangles ).c_str() );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( level == 0 ? "-" : string::Format( "{:.2f} cm", levels[level].mError * kCentimeters ).c_str() );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( string::Format( "{:.1f} %", borders.mHeights[level] * kPercent ).c_str() );
        }

        ImGui::EndTable();
    }

    // Drawn from clusters, whether the mesh has any, and what they take.
    auto LodInspector::DrawVirtualGeometry( const renderer::MeshRenderData &mesh ) -> bool {
        bool changed{ DrawSwitchProperty( MKT_LOC( "lod_virtual_geometry" ), mSettings.mVirtualGeometry ) };
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "lod_virtual_geometry_help" ).c_str() );

        if ( !mSettings.mVirtualGeometry ) {
            return changed;
        }

        bool keepsFullMesh{ !mSettings.mStandIn.mIsUsed };
        changed |= DrawSwitchProperty( MKT_LOC( "asset_import_keep_full_mesh" ), keepsFullMesh );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "asset_import_keep_full_mesh_help" ).c_str() );
        mSettings.mStandIn.mIsUsed = !keepsFullMesh;

        if ( mSettings.mStandIn.mIsUsed ) {
            auto triangles{ as<f32>( mSettings.mStandIn.mTriangles ) };

            if ( DrawFloatProperty( MKT_LOC( "asset_import_stand_in_triangles" ), &triangles, kStandInBounds, "%.0f", true ) ) {
                mSettings.mStandIn.mTriangles = static_cast<u32>( triangles );
            }

            changed |= ImGui::IsItemDeactivatedAfterEdit();
        }

        if ( const auto &clusters{ mesh.GetVirtualMesh() } ) {
            static constexpr f64 kBytesPerMiB{ 1024.0 * 1024.0 };
            const auto &description{ clusters->GetDescription() };
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "lod_virtual_geometry_size" ).c_str() ), description.mClusterCount, description.mLevelCount,
                as<f64>( clusters->GetSource().mBytes ) / kBytesPerMiB ).c_str() );

            if ( clusters->HasParts() ) {
                ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "lod_virtual_geometry_parts" ).c_str() ), clusters->GetTables().mParts.size(), description.mTriangleCount ).c_str() );
            }

            if ( description.mVoxelCount != 0 ) {
                ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "lod_virtual_geometry_voxels" ).c_str() ), description.mVoxelCount ).c_str() );
                imgui::widget::ItemTooltip( "%s", MKT_LOC( "lod_virtual_geometry_voxels_help" ).c_str() );
            }
        }
        else if ( mesh.IsSkinned() || mesh.GetIndices().size() / 3 < renderer::kVirtualFewestTriangles ) {
            ImGui::TextWrapped( "%s", string::Format( fmt::runtime( MKT_LOC( "lod_virtual_geometry_none" ).c_str() ), renderer::kVirtualFewestTriangles ).c_str() );
        }

        return changed;
    }

    // The pictures a model turns into far away: whether, from where, and taking them.
    auto LodInspector::DrawCard( EditorState &state, const scene::MeshComponent &component ) -> bool {
        const auto model{ component.GetModel() };
        auto &settings{ mSettings.mImpostor };
        auto *baker{ state.mImpostorBaker };
        bool changed{};

        ImGui::SeparatorText( MKT_LOC( "lod_card" ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "lod_card_help" ).c_str() );

        if ( !model || !baker || model->IsSkinned() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "lod_card_unavailable" ).c_str() );
            return false;
        }

        if ( baker->IsBaking( mModel ) ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "lod_card_baking" ).c_str() );
        }
        else if ( ImGui::Button( MKT_LOC( model->GetImpostor() ? "lod_card_bake_again" : "lod_card_bake" ).c_str(), { ImGui::GetContentRegionAvail().x, 0.0f } ) ) {
            baker->Bake( model );
        }

        if ( !baker->GetError().empty() ) {
            ImGui::TextWrapped( "%s", baker->GetError().c_str() );
        }

        const auto &impostor{ model->GetImpostor() };

        if ( !impostor && settings.mIsEnabled ) {
            return false;
        }

        changed |= DrawSwitchProperty( MKT_LOC( "lod_card_enabled" ), settings.mIsEnabled );

        if ( !impostor ) {
            return changed;
        }

        auto percent{ settings.mScreenHeight * kPercent };

        if ( DrawFloatProperty( MKT_LOC( "lod_card_height" ), &percent, kCardBounds, "%.1f %%", true ) ) {
            settings.mScreenHeight = percent / kPercent;
        }

        changed |= ImGui::IsItemDeactivatedAfterEdit();

        const auto &description{ impostor->GetDescription() };
        static constexpr f64 kBytesPerMiB{ 1024.0 * 1024.0 };
        ImGui::TextDisabled( "%s", string::Format( "{0} x {0}  |  {1} px  |  {2:.1f} MiB", description.mGrid, description.mViewResolution,
            as<f64>( impostor->GetMemoryBytes() ) / kBytesPerMiB ).c_str() );

        const auto side{ glm::min( ImGui::GetTextLineHeight() * kAtlasSide, ImGui::GetContentRegionAvail().x ) };
        ImGui::Image( imgui::ImGuiService::Get()->GetTextureID( impostor->GetColor() ), { side, side } );
        return changed;
    }

    auto LodInspector::Draw( EditorState &state, const scene::Actor &actor, const scene::MeshComponent &component ) -> void {
        const auto *node{ component.GetMesh() };
        const auto &path{ component.GetModelPath() };

        if ( !node || !node->GetRenderData() || path.IsEmpty() || !state.mEditorRenderer ) {
            return;
        }

        const auto &mesh{ *node->GetRenderData() };
        Select( state, path );

        if ( !imgui::widget::Header( "lod_title", MKT_LOC( "lod_title" ).c_str() ) ) {
            return;
        }

        ImGui::PushID( "LevelsOfDetail" );
        const auto borders{ GetBorders( state, mesh ) };
        const auto current{ GetScreenHeight( state, actor, mesh ) };
        const auto model{ component.GetModel() };
        const bool hasCard{ model && model->GetImpostor() && mSettings.mImpostor.mIsEnabled };
        bool changed{ DrawMode( borders ) };

        if ( mSettings.mLods.mMode == renderer::MeshLodMode::eAutomatic ) {
            DrawFloatProperty( MKT_LOC( "lod_quality" ), &mSettings.mLods.mQuality, kQualityBounds, "%.2f", true );
            changed |= ImGui::IsItemDeactivatedAfterEdit();
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "lod_quality_help" ).c_str() );
        }

        changed |= DrawBar( borders, current, hasCard );
        ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "lod_now" ).c_str() ), current * kPercent ).c_str() );

        if ( borders.mCount < 2 && mSettings.mLods.mMode != renderer::MeshLodMode::eNone ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "lod_too_small" ).c_str() );
        }

        DrawLevels( mesh, borders );
        changed |= DrawVirtualGeometry( mesh );
        changed |= DrawCard( state, component );

        if ( changed ) {
            Apply();
        }

        ImGui::PopID();
    }
}
