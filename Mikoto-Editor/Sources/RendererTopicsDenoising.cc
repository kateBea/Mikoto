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


#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/DenoiserWidgets.hh>
#include <Application/RendererTools.hh>
#include <Application/RendererTopics.hh>

#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u32 kMaxHistoryFrames{ 63 };
    static constexpr SettingCountRange kSmoothingPasses{ .mMinimum = 2, .mMaximum = 8 };
    static constexpr SettingRange kDisocclusion{ .mMinimum = 0.001f, .mMaximum = 0.1f, .mFormat = "%.3f" };

    // The names of rhi::RayReconstructionPreset, whose numbers have gaps.
    struct DlssModel {
        rhi::RayReconstructionPreset mPreset{};
        cstr mName{};
    };

    static constexpr DlssModel kDlssModels[]{
        { rhi::RayReconstructionPreset::eDefault, "Default" },
        { rhi::RayReconstructionPreset::eD, "D" },
        { rhi::RayReconstructionPreset::eE, "E" },
        { rhi::RayReconstructionPreset::eF, "F" },
    };

    auto GetDenoisingState( const RendererTopicContext &context ) -> eastl::string {
        const auto &denoiser{ context.mSettings.mDenoiser };

        if ( !denoiser.mEnabled ) {
            return MKT_LOC( "renderer_state_off" );
        }

        // The full name of DLSS is too long for the list.
        return denoiser.mBackend == DenoiserBackend::eDlss ? eastl::string{ "DLSS" } : GetDenoiserName( denoiser.mBackend );
    }

    static auto DrawDlss( SettingsForm &form, const RendererTopicContext &context ) -> void {
        auto &denoiser{ context.mSettings.mDenoiser };
        const auto &standard{ context.mStandard.mDenoiser };
        const auto input{ GetDiagnostics( context.mRenderer ).GetTraceDimensions() };
        const auto output{ rhi::GetRenderDimensions( context.mRenderer.GetRenderResolution() ) };

        form.Heading( "denoiser_dlss" );
        form.List( "denoiser_dlss_input", denoiser.mDlssInputResolution, standard.mDlssInputResolution, "denoiser_dlss_inputs", "denoiser_dlss_input_help" );
        form.Metric( "denoiser_dlss_sizes", string::Format( "{} x {} > {} x {}", input.x, input.y, output.x, output.y ) );

        form.Row( "denoiser_dlss_model", denoiser.mDlssPreset == standard.mDlssPreset, "denoiser_dlss_model_help",
            [&] {
                cstr selected{ kDlssModels[0].mName };

                for ( const auto &model: kDlssModels ) {
                    if ( model.mPreset == denoiser.mDlssPreset ) {
                        selected = model.mName;
                    }
                }

                if ( !imgui::widget::BeginDropdown( "##Value", selected ) ) {
                    return false;
                }

                bool isEdited{};

                for ( const auto &model: kDlssModels ) {
                    if ( ImGui::Selectable( model.mName, model.mPreset == denoiser.mDlssPreset ) ) {
                        denoiser.mDlssPreset = model.mPreset;
                        isEdited = true;
                    }
                }

                ImGui::EndCombo();
                return isEdited;
            },
            [&] { denoiser.mDlssPreset = standard.mDlssPreset; } );

        form.Note( MKT_LOC( "denoiser_dlss_needs" ) );
    }

    static auto DrawNrd( SettingsForm &form, DenoiserSettings &denoiser, const DenoiserSettings &standard ) -> void {
        form.Heading( "denoiser_nrd" );

        if ( !MIKOTO_ENABLE_NRD ) {
            form.Note( MKT_LOC( "denoiser_not_in_build" ) );
            return;
        }

        form.List( "denoiser_nrd_method", denoiser.mType, standard.mType, "denoiser_nrd_methods", "denoiser_nrd_method_help" );
        form.Count( "denoiser_history", denoiser.mHistoryFrames, standard.mHistoryFrames, { .mMinimum = 1, .mMaximum = kMaxHistoryFrames } );
        form.Count( "denoiser_fast_history", denoiser.mFastHistoryFrames, standard.mFastHistoryFrames, { .mMinimum = 1, .mMaximum = denoiser.mHistoryFrames } );

        if ( denoiser.mType == DenoiserType::eRelax ) {
            form.Count( "denoiser_smoothing_passes", denoiser.mAtrousIterations, standard.mAtrousIterations, kSmoothingPasses );
        }

        form.Slider( "denoiser_disocclusion", denoiser.mDisocclusionThreshold, standard.mDisocclusionThreshold, kDisocclusion, "denoiser_disocclusion_help" );
        form.Switch( "denoiser_light_changes", denoiser.mResponsiveHistory, standard.mResponsiveHistory, "denoiser_light_changes_help" );
        form.Switch( "denoiser_fireflies", denoiser.mAntiFirefly, standard.mAntiFirefly, "denoiser_fireflies_help" );
    }

    static auto DrawOidn( SettingsForm &form, DenoiserSettings &denoiser, const DenoiserSettings &standard ) -> void {
        form.Heading( "denoiser_oidn" );

        if ( !MIKOTO_ENABLE_OIDN || !RenderSystem::Get()->GetGpuDevice()->IsGraphicsApi( rhi::GraphicsAPI::eVulkan ) ) {
            form.Note( MKT_LOC( "denoiser_needs_vulkan" ) );
            return;
        }

        form.List( "renderer_quality", denoiser.mOidnQuality, standard.mOidnQuality, "denoiser_oidn_qualities" );
    }

    auto DrawDenoisingTopic( SettingsForm &form, RendererTopicContext &context ) -> void {
        auto &denoiser{ context.mSettings.mDenoiser };
        const auto &standard{ context.mStandard.mDenoiser };
        const bool isActive{ GetDiagnostics( context.mRenderer ).IsDenoiserActive() };

        form.Switch( "renderer_enabled", denoiser.mEnabled, standard.mEnabled );
        form.List( "denoiser_backend", denoiser.mBackend, standard.mBackend, "denoiser_backends", "denoiser_backend_help" );
        form.Metric( "denoiser_state", MKT_LOC( context.mRenderer.IsPreparing() ? "denoiser_state_preparing" : isActive ? "denoiser_state_active" : "denoiser_state_off" ) );

        form.Row( "denoiser_compare", denoiser.mComparison == standard.mComparison, "denoiser_compare_help",
            [&] { return DrawDenoiserComparisonChoice( denoiser ); }, [&] { denoiser.mComparison = standard.mComparison; } );

        if ( context.mMode == RendererMode::ePathTraced ) {
            form.Row( "denoiser_still_views", denoiser.mHandOffSamples == standard.mHandOffSamples, "denoiser_still_views_help",
                [&] {
                    return ImGui::DragScalar( "##Value", ImGuiDataType_U32, &denoiser.mHandOffSamples, 1.0f, nullptr, &DenoiserSettings::kMaxHandOffSamples,
                        denoiser.mHandOffSamples == 0 ? MKT_LOC( "denoiser_compare_off" ).c_str() : "%u spp" );
                },
                [&] { denoiser.mHandOffSamples = standard.mHandOffSamples; } );
        }

        // Only what runs has settings to look at. Automatic is one of these two.
        const bool isAutomatic{ denoiser.mBackend == DenoiserBackend::eAutomatic };
        const auto isShown{ [&denoiser]( const DenoiserBackend backend ) {
            auto enabled{ denoiser };
            enabled.mEnabled = true;
            return enabled.Uses( backend );
        } };

        if ( isAutomatic || isShown( DenoiserBackend::eDlss ) ) {
            DrawDlss( form, context );
        }

        form.BeginAdvanced();

        if ( context.mMode == RendererMode::ePathTraced ) {
            form.Switch( "denoiser_clear_surfaces", denoiser.mFollowsClearSurfaces, standard.mFollowsClearSurfaces, "denoiser_clear_surfaces_help" );
        }

        form.Switch( "denoiser_fewer_samples", denoiser.mAdaptiveSampling, standard.mAdaptiveSampling, "denoiser_fewer_samples_help" );

        if ( form.Action( "denoiser_memory", "denoiser_forget" ) ) {
            ++denoiser.mResetRevision;
            form.MarkChanged();
        }

        if ( isAutomatic || isShown( DenoiserBackend::eNrd ) ) {
            DrawNrd( form, denoiser, standard );
        }

        if ( isShown( DenoiserBackend::eOidn ) ) {
            DrawOidn( form, denoiser, standard );
        }
    }

}// namespace mikoto::editor
