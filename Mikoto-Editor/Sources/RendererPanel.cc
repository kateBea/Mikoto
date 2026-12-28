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

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/TimeService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorState.hh>
#include <Application/RendererTools.hh>
#include <Application/SettingsUndo.hh>

#include <Panels/RendererPanel.hh>

#include <Renderer/Core/GpuProfileSummary.hh>
#include <Renderer/Core/RenderContext.hh>
#include <Renderer/Core/RenderSystem.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    // In font sizes.
    static constexpr f32 kListWidth{ 13.0f };
    static constexpr f32 kNarrowestWidth{ 32.0f }; /**< below it the list becomes a menu */
    static constexpr f32 kTitleScale{ 1.3f };
    static constexpr f32 kPagePadding{ 0.9f };
    static constexpr f32 kStripPadding{ 0.6f };
    static constexpr f32 kTopicPadding{ 0.35f }; /**< above and below a topic's name */
    static constexpr f32 kToolbarPadding{ 0.4f }; /**< above and below the names in the switch and the search */

    // In pixels, between the strips and the settings.
    static constexpr f32 kLine{ 1.0f };

    static constexpr u32 kMeasuredFrames{ 60 };
    static constexpr f64 kMeasureSeconds{ 0.5 };

    static constexpr eastl::array<cstr, static_cast<usize>( RendererTopicGroup::eCount )> kGroupNames{
        "renderer_group_basics",
        "renderer_group_light",
        "renderer_group_effects",
        "renderer_group_editor",
    };

    // The passes of denoisers lie among those that they clean up.
    static constexpr eastl::array<eastl::string_view, 4> kDenoiserPasses{ "NRD_", "Denoiser_", "DLSS", "OIDN" };
    static constexpr eastl::string_view kDenoisingGroup{ "Denoising" };

    MKT_NODISCARD static auto GetMode( const ISceneRenderer &renderer, const SceneRenderSettings &settings ) -> RendererMode {
        return renderer.GetType() == SceneRendererType::eCompatibility ? RendererMode::eCompatibility :
               settings.mRayTracing.mPathTracingEnabled ? RendererMode::ePathTraced : RendererMode::eRaster;
    }

    // A darker part of the panel that reaches its edges: the header, the topics and the cost.
    static auto BeginStrip( const cstr id, const ImVec2 &size, const ImVec2 &padding, const ImGuiChildFlags flags = ImGuiChildFlags_None ) -> bool {
        const imgui::ImGuiScopedStyleVar inset{ ImGuiStyleVar_WindowPadding, padding };
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_Tab ) );
        const bool isVisible{ ImGui::BeginChild( id, size, flags | ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleColor();
        return isVisible;
    }

    MKT_NODISCARD static auto FindTopic( const eastl::string_view name ) -> usize {
        const auto topics{ GetRendererTopics() };
        const auto found{ eastl::find_if( topics.begin(), topics.end(), [&]( const RendererTopic &topic ) { return name == topic.mName; } ) };
        return static_cast<usize>( found - topics.begin() );
    }

    RendererPanel::RendererPanel( const RendererPanelCreateInfo &createInfo )
        : Panel{ "Renderer", "Panel", createInfo.mGroup, createInfo.mIsToggleable },
          mEditorState{ createInfo.mState },
          mOpenGpuProfiler{ createInfo.mOpenGpuProfiler },
          mTopics{ FindTopic( "renderer_topic_picture" ), FindTopic( "renderer_topic_path_tracing" ), FindTopic( "renderer_shadows" ) },
          mCosts( GetRendererTopics().size() ) {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_POWER_SETTINGS_NEW, mPanelName );
    }

    auto RendererPanel::GetTopic( const RendererMode mode ) const -> const RendererTopic & {
        return GetRendererTopics()[mTopics[static_cast<usize>( mode )]];
    }

    auto RendererPanel::OnRender( float ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( ImVec2{ 560.0f, 760.0f }, ImGuiCond_FirstUseEver );

        // The strips reach the window's edges, and each part has its own padding.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) };
        ImGui::PopStyleVar();

        if ( !isOpen ) {
            ImGui::End();
            return;
        }

        if ( !mEditorState->mEditorRenderer || !mEditorState->mEditorRenderer->IsRenderAvailable() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "renderer_scene_rendering_is_unavailable_with_the_selected_graphics_backend_you" ).c_str() );
            ImGui::End();
            return;
        }

        // The editor renderer's settings are saved with the project. Tone mapping
        // belongs to the scene and records its own step, which ends this gesture unrecorded.
        const auto capture = [this]() -> eastl::optional<eastl::string> { return CaptureProjectSettings( *mEditorState ); };
        mUndoGesture.Begin( mEditorState->mUndo, capture );

        static const SceneRenderSettings standard{};
        const auto *device{ RenderSystem::Get()->GetGpuDevice() };
        const bool hasRayPipelines{
            device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines ) &&
            device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines )
        };
        const bool isModern{ device->IsGraphicsApi( rhi::GraphicsAPI::eVulkan ) || device->IsGraphicsApi( rhi::GraphicsAPI::eD3D12 ) };

        auto &renderer{ *mEditorState->mEditorRenderer };
        auto settings{ renderer.GetSettings() };
        RendererTopicContext context{
            .mState = *mEditorState,
            .mRenderer = renderer,
            .mSettings = settings,
            .mStandard = standard,
            .mMode = GetMode( renderer, settings ),
            .mHasRayPipelines = hasRayPipelines,
            .mHasRays = hasRayPipelines && isModern,
            .mCrashTestsUnlocked = mCrashTestsUnlocked,
        };

        bool hasChanged{ DrawHeader( context ) };
        hasChanged |= DrawTopics( context );

        if ( hasChanged ) {
            GetPicking( renderer ).CancelPick();
            renderer.ApplySettings( settings );
            mEditorState->mResolution = settings.mResolution;
        }

        mUndoGesture.End( mEditorState->mUndo, capture, [this]( eastl::string before, eastl::string after ) {
            RecordProjectSettings( *mEditorState, eastl::move( before ), eastl::move( after ) );
        } );

        ImGui::End();
    }

    // What went wrong, and what still takes a moment.
    auto RendererPanel::DrawProblems() const -> void {
        const auto &renderer{ *mEditorState->mEditorRenderer };
        const auto &diagnostics{ GetDiagnostics( renderer ) };

        if ( renderer.IsPreparing() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "renderer_preparing" ).c_str() );
        }

        ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eError ) );

        // A failed rebuild keeps the previous graph running: say so, or settings look ignored.
        if ( const auto &error{ diagnostics.GetRenderStateError() }; !error.empty() ) {
            ImGui::TextWrapped( "%s %s", MKT_LOC( "renderer_settings_not_applied" ).c_str(), error.c_str() );
        }

        if ( const auto &error{ diagnostics.GetRayTracingError() }; !error.empty() ) {
            ImGui::TextWrapped( "%s", error.c_str() );
        }

        ImGui::PopStyleColor();
    }

    auto RendererPanel::IsWide() const -> bool {
        return ImGui::GetWindowWidth() >= ImGui::GetFontSize() * kNarrowestWidth;
    }

    auto RendererPanel::DrawHeader( const RendererTopicContext &context ) -> bool {
        const bool isWide{ IsWide() };
        const auto padding{ ImGui::GetFontSize() * kStripPadding };
        bool hasChanged{};

        if ( BeginStrip( "Header", {}, { padding, padding }, ImGuiChildFlags_AutoResizeY ) ) {
            hasChanged = DrawToolbar( context );

            if ( !isWide ) {
                DrawTopicChoice( context );
            }

            DrawProblems();
        }

        ImGui::EndChild();

        // What is below follows without a gap, after a line.
        const auto minimum{ ImGui::GetItemRectMin() };
        const auto maximum{ ImGui::GetItemRectMax() };
        ImGui::GetWindowDrawList()->AddRectFilled( { minimum.x, maximum.y }, { maximum.x, maximum.y + kLine }, ImGui::GetColorU32( ImGuiCol_Border ) );
        ImGui::SetCursorScreenPos( { minimum.x, maximum.y + kLine } );
        return hasChanged;
    }

    auto RendererPanel::DrawToolbar( const RendererTopicContext &context ) -> bool {
        const ImVec2 framePadding{ ImGui::GetStyle().FramePadding.x, glm::floor( ImGui::GetFontSize() * kToolbarPadding ) };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, framePadding };
        bool hasChanged{};

        if ( context.mMode != RendererMode::eCompatibility ) {
            const auto &raster{ MKT_LOC( "renderer_mode_raster" ) };
            const auto &traced{ MKT_LOC( "renderer_mode_path_traced" ) };
            const auto &missing{ MKT_LOC( "renderer_hardware_ray_tracing_is_unavailable_on_this_device_backend" ) };
            const eastl::array<imgui::widget::Segment, 2> modes{
                imgui::widget::Segment{ .mName = raster.c_str() },
                imgui::widget::Segment{
                    .mName = traced.c_str(),
                    .mHelp = context.mHasRayPipelines ? nullptr : missing.c_str(),
                    .mIsAvailable = context.mHasRayPipelines,
                },
            };
            auto &isTraced{ context.mSettings.mRayTracing.mPathTracingEnabled };
            usize mode{ isTraced ? 1u : 0u };

            if ( imgui::widget::SegmentedControl( "Mode", modes, mode ) ) {
                isTraced = mode == 1;
                hasChanged = true;
            }

            ImGui::SameLine();
        }

        imgui::widget::SearchFilter( "##Search", mSearch, MKT_LOC( "renderer_search" ), -1.0f );
        return hasChanged;
    }

    // =================================================
    // Topics

    auto RendererPanel::DrawTopics( RendererTopicContext &context ) -> bool {
        const auto &topic{ GetTopic( context.mMode ) };
        const bool isMeasured{ !mSearch.IsActive() && CanMeasure( topic ) };
        const auto fontSize{ ImGui::GetFontSize() };

        if ( IsWide() ) {
            if ( BeginStrip( "Topics", { fontSize * kListWidth, 0.0f }, { 0.0f, fontSize * kStripPadding } ) ) {
                DrawTopicList( context );
            }

            ImGui::EndChild();
            const auto maximum{ ImGui::GetItemRectMax() };
            ImGui::GetWindowDrawList()->AddRectFilled( { maximum.x, ImGui::GetItemRectMin().y }, { maximum.x + kLine, maximum.y }, ImGui::GetColorU32( ImGuiCol_Border ) );
            ImGui::SameLine( 0.0f, kLine );
        }

        // The settings, over what they cost.
        const auto costHeight{ isMeasured ? ImGui::GetFrameHeight() + fontSize * kStripPadding * 2.0f + kLine : 0.0f };
        bool hasChanged{};
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{} );
        ImGui::BeginGroup();
        ImGui::PopStyleVar();
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ fontSize * kPagePadding, fontSize * kPagePadding } );
        const bool isVisible{ ImGui::BeginChild( "Settings", { 0.0f, ImGui::GetContentRegionAvail().y - costHeight }, ImGuiChildFlags_AlwaysUseWindowPadding ) };
        ImGui::PopStyleVar();

        if ( isVisible ) {
            hasChanged = DrawSettings( context );
        }

        ImGui::EndChild();

        if ( isMeasured ) {
            const auto minimum{ ImGui::GetItemRectMin() };
            const auto maximum{ ImGui::GetItemRectMax() };
            ImGui::GetWindowDrawList()->AddRectFilled( { minimum.x, maximum.y }, { maximum.x, maximum.y + kLine }, ImGui::GetColorU32( ImGuiCol_Border ) );
            ImGui::SetCursorScreenPos( { minimum.x, maximum.y + kLine } );

            if ( BeginStrip( "Cost", {}, { fontSize * kPagePadding, fontSize * kStripPadding } ) ) {
                DrawCost( topic );
            }

            ImGui::EndChild();
        }

        ImGui::EndGroup();
        return hasChanged;
    }

    auto RendererPanel::DrawTopicList( const RendererTopicContext &context ) -> void {
        const auto topics{ GetRendererTopics() };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto inset{ fontSize * kPagePadding };
        const auto height{ ImGui::GetTextLineHeight() + fontSize * kTopicPadding * 2.0f };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const auto quiet{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{} };
        auto *draw{ ImGui::GetWindowDrawList() };
        auto &selected{ mTopics[static_cast<usize>( context.mMode )] };
        auto group{ RendererTopicGroup::eCount };

        for ( usize index{}; index < topics.size(); ++index ) {
            const auto &topic{ topics[index] };

            if ( !topic.IsIn( context.mMode ) ) {
                continue;
            }

            if ( group != topic.mGroup ) {
                if ( group != RendererTopicGroup::eCount ) {
                    ImGui::Dummy( { width, fontSize * kStripPadding } );
                }

                group = topic.mGroup;
                const auto position{ ImGui::GetCursorScreenPos() };
                draw->AddText( { position.x + inset, position.y + fontSize * kTopicPadding * 0.5f }, quiet, MKT_LOC( kGroupNames[static_cast<usize>( group )] ).c_str() );
                ImGui::Dummy( { width, ImGui::GetTextLineHeight() + fontSize * kTopicPadding } );
            }

            // The row reaches both edges, and its texts are drawn over it.
            const bool isSelected{ !mSearch.IsActive() && index == selected };
            ImGui::PushID( topic.mName );

            if ( ImGui::Selectable( "##Topic", isSelected, ImGuiSelectableFlags_None, { width, height } ) ) {
                selected = index;
                mSearch.Clear();
            }

            ImGui::PopID();
            const auto minimum{ ImGui::GetItemRectMin() };
            const auto top{ minimum.y + fontSize * kTopicPadding };
            const auto &name{ MKT_LOC( topic.mName ) };
            draw->AddText( { minimum.x + inset, top }, ImGui::GetColorU32( ImGuiCol_Text ), name.c_str() );

            // What is chosen, at the right end if there is room.
            const auto state{ topic.mGetState ? topic.mGetState( context ) : eastl::string{} };
            const auto stateWidth{ ImGui::CalcTextSize( state.c_str() ).x };

            if ( ImGui::CalcTextSize( name.c_str() ).x + stateWidth + inset * 2.5f <= width ) {
                draw->AddText( { minimum.x + width - inset - stateWidth, top }, quiet, state.c_str() );
            }
        }
    }

    auto RendererPanel::DrawTopicChoice( const RendererTopicContext &context ) -> void {
        const auto topics{ GetRendererTopics() };
        auto &selected{ mTopics[static_cast<usize>( context.mMode )] };
        ImGui::SetNextItemWidth( -1.0f );

        if ( !imgui::widget::BeginDropdown( "##Topics", MKT_LOC( topics[selected].mName ).c_str(), ImGuiComboFlags_HeightLargest ) ) {
            return;
        }

        for ( usize index{}; index < topics.size(); ++index ) {
            if ( topics[index].IsIn( context.mMode ) && ImGui::Selectable( MKT_LOC( topics[index].mName ).c_str(), index == selected ) ) {
                selected = index;
                mSearch.Clear();
            }
        }

        ImGui::EndCombo();
    }

    auto RendererPanel::DrawSettings( RendererTopicContext &context ) -> bool {
        SettingsForm form{ &mSearch };

        if ( !form.IsSearching() ) {
            const auto &topic{ GetTopic( context.mMode ) };
            ImGui::PushFont( nullptr, ImGui::GetStyle().FontSizeBase * kTitleScale );
            imgui::widget::StrongText( MKT_LOC( topic.mName ).c_str() );
            ImGui::PopFont();
            ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
            ImGui::TextWrapped( "%s", MKT_LOC( topic.mAbout ).c_str() );
            ImGui::PopStyleColor();
            ImGui::Spacing();

            form.BeginPage( topic.mName );
            topic.mDraw( form, context );
            return form.HasChanged();
        }

        for ( const auto &topic: GetRendererTopics() ) {
            if ( topic.IsIn( context.mMode ) ) {
                form.BeginPage( topic.mName );
                topic.mDraw( form, context );
            }
        }

        if ( !form.HasRows() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "renderer_search_nothing" ).c_str() );
        }

        return form.HasChanged();
    }

    // =================================================
    // Cost

    auto RendererPanel::CanMeasure( const RendererTopic &topic ) const -> bool {
        return !topic.mGpuGroups.empty() && RenderSystem::Get()->GetContext()->GetGpuProfiler().IsSupported();
    }

    auto RendererPanel::MeasureCosts() -> void {
        auto &profiler{ RenderSystem::Get()->GetContext()->GetGpuProfiler() };
        profiler.Request( GpuDetail::ePasses );

        const auto now{ TimeService::Get()->GetTime() };

        if ( now - mCostTime < kMeasureSeconds ) {
            return;
        }

        mCostTime = now;
        const auto frames{ GetNewestGpuCaptures( profiler, kMeasuredFrames ) };
        const auto summary{ SummarizeGpuProfile( frames, GetGraphInspection( *mEditorState->mEditorRenderer ).GetGpuView() ) };
        const auto topics{ GetRendererTopics() };
        eastl::fill( mCosts.begin(), mCosts.end(), 0.0 );

        for ( const auto &group: summary.mGroups ) {
            for ( const auto &pass: group.mPasses ) {
                // Parts are in the time of their pass.
                if ( pass.mDepth != 0 ) {
                    continue;
                }

                const bool isDenoiser{ eastl::any_of( kDenoiserPasses.begin(), kDenoiserPasses.end(),
                    [&]( const eastl::string_view prefix ) { return pass.mName.starts_with( prefix ); } ) };
                const auto name{ isDenoiser ? kDenoisingGroup : group.mName };

                for ( usize index{}; index < topics.size(); ++index ) {
                    const auto &groups{ topics[index].mGpuGroups };

                    if ( eastl::any_of( groups.begin(), groups.end(), [&]( const cstr candidate ) { return name == candidate; } ) ) {
                        mCosts[index] += pass.mTiming.mMedian;
                    }
                }
            }
        }
    }

    auto RendererPanel::DrawCost( const RendererTopic &topic ) -> void {
        MeasureCosts();

        const auto &button{ MKT_LOC( "renderer_open_gpu_profiler" ) };
        const auto width{ ImGui::CalcTextSize( button.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
        const auto cost{ mCosts[static_cast<usize>( &topic - GetRendererTopics().data() )] };

        ImGui::AlignTextToFramePadding();
        imgui::widget::StrongText( string::Format( "{:.2f} ms", cost ).c_str() );
        ImGui::SameLine();
        ImGui::TextDisabled( "%s", MKT_LOC( "renderer_cost" ).c_str() );
        imgui::widget::TooltipText( MKT_LOC( "renderer_cost_help" ) );

        ImGui::SameLine();

        if ( const auto space{ ImGui::GetContentRegionAvail().x - width }; space > 0.0f ) {
            ImGui::SetCursorPosX( ImGui::GetCursorPosX() + space );
        }

        if ( ImGui::Button( button.c_str() ) && mOpenGpuProfiler ) {
            mOpenGpuProfiler();
        }
    }

}// namespace mikoto::editor
