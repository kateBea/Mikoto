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

#include <Core/Core.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Math/Math.hh>

#include <Physics/PhysicsStep.hh>

#include <Renderer/Rhi/Utility.hh>

#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/ExecutionOrderEditor.hh>
#include <Application/GameClassesEditor.hh>
#include <Application/RendererTopics.hh>
#include <Application/ScriptClassCatalog.hh>
#include <Application/SettingsForm.hh>

#include <Panels/PreferencesPanel.hh>

// The pages of the project. What they show is in the project's file, and changes only while no game runs.

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr usize kBytesPerMegabyte{ 1024 * 1024 };
    static constexpr u32 kLargestTextureLimit{ 16384 }; /**< in megabytes */

    // =================================================
    // Renderer

    // What games can run with, on every platform: the project is the same on all of them.
    static constexpr eastl::array kProjectApis{ renderer::rhi::GraphicsAPI::eVulkan, renderer::rhi::GraphicsAPI::eD3D12 };

    MKT_NODISCARD static auto DrawProjectApis( eastl::optional<renderer::rhi::GraphicsAPI> &api ) -> bool {
        const auto &automatic{ MKT_LOC( "project_api_automatic" ) };

        if ( !imgui::widget::BeginDropdown( "##Value", api ? renderer::rhi::GetGraphicsApiName( *api ) : automatic.c_str() ) ) {
            return false;
        }

        bool hasChanged{};

        if ( ImGui::Selectable( automatic.c_str(), !api ) ) {
            api.reset();
            hasChanged = true;
        }

        for ( const auto choice: kProjectApis ) {
            if ( ImGui::Selectable( renderer::rhi::GetGraphicsApiName( choice ), api == choice ) ) {
                api = choice;
                hasChanged = true;
            }
        }

        ImGui::EndCombo();
        return hasChanged;
    }

    auto PreferencesPanel::DrawProjectApi( SettingsForm &form ) -> void {
        const auto &commands{ mState->mCommands };

        if ( !commands.mGetProjectGraphicsApi || !commands.mSetProjectGraphicsApi ) {
            return;
        }

        const SettingsForm::Enabled isEditable{ form, mState->mHasProject && !mState->mRuntimeActive };
        auto api{ commands.mGetProjectGraphicsApi() };

        if ( form.Row( "project_api", !api, "project_api_help", [&] { return DrawProjectApis( api ); }, [&] { api.reset(); } ) ) {
            commands.mSetProjectGraphicsApi( api );
        }

        if ( api && renderer::rhi::IsGraphicsApiAvailable( *api ) && DrawApiRestart( form, *api ) && commands.mRestartWithProjectApi ) {
            commands.mRestartWithProjectApi();
        }
    }

    // The Renderer panel's topics without what waits behind Advanced there. Both show the same settings.
    auto PreferencesPanel::DrawRenderer( SettingsForm &form ) -> void {
        // First, and without a renderer too: that may be why somebody wants another one.
        DrawProjectApi( form );

        if ( !mState->mEditorRenderer || !mState->mEditorRenderer->IsRenderAvailable() ) {
            form.Note( MKT_LOC( "renderer_scene_rendering_is_unavailable_with_the_selected_graphics_backend_you" ) );
            return;
        }

        auto settings{ mState->mEditorRenderer->GetSettings() };
        bool crashTestsUnlocked{};
        auto context{ MakeRendererTopicContext( *mState, settings, crashTestsUnlocked ) };

        if ( context.mMode != RendererMode::eCompatibility ) {
            auto &isTraced{ settings.mRayTracing.mPathTracingEnabled };
            const SettingsForm::Enabled hasRays{ form, context.mHasRayPipelines };
            const eastl::array modes{
                imgui::widget::Segment{ .mName = MKT_LOC( "renderer_mode_raster" ).c_str() },
                imgui::widget::Segment{ .mName = MKT_LOC( "renderer_mode_path_traced" ).c_str() },
            };
            usize mode{ isTraced ? 1u : 0u };

            if ( form.Segments( "preferences_drawn_by", modes, mode, 0 ) ) {
                isTraced = mode == 1;
            }
        }

        if ( form.Action( "preferences_all_renderer_settings", "preferences_open_renderer" ) ) {
            mOpenRenderer();
        }

        if ( !form.IsSearching() ) {
            form.LeaveOutAdvanced();
        }

        for ( const auto &topic: GetRendererTopics() ) {
            if ( topic.IsIn( context.mMode ) && topic.mGroup != RendererTopicGroup::eEditor ) {
                form.BeginPage( topic.mName, true );
                topic.mDraw( form, context );
            }
        }

        if ( form.HasChanged() ) {
            ApplyRendererSettings( *mState, settings );
        }
    }

    // =================================================
    // Textures and physics

    auto PreferencesPanel::DrawTextures( SettingsForm &form ) -> void {
        static constexpr SettingCountRange kLimitRange{
            .mMaximum = kLargestTextureLimit,
            .mFormat = "%.0f MB",
        };

        const auto &commands{ mState->mCommands };

        {
            const SettingsForm::Enabled isEditable{ form, mState->mHasProject && !mState->mRuntimeActive && commands.mSetTextureCompression };
            bool isCompressed{ commands.mGetTextureCompression && commands.mGetTextureCompression() };

            if ( form.Switch( "preferences_compress_textures", isCompressed, false, "preferences_compression_load_help" ) ) {
                commands.mSetTextureCompression( isCompressed );
            }
        }

        // Applies to what is on the screen; textures that came whole are streamed once they are loaded anew.
        form.Heading( "preferences_texture_memory" );
        form.Note( MKT_LOC( "preferences_texture_memory_help" ) );
        auto &residency{ mState->mTextureResidency };
        const asset::ResidencySettings standard{};
        ( void )form.Switch( "preferences_stream_textures", residency.mStreamTextures, standard.mStreamTextures );
        const SettingsForm::Enabled isStreaming{ form, residency.mStreamTextures };
        auto limit{ as<u32>( residency.mTextureLimitBytes / kBytesPerMegabyte ) };
        auto range{ kLimitRange };

        if ( limit == 0 ) {
            range.mFormat = MKT_LOC( "preferences_texture_limit_automatic" ).c_str();
        }

        if ( form.Count( "preferences_texture_limit", limit, as<u32>( standard.mTextureLimitBytes / kBytesPerMegabyte ), range ) ) {
            residency.mTextureLimitBytes = as<usize>( limit ) * kBytesPerMegabyte;
        }
    }

    auto PreferencesPanel::DrawPhysics( SettingsForm &form ) -> void {
        static constexpr SettingCountRange kStepRange{
            .mMinimum = physics::kMinFixedStepRate,
            .mMaximum = physics::kMaxFixedStepRate,
        };

        const auto &commands{ mState->mCommands };

        {
            const SettingsForm::Enabled isEditable{ form, mState->mHasProject && !mState->mRuntimeActive && commands.mSetPhysicsStepRate };
            u32 rate{ commands.mGetPhysicsStepRate ? commands.mGetPhysicsStepRate() : physics::kDefaultFixedStepRate };

            if ( form.Count( "preferences_physics_step_rate", rate, physics::kDefaultFixedStepRate, kStepRange, "preferences_physics_step_rate_help" ) ) {
                commands.mSetPhysicsStepRate( rate );
            }
        }

        if ( form.Action( "preferences_which_layers_collide", "preferences_tags_and_layers" ) ) {
            mPage = PageName::eTagsAndLayers;
            mSearch.Clear();
        }
    }

    // =================================================
    // Input, tags and layers

    auto PreferencesPanel::DrawInput( SettingsForm &form ) -> void {
        form.Block( [this] {
            const auto &commands{ mState->mCommands };
            const auto *actions{ commands.mGetInputActions ? commands.mGetInputActions() : nullptr };

            if ( !actions ) {
                return;
            }

            if ( auto edited{ mInputActions.Draw( *actions, !mState->mRuntimeActive && commands.mSetInputActions ) } ) {
                commands.mSetInputActions( eastl::move( *edited ) );
            }
        } );
    }

    auto PreferencesPanel::DrawTagsAndLayers( SettingsForm &form ) -> void {
        const auto &commands{ mState->mCommands };
        const auto *table{ commands.mGetTagsAndLayers ? commands.mGetTagsAndLayers() : nullptr };

        if ( !table ) {
            return;
        }

        const bool isEditable{ !mState->mRuntimeActive && commands.mSetTagsAndLayers };
        eastl::optional<scene::TagsAndLayers> edited{};
        form.Heading( "preferences_tags" );
        form.Block( [&] { edited = mTagsAndLayers.DrawTags( *table, isEditable ); } );
        form.Heading( "preferences_layers_and_collisions" );
        form.Block( [&] {
            if ( auto layers{ mTagsAndLayers.DrawLayers( *table, isEditable ) } ) {
                edited = eastl::move( layers );
            }
        } );

        if ( edited ) {
            commands.mSetTagsAndLayers( eastl::move( *edited ) );
        }
    }

    // =================================================
    // Scripts

    auto PreferencesPanel::DrawScripts( SettingsForm &form ) -> void {
        const auto &commands{ mState->mCommands };

        // Reading the classes takes a while, and there is no standard value here.
        if ( !form.IsDrawing() || !commands.mGetExecutionOrder || !commands.mGetGameClasses ) {
            return;
        }

        auto &catalog{ ScriptClassCatalog::Get() };
        catalog.Refresh();
        form.Heading( "preferences_execution_order" );
        form.Note( MKT_LOC( "preferences_execution_order_help" ) );
        form.Block( [&] {
            const bool isEditable{ mState->mHasProject && !mState->mRuntimeActive && commands.mSetExecutionOrder };

            if ( auto edited{ ExecutionOrderEditor::Draw( commands.mGetExecutionOrder(), catalog.GetClasses(), isEditable ) } ) {
                commands.mSetExecutionOrder( eastl::move( *edited ) );
            }
        } );

        // The project's, then what the open scene has instead, which is saved with it.
        form.Heading( "preferences_game_classes" );
        form.Note( MKT_LOC( "preferences_game_classes_help" ) );

        if ( const auto *classes{ commands.mGetGameClasses() } ) {
            const SettingsForm::Enabled isEditable{ form, !mState->mRuntimeActive && commands.mSetGameClasses };

            if ( auto edited{ GameClassesEditor::DrawProject( form, *classes, catalog.GetClasses() ) } ) {
                commands.mSetGameClasses( *edited );
            }
        }

        if ( auto *scene{ mState->mActiveScene } ) {
            const SettingsForm::Enabled isEditable{ form, !mState->mRuntimeActive };
            form.Heading( "preferences_scene_game_rules" );

            if ( auto edited{ GameClassesEditor::DrawScene( form, scene->GetGameRules(), catalog.GetClasses() ) } ) {
                scene->SetGameRules( *edited );
                mState->mHasUnsavedChanges = true;
            }
        }
    }

    // =================================================
    // Platform

    // Only the platform to look at can be changed; the rest shows what a build will ask for.
    auto PreferencesPanel::DrawPlatform( SettingsForm &form ) -> void {
        using imgui::widget::Segment;
        static constexpr eastl::array kPlatforms{ Segment{ .mName = "Windows" }, Segment{ .mName = "Linux" }, Segment{ .mName = "Android" } };
        static constexpr eastl::array kBuilds{ Segment{ .mName = "Debug" }, Segment{ .mName = "Release" } };
        static constexpr usize kWindows{ 0 };
        static constexpr usize kAndroid{ 2 };

        if ( !form.IsDrawing() ) {
            return;
        }

        {
            // It only picks what to look at, so the project hasn't changed.
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
            ( void )form.Row( "platform_preview", true, nullptr, [this] {
                ( void )imgui::widget::SegmentedControl( "##Value", kPlatforms, mPlatformPreview );
                return false;
            }, [] {} );
        }

        const bool isAndroid{ mPlatformPreview == kAndroid };
        const SettingsForm::Enabled isReady{ form, false };
        const auto &commands{ mState->mCommands };
        const auto api{ mPlatformPreview == kWindows && commands.mGetProjectGraphicsApi ? commands.mGetProjectGraphicsApi() : eastl::nullopt };
        form.Metric( "platform_graphics_api", renderer::rhi::GetGraphicsApiName( api.value_or( renderer::rhi::GraphicsAPI::eVulkan ) ) );
        form.Metric( "platform_architecture", isAndroid ? "ARM64" : "x86_64" );
        usize build{ 1 };
        ( void )form.Segments( "platform_configuration", kBuilds, build );

        if ( isAndroid ) {
            form.Metric( "platform_android_tools", MKT_LOC( "platform_not_configured" ) );
        }

        bool packagesAssets{ true };
        bool hasDebugSymbols{};
        ( void )form.Switch( "platform_package_assets", packagesAssets, packagesAssets );
        ( void )form.Switch( "platform_debug_symbols", hasDebugSymbols, hasDebugSymbols );
    }

}// namespace mikoto::editor
