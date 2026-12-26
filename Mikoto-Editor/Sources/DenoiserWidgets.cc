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

#include <iterator>

#include <Core/String.hh>
#include <Core/Types.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Math/Math.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Text/LocalizationService.hh>

#include <Application/DenoiserWidgets.hh>
#include <Application/RendererRows.hh>
#include <Application/RendererTools.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr i32 kMaxHistoryFrames{ 63 };
    static constexpr i32 kMinSmoothingPasses{ 2 };
    static constexpr i32 kMaxSmoothingPasses{ 8 };
    static constexpr f32 kMinDisocclusion{ 0.001f };
    static constexpr f32 kMaxDisocclusion{ 0.1f };

    // The line between compared pictures, in font sizes.
    static constexpr f32 kLineWidth{ 0.12f };
    static constexpr f32 kLineGrabWidth{ 0.8f };
    static constexpr f32 kLineHandleRadius{ 0.5f };
    static constexpr ImU32 kLineColor{ IM_COL32( 255, 255, 255, 230 ) };
    static constexpr ImU32 kLineShadowColor{ IM_COL32( 0, 0, 0, 140 ) };

    // One name of a dropdown per value of its enum, in the same order.
    template<typename Enum, usize Count>
    static auto DrawChoice( cstr id, Enum &value, const eastl::string ( &names )[Count] ) -> bool {
        const auto selected{ static_cast<usize>( value ) };
        bool hasChanged{};

        if ( ImGui::BeginCombo( id, selected < Count ? names[selected].c_str() : "" ) ) {
            for ( usize index{}; index < Count; ++index ) {
                if ( ImGui::Selectable( names[index].c_str(), index == selected ) ) {
                    value = static_cast<Enum>( index );
                    hasChanged = true;
                }
            }

            ImGui::EndCombo();
        }

        return hasChanged;
    }

    static auto DrawDenoiserSwitch( cstr id, cstr label, cstr help, bool &value ) -> bool {
        RendererControlRow( MKT_LOC( label ).c_str() );
        const bool hasChanged{ imgui::widget::ToggleSwitch( id, value ) };
        imgui::widget::TooltipText( MKT_LOC( help ) );
        return hasChanged;
    }

    auto GetDenoiserName( const DenoiserBackend backend ) -> eastl::string {
        switch ( backend ) {
            case DenoiserBackend::eNrd:
                return "NRD";
            case DenoiserBackend::eOidn:
                return "OIDN";
            case DenoiserBackend::eDlss:
                return "DLSS Ray Reconstruction";
            case DenoiserBackend::eAutomatic:
                return MKT_LOC( "denoiser_automatic" );
        }

        return {};
    }

    static auto GetComparisonName( const DenoiserComparison comparison ) -> eastl::string {
        switch ( comparison ) {
            case DenoiserComparison::eOff:
                return MKT_LOC( "denoiser_compare_off" );
            case DenoiserComparison::eNoisy:
                return MKT_LOC( "denoiser_compare_noisy" );
            case DenoiserComparison::eAccumulated:
                return MKT_LOC( "denoiser_compare_accumulated" );
            case DenoiserComparison::eNrd:
                return GetDenoiserName( DenoiserBackend::eNrd );
            case DenoiserComparison::eOidn:
                return GetDenoiserName( DenoiserBackend::eOidn );
            case DenoiserComparison::eDlss:
                return GetDenoiserName( DenoiserBackend::eDlss );
        }

        return {};
    }

    auto DrawDenoiserComparisonChoice( DenoiserSettings &denoiser ) -> bool {
        const eastl::string names[]{
            GetComparisonName( DenoiserComparison::eOff ),
            GetComparisonName( DenoiserComparison::eNoisy ),
            GetComparisonName( DenoiserComparison::eAccumulated ),
            GetComparisonName( DenoiserComparison::eNrd ),
            GetComparisonName( DenoiserComparison::eOidn ),
            GetComparisonName( DenoiserComparison::eDlss ),
        };

        return DrawChoice( "##denoiser_comparison", denoiser.mComparison, names );
    }

    static auto DrawNrdSettings( DenoiserSettings &denoiser ) -> bool {
        bool hasChanged{};
        ImGui::SeparatorText( "NRD" );

        if ( !MIKOTO_ENABLE_NRD ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "denoiser_not_in_build" ).c_str() );
            return false;
        }

        if ( !BeginRendererRows( "NrdSettings" ) ) {
            return false;
        }

        const eastl::string methods[]{ "REBLUR", "RELAX" };
        RendererControlRow( MKT_LOC( "denoiser_nrd_method" ).c_str() );
        hasChanged |= DrawChoice( "##nrd_method", denoiser.mType, methods );
        imgui::widget::TooltipText( MKT_LOC( "denoiser_nrd_method_help" ) );

        i32 history{ as<i32>( denoiser.mHistoryFrames ) };
        RendererControlRow( MKT_LOC( "denoiser_history" ).c_str() );
        hasChanged |= ImGui::SliderInt( "##nrd_history", &history, 1, kMaxHistoryFrames );
        denoiser.mHistoryFrames = as<u32>( history );

        i32 fastHistory{ as<i32>( denoiser.mFastHistoryFrames ) };
        RendererControlRow( MKT_LOC( "denoiser_fast_history" ).c_str() );
        hasChanged |= ImGui::SliderInt( "##nrd_fast_history", &fastHistory, 1, history );
        denoiser.mFastHistoryFrames = as<u32>( fastHistory );

        if ( denoiser.mType == DenoiserType::eRelax ) {
            i32 passes{ as<i32>( denoiser.mAtrousIterations ) };
            RendererControlRow( MKT_LOC( "denoiser_smoothing_passes" ).c_str() );
            hasChanged |= ImGui::SliderInt( "##nrd_smoothing_passes", &passes, kMinSmoothingPasses, kMaxSmoothingPasses );
            denoiser.mAtrousIterations = as<u32>( passes );
        }

        RendererControlRow( MKT_LOC( "denoiser_disocclusion" ).c_str() );
        hasChanged |= ImGui::SliderFloat( "##nrd_disocclusion", &denoiser.mDisocclusionThreshold, kMinDisocclusion, kMaxDisocclusion, "%.3f" );
        imgui::widget::TooltipText( MKT_LOC( "denoiser_disocclusion_help" ) );

        hasChanged |= DrawDenoiserSwitch( "##nrd_light_changes", "denoiser_light_changes", "denoiser_light_changes_help", denoiser.mResponsiveHistory );
        hasChanged |= DrawDenoiserSwitch( "##nrd_fireflies", "denoiser_fireflies", "denoiser_fireflies_help", denoiser.mAntiFirefly );
        ImGui::EndTable();
        return hasChanged;
    }

    static auto DrawOidnSettings( DenoiserSettings &denoiser ) -> bool {
        bool hasChanged{};
        ImGui::SeparatorText( "OIDN" );

        if ( !MIKOTO_ENABLE_OIDN || RenderSystem::Get()->GetGpuDevice()->GetGraphicsApi() != rhi::GraphicsAPI::eVulkan ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "denoiser_needs_vulkan" ).c_str() );
            return false;
        }

        if ( BeginRendererRows( "OidnSettings" ) ) {
            const eastl::string qualities[]{ MKT_LOC( "denoiser_quality_fast" ), MKT_LOC( "denoiser_quality_balanced" ), MKT_LOC( "denoiser_quality_high" ) };
            RendererControlRow( MKT_LOC( "renderer_quality" ).c_str() );
            hasChanged |= DrawChoice( "##oidn_quality", denoiser.mOidnQuality, qualities );
            ImGui::EndTable();
        }

        return hasChanged;
    }

    static auto DrawDlssSettings( const ISceneRenderer &renderer, DenoiserSettings &denoiser ) -> bool {
        bool hasChanged{};
        ImGui::SeparatorText( "DLSS Ray Reconstruction" );

        if ( !BeginRendererRows( "DlssSettings" ) ) {
            return false;
        }

        const auto input{ GetDiagnostics( renderer ).GetTraceDimensions() };
        const auto output{ rhi::GetRenderDimensions( renderer.GetRenderResolution() ) };
        RendererMetricRow( MKT_LOC( "denoiser_dlss_sizes" ).c_str(), string::Format( "{} x {} > {} x {}", input.x, input.y, output.x, output.y ).c_str() );

        const eastl::string sizes[]{ MKT_LOC( "denoiser_dlss_native" ), MKT_LOC( "denoiser_dlss_optimal" ), MKT_LOC( "denoiser_dlss_minimum" ), MKT_LOC( "denoiser_dlss_maximum" ) };
        RendererControlRow( MKT_LOC( "denoiser_dlss_input" ).c_str() );
        hasChanged |= DrawChoice( "##dlss_input", denoiser.mDlssInputResolution, sizes );
        imgui::widget::TooltipText( MKT_LOC( "denoiser_dlss_input_help" ) );

        struct Preset {
            rhi::RayReconstructionPreset mValue{};
            cstr mName{};
        };

        constexpr Preset kPresets[]{
            { rhi::RayReconstructionPreset::eDefault, "Default" },
            { rhi::RayReconstructionPreset::eD, "D" },
            { rhi::RayReconstructionPreset::eE, "E" },
            { rhi::RayReconstructionPreset::eF, "F" },
        };

        cstr selected{ kPresets[0].mName };

        for ( const auto &preset: kPresets ) {
            if ( preset.mValue == denoiser.mDlssPreset ) {
                selected = preset.mName;
            }
        }

        RendererControlRow( MKT_LOC( "denoiser_dlss_model" ).c_str() );

        if ( ImGui::BeginCombo( "##dlss_model", selected ) ) {
            for ( const auto &preset: kPresets ) {
                if ( ImGui::Selectable( preset.mName, preset.mValue == denoiser.mDlssPreset ) ) {
                    denoiser.mDlssPreset = preset.mValue;
                    hasChanged = true;
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::TooltipText( MKT_LOC( "denoiser_dlss_model_help" ) );
        ImGui::EndTable();
        ImGui::TextWrapped( "%s", MKT_LOC( "denoiser_dlss_needs" ).c_str() );
        return hasChanged;
    }

    auto DrawDenoiserSettings( const ISceneRenderer &renderer, SceneRenderSettings &settings ) -> bool {
        auto &denoiser{ settings.mDenoiser };
        const auto &diagnostics{ GetDiagnostics( renderer ) };
        bool hasChanged{};

        if ( BeginRendererRows( "DenoiserSettings" ) ) {
            RendererControlRow( MKT_LOC( "renderer_enabled" ).c_str() );
            hasChanged |= imgui::widget::ToggleSwitch( "##denoiser_enabled", denoiser.mEnabled );

            const eastl::string backends[]{ GetDenoiserName( DenoiserBackend::eNrd ), GetDenoiserName( DenoiserBackend::eOidn ),
                GetDenoiserName( DenoiserBackend::eDlss ), GetDenoiserName( DenoiserBackend::eAutomatic ) };
            RendererControlRow( MKT_LOC( "denoiser_backend" ).c_str() );
            hasChanged |= DrawChoice( "##denoiser_backend", denoiser.mBackend, backends );
            imgui::widget::TooltipText( MKT_LOC( "denoiser_backend_help" ) );

            const auto state{ renderer.IsPreparing() ? "denoiser_state_preparing" : diagnostics.IsDenoiserActive() ? "denoiser_state_active" : "denoiser_state_off" };
            RendererMetricRow( MKT_LOC( "denoiser_state" ).c_str(), MKT_LOC( state ).c_str() );

            ImGui::BeginDisabled( !settings.mRayTracing.mPathTracingEnabled );
            RendererControlRow( MKT_LOC( "denoiser_still_views" ).c_str() );
            hasChanged |= ImGui::DragScalar( "##denoiser_still_views", ImGuiDataType_U32, &denoiser.mHandOffSamples, 1.0f, nullptr,
                &DenoiserSettings::kMaxHandOffSamples, denoiser.mHandOffSamples == 0 ? MKT_LOC( "denoiser_compare_off" ).c_str() : "%u spp" );
            imgui::widget::TooltipText( MKT_LOC( "denoiser_still_views_help" ) );

            hasChanged |= DrawDenoiserSwitch( "##denoiser_clear_surfaces", "denoiser_clear_surfaces", "denoiser_clear_surfaces_help", denoiser.mFollowsClearSurfaces );
            ImGui::EndDisabled();
            hasChanged |= DrawDenoiserSwitch( "##denoiser_fewer_samples", "denoiser_fewer_samples", "denoiser_fewer_samples_help", denoiser.mAdaptiveSampling );

            RendererControlRow( MKT_LOC( "denoiser_compare" ).c_str() );
            hasChanged |= DrawDenoiserComparisonChoice( denoiser );
            imgui::widget::TooltipText( MKT_LOC( "denoiser_compare_help" ) );

            RendererControlRow( MKT_LOC( "denoiser_memory" ).c_str() );

            if ( ImGui::Button( ( MKT_LOC( "denoiser_forget" ) + "##denoiser_forget" ).c_str() ) ) {
                ++denoiser.mResetRevision;
                hasChanged = true;
            }

            ImGui::EndTable();
        }

        // Only what runs has settings to look at. Automatic is one of these two.
        const bool isAutomatic{ denoiser.mBackend == DenoiserBackend::eAutomatic };
        const auto isShown{ [&denoiser]( const DenoiserBackend backend ) {
            auto enabled{ denoiser };
            enabled.mEnabled = true;
            return enabled.Uses( backend );
        } };

        if ( isAutomatic || isShown( DenoiserBackend::eDlss ) ) {
            hasChanged |= DrawDlssSettings( renderer, denoiser );
        }

        if ( isAutomatic || isShown( DenoiserBackend::eNrd ) ) {
            hasChanged |= DrawNrdSettings( denoiser );
        }

        if ( isShown( DenoiserBackend::eOidn ) ) {
            hasChanged |= DrawOidnSettings( denoiser );
        }

        return hasChanged;
    }

    auto DrawDenoiserComparisonLine( ISceneRenderer &renderer, const ImVec2 &minimum, const ImVec2 &maximum ) -> bool {
        auto settings{ renderer.GetSettings() };
        auto &denoiser{ settings.mDenoiser };
        const f32 width{ maximum.x - minimum.x };

        if ( !denoiser.mEnabled || denoiser.mComparison == DenoiserComparison::eOff || settings.mView.mFinalImage != FinalImageType::eTonemap_Output ||
             width <= 0.0f || !GetDiagnostics( renderer ).IsDenoiserActive() ) {
            return false;
        }

        const f32 fontSize{ ImGui::GetFontSize() };
        const f32 grab{ fontSize * kLineGrabWidth };
        const f32 x{ minimum.x + width * denoiser.mComparisonLine };
        const ImVec2 cursor{ ImGui::GetCursorScreenPos() };

        ImGui::SetCursorScreenPos( { x - grab * 0.5f, minimum.y } );
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "##DenoiserComparisonLine", { grab, maximum.y - minimum.y } );
        const bool isHeld{ ImGui::IsItemActive() };
        const bool isHovered{ ImGui::IsItemHovered() };
        ImGui::SetCursorScreenPos( cursor );
        ImGui::Dummy( {} );

        if ( isHeld || isHovered ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
        }

        if ( isHeld && ImGui::IsMouseDragging( ImGuiMouseButton_Left, 0.0f ) ) {
            denoiser.mComparisonLine = glm::clamp( ( ImGui::GetMousePos().x - minimum.x ) / width, 0.0f, 1.0f );
            renderer.ApplySettings( settings );
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        const f32 thickness{ fontSize * kLineWidth };
        const ImVec2 handle{ x, ( minimum.y + maximum.y ) * 0.5f };
        draw->PushClipRect( minimum, maximum, true );
        draw->AddLine( { x, minimum.y }, { x, maximum.y }, kLineShadowColor, thickness * 2.0f );
        draw->AddLine( { x, minimum.y }, { x, maximum.y }, kLineColor, thickness );
        draw->AddCircleFilled( handle, fontSize * kLineHandleRadius, kLineColor );
        draw->AddCircle( handle, fontSize * kLineHandleRadius, kLineShadowColor );

        // What stands on each side, at the foot of the line.
        const auto left{ GetComparisonName( denoiser.mComparison ) };
        const auto right{ GetDenoiserName( denoiser.mBackend ) };
        const f32 y{ maximum.y - fontSize * 2.0f };
        const auto addName{ [&]( const eastl::string &name, const f32 position ) {
            const ImVec2 size{ ImGui::CalcTextSize( name.c_str() ) };
            const f32 padding{ fontSize * 0.3f };
            draw->AddRectFilled( { position - padding, y - padding }, { position + size.x + padding, y + size.y + padding }, kLineShadowColor, padding );
            draw->AddText( { position, y }, kLineColor, name.c_str() );
        } };
        addName( left, x - grab - ImGui::CalcTextSize( left.c_str() ).x );
        addName( right, x + grab );
        draw->PopClipRect();
        return isHeld || isHovered;
    }
}// namespace mikoto::editor
