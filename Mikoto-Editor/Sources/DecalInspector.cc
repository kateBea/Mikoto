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

#include <algorithm>
#include <string>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <Core/String.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <Text/LocalizationService.hh>

#include <Application/DecalInspector.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    static constexpr core::f32 kMinDecalSize{ 1e-3f };
    static constexpr core::f32 kSizeSpeed{ 0.01f };
    static constexpr core::f32 kFadeSpeed{ 0.1f };
    static constexpr core::f32 kUvSpeed{ 0.01f };
    static constexpr core::f32 kMaxEmissionStrength{ 100.0f };
    static constexpr core::f32 kMaxAngle{ 180.0f };
    static constexpr core::f32 kMaxDistance{ 100'000.0f };
    static constexpr core::i32 kSortOrderSpeed{ 1 };

    struct DecalChannelOption {
        core::u32 mBit{};
        const char *mKey{};
    };

    static constexpr eastl::array<DecalChannelOption, scene::kDecalChannelCount> kChannels{ {
        { scene::kDecalChannelColor, "decal_channel_color" },
        { scene::kDecalChannelNormal, "decal_channel_normal" },
        { scene::kDecalChannelRoughness, "decal_channel_roughness" },
        { scene::kDecalChannelMetallic, "decal_channel_metallic" },
        { scene::kDecalChannelOcclusion, "decal_channel_occlusion" },
        { scene::kDecalChannelEmission, "decal_channel_emission" },
    } };

    struct DecalResponsePreset {
        core::u32 mChannels{};
        const char *mKey{};
    };

    // Unreal's Decal Response presets; any other mix shows as custom.
    static constexpr eastl::array<DecalResponsePreset, 4> kResponsePresets{ {
        { scene::kDecalChannelAll, "decal_response_all" },
        { scene::kDecalChannelColor | scene::kDecalChannelNormal, "decal_response_color_normal" },
        { scene::kDecalChannelColor, "decal_response_color" },
        { 0u, "decal_response_none" },
    } };

    static constexpr eastl::array<const char *, scene::kDecalTextureCount> kTextureKeys{ "decal_base_color", "decal_normal", "decal_orm", "decal_emission" };

    // Switches as a striped list, one to a row: the label left, the switch right, as the mesh's
    // Geometry tables lay out their rows.
    static auto BeginSwitchTable( const char *id ) -> bool {
        if ( !ImGui::BeginTable( id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            return false;
        }

        ImGui::TableSetupColumn( "##Label", ImGuiTableColumnFlags_WidthStretch );
        ImGui::TableSetupColumn( "##Switch", ImGuiTableColumnFlags_WidthFixed, imgui::widget::GetToggleSwitchWidth() );
        return true;
    }

    static auto DrawSwitchRow( eastl::string_view label, bool &value ) -> bool {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( label.data(), label.data() + label.size() );
        ImGui::TableNextColumn();
        ImGui::PushID( label.data(), label.data() + label.size() );
        const bool changed{ imgui::widget::ToggleSwitch( "##Switch", value ) };
        ImGui::PopID();
        return changed;
    }

    // One switch per decal channel.
    static auto DrawChannelSwitches( core::u32 &channels ) -> bool {
        bool changed{};

        if ( !BeginSwitchTable( "##Channels" ) ) {
            return false;
        }

        for ( const auto &channel: kChannels ) {
            bool enabled{ ( channels & channel.mBit ) != 0 };

            if ( DrawSwitchRow( MKT_LOC( channel.mKey ), enabled ) ) {
                channels = enabled ? channels | channel.mBit : channels & ~channel.mBit;
                changed = true;
            }
        }

        ImGui::EndTable();
        return changed;
    }

    // The path carried by a Content Browser payload, or empty.
    static auto AcceptPath( const char *payloadType ) -> filesystem::Path {
        if ( const auto *payload{ ImGui::AcceptDragDropPayload( payloadType ) };
             payload && payload->Data && payload->DataSize > 1 && static_cast<const char *>( payload->Data )[payload->DataSize - 1] == '\0' ) {
            return filesystem::Path{ static_cast<const char *>( payload->Data ) };
        }

        return {};
    }

    // A path field: typed and confirmed with Enter, or dropped from the Content Browser.
    static auto DrawPathField( const char *label, filesystem::Path &path, const char *payloadType, const char *helpKey ) -> bool {
        std::string text{ path.GetC_Str() };
        bool changed{};

        if ( ImGui::InputText( PropertyLabel( label ).c_str(), &text, ImGuiInputTextFlags_EnterReturnsTrue ) ) {
            path = filesystem::Path{ text.c_str() };
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( helpKey ).c_str() );

        if ( ImGui::BeginDragDropTarget() ) {
            if ( auto dropped{ AcceptPath( payloadType ) }; !dropped.IsEmpty() ) {
                path = dropped;
                changed = true;
            }

            ImGui::EndDragDropTarget();
        }

        return changed;
    }

    static auto DrawLayerMask( const char *id, core::u32 &layers ) -> bool {
        bool changed{};
        ImGui::PushID( id );

        if ( BeginSwitchTable( "##Layers" ) ) {
            for ( core::u32 layer{}; layer < scene::kDecalLayerCount; ++layer ) {
                bool enabled{ ( layers & ( 1u << layer ) ) != 0 };
                const auto label{ string::Format( fmt::runtime( MKT_LOC( "decal_layer" ).c_str() ), layer + 1 ) };

                if ( DrawSwitchRow( label, enabled ) ) {
                    layers = enabled ? layers | ( 1u << layer ) : layers & ~( 1u << layer );
                    changed = true;
                }
            }

            ImGui::EndTable();
        }

        ImGui::PopID();
        return changed;
    }

    static constexpr eastl::array<const char *, 3> kFrameSourceKeys{ "decal_frame_source_none", "decal_frame_source_grid", "decal_frame_source_sheet" };
    static constexpr eastl::array<const char *, 3> kMeshDecalModeKeys{ "mesh_decal_mode_none", "mesh_decal_mode_blended", "mesh_decal_mode_buffer" };
    static constexpr core::i32 kMaxGridCells{ 64 };
    static constexpr core::i32 kMaxFrame{ 4096 };
    static constexpr core::f32 kMaxFramesPerSecond{ 120.0f };

    // Atlas frames and the flipbook ( scene::DecalFrames ).
    static auto DrawFrames( scene::DecalFrames &frames ) -> bool {
        bool changed{};

        if ( !ImGui::TreeNode( MKT_LOC( "decal_frames" ).c_str() ) ) {
            return false;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_frames_help" ).c_str() );
        auto source{ static_cast<core::i32>( frames.mSource ) };
        const auto preview{ MKT_LOC( kFrameSourceKeys[static_cast<core::usize>( source )] ) };

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "decal_frame_source" ) ).c_str(), preview.c_str() ) ) {
            for ( core::usize index{}; index < kFrameSourceKeys.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( kFrameSourceKeys[index] ).c_str(), static_cast<core::usize>( source ) == index ) ) {
                    frames.mSource = static_cast<scene::DecalFrameSource>( index );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        if ( frames.mSource == scene::DecalFrameSource::eGrid ) {
            core::i32 cells[2]{ static_cast<core::i32>( frames.mColumns ), static_cast<core::i32>( frames.mRows ) };

            if ( ImGui::SliderInt2( PropertyLabel( MKT_LOC( "decal_frame_grid" ) ).c_str(), cells, 1, kMaxGridCells ) ) {
                frames.mColumns = static_cast<core::u32>( std::max( cells[0], 1 ) );
                frames.mRows = static_cast<core::u32>( std::max( cells[1], 1 ) );
                changed = true;
            }
        }
        else if ( frames.mSource == scene::DecalFrameSource::eSheet ) {
            changed |= DrawPathField( MKT_LOC( "decal_frame_sheet" ).c_str(), frames.mSheet, "CONTENT_BROWSER_TEXT_PROJECT", "decal_frame_sheet_help" );

            std::string name{ frames.mFrameName.c_str() };
            if ( ImGui::InputText( PropertyLabel( MKT_LOC( "decal_frame_name" ) ).c_str(), &name, ImGuiInputTextFlags_EnterReturnsTrue ) ) {
                frames.mFrameName = name.c_str();
                changed = true;
            }
        }

        if ( frames.mSource != scene::DecalFrameSource::eNone ) {
            auto first{ static_cast<core::i32>( frames.mFirstFrame ) };
            auto count{ static_cast<core::i32>( frames.mFrameCount ) };

            if ( ImGui::DragInt( PropertyLabel( MKT_LOC( "decal_first_frame" ) ).c_str(), &first, 1.0f, 0, kMaxFrame ) ) {
                frames.mFirstFrame = static_cast<core::u32>( std::max( first, 0 ) );
                changed = true;
            }

            if ( ImGui::DragInt( PropertyLabel( MKT_LOC( "decal_frame_count" ) ).c_str(), &count, 1.0f, 1, kMaxFrame ) ) {
                frames.mFrameCount = static_cast<core::u32>( std::max( count, 1 ) );
                changed = true;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_frame_count_help" ).c_str() );

            if ( frames.mFrameCount > 1 ) {
                changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_frames_per_second" ) ).c_str(), &frames.mFramesPerSecond, 0.0f, kMaxFramesPerSecond );
                changed |= DrawSwitchProperty( MKT_LOC( "decal_frame_loop" ), frames.mLoop );
            }
        }

        ImGui::TreePop();
        return changed;
    }

    // The look: textures, blending, fades. Shared by assets and decals without one.
    static auto DrawSettings( scene::DecalSettings &settings ) -> bool {
        bool changed{};

        // A material replaces the textures: it draws through the DBuffer.
        changed |= DrawPathField( MKT_LOC( "decal_material" ).c_str(), settings.mMaterial, "CONTENT_BROWSER_TEXT_MATERIAL", "decal_material_help" );

        if ( settings.mMaterial.IsEmpty() ) {
            for ( core::usize slot{}; slot < scene::kDecalTextureCount; ++slot ) {
                const auto label{ string::Format( "{}##DecalTexture{}", MKT_LOC( kTextureKeys[slot] ).c_str(), slot ) };
                changed |= DrawPathField( label.c_str(), settings.mTextures[slot], "CONTENT_BROWSER_TEXT_IMAGE", "decal_texture_help" );
            }
        }

        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_albedo_mix" ) ).c_str(), &settings.mAlbedoMix, 0.0f, 1.0f );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_albedo_mix_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_normal_strength" ) ).c_str(), &settings.mNormalStrength, 0.0f, 2.0f );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_emission_strength" ) ).c_str(), &settings.mEmissionStrength, 0.0f, kMaxEmissionStrength );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_roughness" ) ).c_str(), &settings.mRoughness, 0.0f, 1.0f );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_metallic" ) ).c_str(), &settings.mMetallic, 0.0f, 1.0f );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_orm_values_help" ).c_str() );

        ImGui::TextUnformatted( MKT_LOC( "decal_channels" ).c_str() );

        changed |= DrawChannelSwitches( settings.mChannels );

        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_angle_fade_start" ) ).c_str(), &settings.mAngleFadeStart, 0.0f, kMaxAngle, "%.0f°" );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_angle_fade_end" ) ).c_str(), &settings.mAngleFadeEnd, 0.0f, kMaxAngle, "%.0f°" );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_angle_fade_help" ).c_str() );
        changed |= ImGui::SliderFloat( PropertyLabel( MKT_LOC( "decal_depth_fade" ) ).c_str(), &settings.mDepthFade, 0.0f, 1.0f );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_depth_fade_help" ).c_str() );
        changed |= ImGui::DragFloat2( PropertyLabel( MKT_LOC( "decal_tiling" ) ).c_str(), &settings.mTiling.x, kUvSpeed );
        changed |= ImGui::DragFloat2( PropertyLabel( MKT_LOC( "decal_offset" ) ).c_str(), &settings.mOffset.x, kUvSpeed );
        changed |= DrawSwitchProperty( MKT_LOC( "decal_affects_transparent" ), settings.mAffectsTransparent );
        changed |= DrawFrames( settings.mFrames );

        return changed;
    }

    auto DecalInspector::DrawDecal( scene::DecalComponent &decal, EditorState &state, core::u64 actorID ) -> bool {
        bool changed{};
        ImGui::PushID( "DecalInspector" );

        // The asset, and saving this decal's look as one.
        changed |= DrawPathField( MKT_LOC( "decal_asset" ).c_str(), decal.mAsset, kDecalDragPayload, "decal_asset_help" );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_SAVE, MKT_LOC( "decal_save_as_asset" ).c_str() ).c_str() ) ) {
            const auto current{ decal.mAsset.IsEmpty() ? nullptr : scene::DecalAsset::Load( decal.mAsset ) };
            const auto look{ current ? current->GetSettings() : decal.mSettings };
            const auto path{ filesystem::SaveFileDialog( "Decal.mktdecal", { { MKT_LOC( "decal_asset" ).c_str(), "mktdecal" } } ) };

            if ( !path.IsEmpty() && scene::DecalAsset::Save( path, look ) ) {
                decal.mAsset = path;
                changed = true;
            }
        }

        ImGui::SameLine();

        // The viewport moves the decal onto the next surface clicked ( ViewportPanel ).
        const bool placing{ state.mDecalPlacementID == actorID };
        const auto placeLabel{ string::Format( "{} {}", ICON_MD_ADS_CLICK, MKT_LOC( placing ? "decal_placing" : "decal_place_on_surface" ).c_str() ) };

        if ( ImGui::Button( placeLabel.c_str() ) ) {
            state.mDecalPlacementID = placing ? 0 : actorID;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_place_help" ).c_str() );
        ImGui::Separator();

        const auto asset{ decal.mAsset.IsEmpty() ? nullptr : scene::DecalAsset::Load( decal.mAsset ) };

        // The box and how this decal stacks.
        if ( ImGui::DragFloat3( PropertyLabel( MKT_LOC( "decal_size" ) ).c_str(), &decal.mSize.x, kSizeSpeed, kMinDecalSize, kMaxDistance ) ) {
            decal.mSize = glm::max( decal.mSize, core::float3{ kMinDecalSize } );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_size_help" ).c_str() );
        changed |= imgui::widget::ColorEdit4( PropertyLabel( MKT_LOC( "decal_tint" ) ).c_str(), decal.mTint );
        changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "decal_sort_order" ) ).c_str(), &decal.mSortOrder, kSortOrderSpeed );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_sort_order_help" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "decal_fade_distance" ) ).c_str(), &decal.mFadeDistance, kFadeSpeed, 0.0f, kMaxDistance );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_fade_distance_help" ).c_str() );
        changed |= ImGui::DragFloat( PropertyLabel( MKT_LOC( "decal_fade_length" ) ).c_str(), &decal.mFadeLength, kFadeSpeed, 0.0f, kMaxDistance );

        // The decal's own frame of an atlas ( -1 keeps the look's ).
        if ( ( asset ? asset->GetSettings() : decal.mSettings ).mFrames.mSource != scene::DecalFrameSource::eNone ) {
            changed |= ImGui::DragInt( PropertyLabel( MKT_LOC( "decal_frame" ) ).c_str(), &decal.mFrame, 1.0f, -1, kMaxFrame );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_frame_help" ).c_str() );
        }

        ImGui::TextUnformatted( MKT_LOC( "decal_layers" ).c_str() );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_layers_help" ).c_str() );
        changed |= DrawLayerMask( "DecalLayers", decal.mLayers );
        ImGui::Separator();

        // The look: the asset's, saved as it changes, or this decal's own.
        if ( asset ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "decal_editing_asset" ).c_str() );
            auto settings{ asset->GetSettings() };

            if ( DrawSettings( settings ) ) {
                ( void )scene::DecalAsset::Save( asset->GetPath(), settings );
            }
        }
        else {
            changed |= DrawSettings( decal.mSettings );
        }

        ImGui::PopID();
        return changed;
    }

    auto DecalInspector::DrawDecalResponse( core::u32 &channels, const bool header ) -> bool {
        bool changed{};
        ImGui::PushID( "DecalResponse" );

        // Its own group, open when the material takes fewer than every channel.
        if ( header ) {
            const bool open{ ImGui::CollapsingHeader( imgui::widget::LocalizedLabel( "decal_response", "DecalResponse" ).c_str(),
                channels != scene::kDecalChannelAll ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None ) };
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_response_help" ).c_str() );

            if ( !open ) {
                ImGui::PopID();
                return false;
            }
        }

        const auto *current{ eastl::find_if( kResponsePresets.begin(), kResponsePresets.end(),
            [&]( const DecalResponsePreset &preset ) { return preset.mChannels == channels; } ) };
        const auto preview{ current != kResponsePresets.end() ? MKT_LOC( current->mKey ) : MKT_LOC( "decal_response_custom" ) };

        // Inside a table row the row names it; under the header it is the preset.
        if ( !header ) {
            ImGui::SetNextItemWidth( -1.0f );
        }

        if ( ImGui::BeginCombo( header ? PropertyLabel( imgui::widget::LocalizedLabel( "decal_response_preset", "Preset" ) ).c_str() : "##Preset", preview.c_str() ) ) {
            for ( const auto &preset: kResponsePresets ) {
                if ( ImGui::Selectable( MKT_LOC( preset.mKey ).c_str(), preset.mChannels == channels ) ) {
                    changed = preset.mChannels != channels;
                    channels = preset.mChannels;
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "decal_response_help" ).c_str() );
        changed |= DrawChannelSwitches( channels );

        ImGui::PopID();
        return changed;
    }

    auto DecalInspector::DrawDecalLayers( const char *id, core::u32 &layers ) -> bool {
        return DrawLayerMask( id, layers );
    }

    auto DecalInspector::DrawMeshDecals( scene::MeshComponent &mesh ) -> bool {
        bool changed{};
        ImGui::PushID( "MeshDecals" );

        const auto mode{ static_cast<core::usize>( mesh.GetDecalMeshMode() ) };

        if ( ImGui::BeginCombo( PropertyLabel( MKT_LOC( "mesh_decal_mesh" ) ).c_str(), MKT_LOC( kMeshDecalModeKeys[mode] ).c_str() ) ) {
            for ( core::usize index{}; index < kMeshDecalModeKeys.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( kMeshDecalModeKeys[index] ).c_str(), mode == index ) ) {
                    mesh.SetDecalMeshMode( static_cast<scene::MeshComponent::DecalMeshMode>( index ) );
                    changed = true;
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "mesh_decal_mesh_help" ).c_str() );

        // A DBuffer mesh decal writes only the channels ticked.
        if ( mesh.GetDecalMeshMode() == scene::MeshComponent::DecalMeshMode::eBuffer ) {
            auto channels{ mesh.GetDecalMeshChannels() };

            if ( DrawChannelSwitches( channels ) ) {
                mesh.SetDecalMeshChannels( channels );
                changed = true;
            }
        }

        // A mesh decal receives no projected decals.
        if ( mesh.IsDecalMesh() ) {
            ImGui::PopID();
            return changed;
        }

        const bool automatic{ mesh.GetDecalLayers() == scene::MeshComponent::kDecalLayersAutomatic };
        bool chooseLayers{ !automatic };

        if ( DrawSwitchProperty( MKT_LOC( "mesh_decal_layers" ), chooseLayers ) ) {
            mesh.SetDecalLayers( chooseLayers ? ( mesh.IsSkinned() ? 0u : scene::kDecalLayerDefault ) : scene::MeshComponent::kDecalLayersAutomatic );
            changed = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "mesh_decal_layers_help" ).c_str() );

        if ( chooseLayers ) {
            auto layers{ mesh.GetDecalLayers() == scene::MeshComponent::kDecalLayersAutomatic ? 0u : mesh.GetDecalLayers() };

            if ( DrawLayerMask( "Layers", layers ) ) {
                mesh.SetDecalLayers( layers );
                changed = true;
            }
        }

        ImGui::PopID();
        return changed;
    }

}// namespace mikoto::editor
