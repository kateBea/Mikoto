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


#include <EASTL/array.h>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>

#include <Text/LocalizationService.hh>

#include <Assets/SmokeClip.hh>

#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Atmosphere/Smoke.hh>

#include <Scene/Actor.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SmokeComponent.hh>
#include <Scene/World.hh>

#include <Application/PropertyWidgets.hh>
#include <Application/SmokeInspector.hh>

namespace mikoto::editor {

    static constexpr ImVec4 kWarningColor{ 1.0f, 0.72f, 0.3f, 1.0f };
    static constexpr core::f32 kMaxMetres{ 1'000.0f };
    static constexpr core::f32 kMegabyte{ 1'048'576.0f };

    struct SmokePreset {
        const char *mNameKey{};
        scene::SmokeLook mLook{};
        scene::SmokeMotion mMotion{};
        scene::SmokeSource mSource{};
    };

    static auto GetPresets() -> const eastl::array<SmokePreset, 4> & {
        static const eastl::array<SmokePreset, 4> kPresets{
            SmokePreset{
                .mNameKey = "smoke_preset_chimney",
                .mLook = { .mColor = core::float3{ 0.55f }, .mDensity = 7.0f },
                .mSource = { .mRadius = 0.4f, .mHeat = 0.9f },
            },
            SmokePreset{
                .mNameKey = "smoke_preset_fire",
                .mLook = { .mColor = core::float3{ 0.25f }, .mDensity = 5.0f, .mFire = 4'000.0f },
                .mMotion = { .mLift = 7.0f, .mSwirl = 0.5f, .mTurbulence = 2.5f, .mCooling = 1.4f, .mFading = 0.35f },
                .mSource = { .mRadius = 0.6f, .mVelocity = { 0.0f, 0.5f, 0.0f }, .mDensity = 0.6f, .mUnevenness = 0.6f },
            },
            SmokePreset{
                .mNameKey = "smoke_preset_steam",
                .mLook = { .mColor = core::float3{ 0.97f }, .mDensity = 3.0f, .mAnisotropy = 0.5f },
                .mMotion = { .mLift = 5.0f, .mTurbulence = 1.5f, .mCooling = 0.8f, .mFading = 0.5f },
                .mSource = { .mRadius = 0.3f, .mVelocity = { 0.0f, 3.0f, 0.0f }, .mDensity = 0.7f },
            },
            SmokePreset{
                .mNameKey = "smoke_preset_dust",
                .mLook = { .mColor = { 0.72f, 0.6f, 0.45f }, .mDensity = 2.5f, .mAnisotropy = 0.4f },
                .mMotion = { .mLift = 0.0f, .mTurbulence = 1.2f, .mWind = 2.0f, .mFading = 0.1f },
                .mSource = { .mRadius = 0.8f, .mVelocity = core::float3{ 0.0f }, .mDensity = 0.5f, .mHeat = 0.0f, .mUnevenness = 0.7f },
            },
        };
        return kPresets;
    }

    static auto DrawPresets( scene::SmokeComponent &smoke ) -> bool {
        if ( !ImGui::BeginCombo( PropertyLabel( MKT_LOC( "smoke_preset" ) ).c_str(), MKT_LOC( "fog_preset_choose" ).c_str() ) ) {
            return false;
        }

        bool isChosen{};

        for ( const auto &preset: GetPresets() ) {
            if ( ImGui::Selectable( MKT_LOC( preset.mNameKey ).c_str() ) ) {
                auto source{ preset.mSource };
                source.mPosition = { 0.0f, source.mRadius + 0.5f - 0.5f * smoke.mSize.y, 0.0f };
                smoke.mLook = preset.mLook;
                smoke.mMotion = preset.mMotion;
                smoke.mSources = { source };
                smoke.Restart();
                isChosen = true;
            }
        }

        ImGui::EndCombo();
        return isChosen;
    }

    static auto DrawFloat( const char *key, core::f32 &value, const core::float2 &bounds, const char *format, const bool hasHelp = true ) -> bool {
        const bool isChanged{ DrawFloatProperty( MKT_LOC( key ), &value, bounds, format, true ) };

        if ( hasHelp ) {
            imgui::widget::ItemTooltip( "%s", MKT_LOC( string::Format( "{}_help", key ) ).c_str() );
        }

        return isChanged;
    }

    static auto DrawLook( scene::SmokeLook &look, const bool hasHeat ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "smoke_look" ).c_str() );
        isChanged |= DrawColorProperty( MKT_LOC( "smoke_color" ), &look.mColor.x );
        isChanged |= DrawFloat( "smoke_density", look.mDensity, { 0.0f, 100.0f }, "%.2f /m" );
        isChanged |= DrawFloat( "smoke_anisotropy", look.mAnisotropy, { -0.9f, 0.9f }, "%.2f" );

        if ( hasHeat ) {
            isChanged |= DrawFloat( "smoke_fire", look.mFire, { 0.0f, 100'000.0f }, "%.0f" );
        }

        isChanged |= DrawSwitchProperty( MKT_LOC( "smoke_casts_shadows" ), look.mCastsShadows );
        isChanged |= DrawSwitchProperty( MKT_LOC( "smoke_receives_shadows" ), look.mReceivesShadows );
        return isChanged;
    }

    static auto DrawMotion( scene::SmokeMotion &motion ) -> bool {
        bool isChanged{};
        ImGui::SeparatorText( MKT_LOC( "smoke_motion" ).c_str() );
        isChanged |= DrawFloat( "smoke_lift", motion.mLift, { -20.0f, 50.0f }, "%.2f m/s\xC2\xB2" );
        isChanged |= DrawFloat( "smoke_swirl", motion.mSwirl, { 0.0f, 2.0f }, "%.2f" );
        isChanged |= DrawFloat( "smoke_turbulence", motion.mTurbulence, { 0.0f, 20.0f }, "%.2f m/s\xC2\xB2" );
        isChanged |= DrawFloat( "smoke_wind", motion.mWind, { 0.0f, 20.0f }, "%.2f /s" );
        isChanged |= DrawFloat( "smoke_cooling", motion.mCooling, { 0.0f, 20.0f }, "%.2f /s" );
        isChanged |= DrawFloat( "smoke_fading", motion.mFading, { 0.0f, 20.0f }, "%.2f /s" );

        int iterations{ static_cast<int>( motion.mIterations ) };

        if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "smoke_iterations" ) ).c_str(), &iterations, 1, static_cast<int>( scene::kMaxSmokeIterations ) ) ) {
            motion.mIterations = static_cast<core::u32>( iterations );
            isChanged = true;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "smoke_iterations_help" ).c_str() );
        return isChanged;
    }

    static auto DrawSources( scene::SmokeComponent &smoke ) -> bool {
        bool isChanged{};
        core::usize removed{ smoke.mSources.size() };
        ImGui::SeparatorText( MKT_LOC( "smoke_sources" ).c_str() );

        for ( core::usize index{}; index < smoke.mSources.size(); ++index ) {
            auto &source{ smoke.mSources[index] };
            ImGui::PushID( static_cast<int>( index ) );
            const bool isOpen{ imgui::widget::Header( "Source", string::Format( "{} {}", MKT_LOC( "smoke_source" ), index + 1 ).c_str(),
                ImGuiTreeNodeFlags_AllowOverlap | ( smoke.mSources.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None ) ) };
            ImGui::SameLine( ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() );

            if ( imgui::widget::IconButton( "##remove", ICON_MD_DELETE, ImVec2{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
                removed = index;
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "smoke_source_remove" ).c_str() );

            if ( isOpen ) {
                isChanged |= DrawFloatVectorProperty( MKT_LOC( "smoke_source_position" ), &source.mPosition.x, 3, { -kMaxMetres, kMaxMetres }, "%.2f", true );
                isChanged |= DrawFloat( "smoke_source_radius", source.mRadius, { scene::kMinSmokeVoxelSize, 100.0f }, "%.2f m", false );
                isChanged |= DrawFloatVectorProperty( MKT_LOC( "smoke_source_velocity" ), &source.mVelocity.x, 3, { -100.0f, 100.0f }, "%.2f", true );
                isChanged |= DrawFloat( "smoke_source_spread", source.mSpread, { -100.0f, 100.0f }, "%.2f m/s" );
                isChanged |= DrawFloat( "smoke_source_density", source.mDensity, { 0.0f, 1.0f }, "%.2f" );
                isChanged |= DrawFloat( "smoke_source_heat", source.mHeat, { 0.0f, 1.0f }, "%.2f" );
                isChanged |= DrawFloat( "smoke_source_unevenness", source.mUnevenness, { 0.0f, 1.0f }, "%.2f" );
            }

            ImGui::PopID();
        }

        if ( removed < smoke.mSources.size() ) {
            smoke.mSources.erase( smoke.mSources.begin() + static_cast<std::ptrdiff_t>( removed ) );
            isChanged = true;
        }

        ImGui::BeginDisabled( smoke.mSources.size() >= scene::kMaxSmokeSources );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_ADD, MKT_LOC( "smoke_source_add" ) ).c_str() ) ) {
            smoke.mSources.push_back( smoke.mSources.empty() ? scene::SmokeSource{} : smoke.mSources.back() );
            isChanged = true;
        }

        ImGui::EndDisabled();
        return isChanged;
    }

    auto SmokeInspector::DrawClip( scene::SmokeComponent &smoke, const core::u64 actor ) -> bool {
        using enum graphics::SmokeClipImport::State;
        bool isChanged{};

        const auto choose{ [&]( const filesystem::Path &path ) {
            smoke.mClip = path;
            smoke.Restart();
            isChanged = true;
        } };

        const eastl::string caption{ smoke.mClip.IsEmpty() ? MKT_LOC( "smoke_clip_none" ) : eastl::string{ smoke.mClip.GetFilename() } };

        if ( ImGui::Button( string::Format( "{}{}", caption, PropertyLabel( MKT_LOC( "smoke_clip" ) ) ).c_str() ) ) {
            const auto selected{ filesystem::OpenFileDialog( { { MKT_LOC( "smoke_clip" ).c_str(), "mktsmoke" } } ) };

            if ( !selected.IsEmpty() ) {
                choose( selected );
            }
        }

        const bool isImporting{ mImport && mImport->GetState() == eRunning };
        ImGui::SameLine();
        ImGui::BeginDisabled( isImporting );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_FILE_DOWNLOAD, MKT_LOC( "smoke_import" ) ).c_str() ) ) {
            if ( const auto selected{ filesystem::OpenFileDialog( { { "OpenVDB", "vdb" } } ) }; !selected.IsEmpty() ) {
                mSettings.mSource = selected;
                mActor = actor;
                mImport.reset();
            }
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "smoke_import_help" ).c_str() );

        if ( mActor == actor && !mSettings.mSource.IsEmpty() && !mImport ) {
            int side{ static_cast<int>( mSettings.mMaxSide ) };
            imgui::widget::ReadOnlyField( "##ImportFile", mSettings.mSource.GetFilename() );
            imgui::widget::TooltipText( mSettings.mSource.GetC_Str() );
            DrawFloat( "smoke_import_rate", mSettings.mFramesPerSecond, { 1.0f, 240.0f }, "%.2f", false );

            if ( ImGui::SliderInt( PropertyLabel( MKT_LOC( "smoke_import_side" ) ).c_str(), &side, 32, static_cast<int>( asset::kMaxSmokeSide ) ) ) {
                mSettings.mMaxSide = static_cast<core::u32>( side );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "smoke_import_side_help" ).c_str() );
            DrawFloat( "smoke_import_scale", mSettings.mScale, { 0.0001f, 10'000.0f }, "%.4f" );
            DrawSwitchProperty( MKT_LOC( "smoke_import_z_up" ), mSettings.mIsZUp );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "smoke_import_z_up_help" ).c_str() );

            if ( ImGui::Button( MKT_LOC( "smoke_import_start" ).c_str() ) ) {
                mImport = eastl::make_unique<graphics::SmokeClipImport>( mSettings );
            }
        }

        if ( !mImport || mActor != actor ) {
            return isChanged;
        }

        switch ( mImport->GetState() ) {
            case eRunning:
                ImGui::ProgressBar( mImport->GetProgress(), { -1.0f, 0.0f } );
                break;
            case eDone:
                choose( mImport->GetTarget() );
                mSettings.mSource = {};
                mImport.reset();
                break;
            case eFailed:
                ImGui::PushStyleColor( ImGuiCol_Text, kWarningColor );
                ImGui::TextWrapped( "%s", string::Format( "{} {}", ICON_MD_WARNING, mImport->GetError() ).c_str() );
                ImGui::PopStyleColor();
                break;
        }

        return isChanged;
    }

    // What it takes: voxels and memory, or why there is nothing to see.
    static auto DrawState( const scene::World &world, const scene::SmokeComponent &smoke, const core::u64 actor ) -> void {
        const auto *smokes{ world.GetRenderState()->FindExtension<graphics::SmokeWorld>() };
        const auto *volume{ smokes ? smokes->Find( actor ) : nullptr };

        if ( volume && volume->GetClip() && volume->GetClip()->HasFailed() && !smoke.mClip.IsEmpty() ) {
            ImGui::PushStyleColor( ImGuiCol_Text, kWarningColor );
            ImGui::TextWrapped( "%s", string::Format( "{} {}", ICON_MD_WARNING, MKT_LOC( "smoke_clip_unreadable" ) ).c_str() );
            ImGui::PopStyleColor();
            return;
        }

        if ( volume && volume->GetBytes() != 0 ) {
            const auto voxels{ volume->GetBricks() * asset::kSmokeBrickSide };
            ImGui::TextDisabled( "%s", string::Format( "{} x {} x {}, {:.2f} m, {:.1f} MB", voxels.x, voxels.y, voxels.z, volume->GetVoxelSize(),
                static_cast<core::f32>( volume->GetBytes() ) / kMegabyte ).c_str() );
        }
    }

    auto SmokeInspector::DrawSmoke( scene::World &world, scene::Actor &actor ) -> bool {
        auto &smoke{ actor.GetComponent<scene::SmokeComponent>() };
        const auto id{ static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() ) };
        const auto modes{ string::Format( "{}{}{}{}", MKT_LOC( "smoke_mode_simulated" ), '\0', MKT_LOC( "smoke_mode_clip" ), '\0' ) };
        bool isChanged{};
        int mode{ static_cast<int>( smoke.mMode ) };
        ImGui::PushID( "Smoke" );

        if ( DrawComboProperty( MKT_LOC( "smoke_mode" ), &mode, modes.c_str() ) ) {
            smoke.mMode = static_cast<scene::SmokeMode>( mode );
            isChanged = true;
        }

        if ( smoke.mMode == scene::SmokeMode::eClip ) {
            isChanged |= DrawClip( smoke, id );
            isChanged |= DrawFloat( "smoke_speed", smoke.mSpeed, { 0.0f, 10.0f }, "%.2f", false );
            isChanged |= DrawSwitchProperty( MKT_LOC( "smoke_loops" ), smoke.mIsLooping );
        }
        else {
            isChanged |= DrawPresets( smoke );
            isChanged |= DrawFloatVectorProperty( MKT_LOC( "smoke_size" ), &smoke.mSize.x, 3, { 8.0f * scene::kMinSmokeVoxelSize, kMaxMetres }, "%.2f", true );
            isChanged |= DrawFloat( "smoke_voxel_size", smoke.mVoxelSize, { scene::kMinSmokeVoxelSize, 10.0f }, "%.3f m" );
        }

        DrawState( world, smoke, id );

        if ( ImGui::Button( string::Format( "{} {}", ICON_MD_REPLAY, MKT_LOC( "smoke_restart" ) ).c_str() ) ) {
            smoke.Restart();
        }

        ImGui::SameLine();

        if ( imgui::widget::ToggleIconButton( "##pause", ICON_MD_PAUSE, smoke.mIsPaused, ImVec2{ ImGui::GetFrameHeight(), ImGui::GetFrameHeight() } ) ) {
            smoke.mIsPaused = !smoke.mIsPaused;
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "smoke_pause" ).c_str() );

        isChanged |= DrawLook( smoke.mLook, true );

        if ( smoke.mMode == scene::SmokeMode::eSimulated ) {
            isChanged |= DrawMotion( smoke.mMotion );
            isChanged |= DrawSources( smoke );
        }

        if ( isChanged ) {
            smoke.Sanitize();
        }

        ImGui::PopID();
        return isChanged;
    }
}// namespace mikoto::editor
