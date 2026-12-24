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

#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>

#include <Filesystem/File.hh>

#include <Platform/CoreEvents.hh>

#include <Assets/AssetRegistryService.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/ImGuiService.hh>

#include <Layers/TextDebugLayer.hh>

#include <Application/EditorPaths.hh>
#include <Application/RendererTools.hh>

namespace mikoto::editor {
    using namespace core;
    using namespace renderer;
    using namespace renderer::rhi;
    using namespace scene;

    // Inside the preview folder.
    static constexpr core::cstr kSampleFile{ "Text/Unicode and emoji.txt" };

    TextDebugLayer::TextDebugLayer()
        : mName{ "Text Rendering Debug" } {
    }

    auto TextDebugLayer::OnCreate() -> void {
        try {
            mFonts[0] = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ "Resources/Fonts/Noto_Sans_JP/static/NotoSansJP-Regular.ttf" } ).GetResource();
            mFonts[1] = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ "Resources/Fonts/Inter/static/Inter-Regular.ttf" } ).GetResource();

            if ( !mFonts[0] || !mFonts[1] ) {
                MKT_THROW_RUNTIME_ERROR( "Text debug fonts could not be loaded." );
            }
            // Keep diagnostic entities out of the user's project and save files.
            mScene = eastl::make_unique<scene::World>( "Unicode and Emoji Debug" );

            auto* entity{ mScene->CreateActor( "Text" ) };
            mEntity = entity->Get();
            entity->AddComponent<scene::TextComponent>().SetIsWorldText( false );

            mCamera.SetViewportSize( 1280.0f, 720.0f );
            mCamera.LookAt( { 0, 0, 5 }, { 0, 0, 0 } );
            mRenderer = ISceneRenderer::Create()
                .SetName( "Text Debug" )
                .SetDevice( renderer::RenderSystem::Get()->GetGpuDevice() )
                .SetRenderResolution( renderer::rhi::RenderResolution::e720P )
                .Build();
            EditRendererSettings( *mRenderer, []( renderer::SceneRenderSettings &settings ) {
                settings.mAmbientOcclusion.mMethod = renderer::AmbientOcclusionMethod::eNone;
            } );
            mRenderer->Initialize();
            mCamera.SetLook( kDefaultViewLook );

            // Text only: no environment light.
            mScene->SetEnvironmentLightingSource( scene::EnvironmentLightingSource::eSceneLightsOnly );
            ReloadSample();
            mScene->Update( 0.0f );
        } catch ( const std::exception& error ) {
            mError = error.what();
        }
    }

    auto TextDebugLayer::ReloadSample() -> void {
        // An owned snapshot bypasses cached contents so Reload always reflects
        // the user's latest edit without changing the currently open project.
        const filesystem::File sample{ filesystem::Path{ GetEditorPaths().mPreviews / kSampleFile } };
        eastl::string contents{ sample.GetContentsString() };
        // Accept UTF-8 files saved with a BOM, without drawing it as a glyph.
        if ( contents.size() >= 3 && contents.compare( 0, 3, "\xEF\xBB\xBF" ) == 0 ) {
            contents.erase( 0, 3 );
        }

        if ( contents.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "The Unicode sample file is empty or missing." );
        }

        mSample = eastl::move( contents );

        if ( mSample.back() != '\n' ) {
            mSample += '\n';
        }

        mSampleLines = core::as<core::u32>( eastl::count( mSample.begin(), mSample.end(), '\n' ) );
        UpdateText();
    }

    auto TextDebugLayer::UpdateText() -> void {
        // Repeating the page loads glyph paging and the quads' capacity without adding actors.
        mContents.clear();

        for ( core::i32 repeat{}; repeat < mRepetitions; ++repeat ) {
            mContents += mSample;
        }

        auto& component{ mScene->GetRegistry().get<scene::TextComponent>( mEntity ) };
        component.SetFont( mFonts[mFontIndex] );
        component.SetContents( mContents );
        component.SetSize( mFontSize );
        component.SetLineSpacing( 1.25f );
        component.SetStyle( mStyle );
        component.GetScreenPlacement().mPosition = { 16.0f, 12.0f - mScroll };
    }

    auto TextDebugLayer::OnUpdate( core::f32 timeStep ) -> void {
        if ( !mVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( { 1100, 760 }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( imgui::widget::LocalizedLabel( "text_debug_layer_text_rendering_debug_f10", "Text Rendering Debug (F10)" ).c_str(), &mVisible ) ) {
            ImGui::End();
            return;
        }

        ImGui::TextDisabled( "%s", kSampleFile );

        if ( mRenderer && ImGui::Button( imgui::widget::LocalizedLabel( "text_debug_layer_reload_sample", "Reload sample" ).c_str() ) ) {
            try {
                ReloadSample();
                mError.clear();
            } catch ( const std::exception& error ) {
                mError = error.what();
            }
        }

        if ( !mError.empty() ) {
            ImGui::TextWrapped( "%s", mError.c_str() );
        }
        else if ( mRenderer ) {
            bool changed{ ImGui::Combo( imgui::widget::LocalizedLabel( "text_debug_layer_font", "Font" ).c_str(), &mFontIndex, "Noto Sans JP\0Inter\0" ) };
            changed |= ImGui::SliderFloat( imgui::widget::LocalizedLabel( "text_debug_layer_font_size", "Font size" ).c_str(), &mFontSize, 6.0f, 64.0f );
            changed |= ImGui::SliderInt( imgui::widget::LocalizedLabel( "text_debug_layer_passage_repetitions", "Passage repetitions" ).c_str(), &mRepetitions, 1, 60 );
            changed |= ImGui::SliderFloat( imgui::widget::LocalizedLabel( "text_debug_layer_opacity", "Opacity" ).c_str(), &mStyle.mColor.a, 0.0f, 1.0f );
            changed |= ImGui::SliderFloat( imgui::widget::LocalizedLabel( "text_debug_layer_outline_width", "Outline width" ).c_str(), &mStyle.mOutlineWidth, 0.0f, text::kMaxOutlineWidth, "%.3f em" );
            changed |= ImGui::ColorEdit4( imgui::widget::LocalizedLabel( "text_debug_layer_outline_colour", "Outline colour" ).c_str(), &mStyle.mOutlineColor.x );
            const core::f32 maximumScroll{ eastl::max( 0.0f, mFonts[mFontIndex]->GetLineHeight() * mFontSize * 1.25f * mSampleLines * mRepetitions - 660.0f ) };
            mScroll = eastl::min( mScroll, maximumScroll );
            changed |= ImGui::SliderFloat( imgui::widget::LocalizedLabel( "text_debug_layer_scroll", "Scroll" ).c_str(), &mScroll, 0.0f, maximumScroll, "%.0f px" );

            if ( changed ) {
                UpdateText();
            }

            ImGui::TextWrapped( MKT_LOC( "text_debug_layer_font_coverage_differs_inter_may_show_replacements_for_japanese_general" ).c_str() );

            try {
                mRenderer->PrepareView( { .mWorld = mScene.get(), .mCamera = &mCamera } );
                mRenderer->Render();
                const auto output{ mRenderer->GetFinalImage() };
                const auto available{ ImGui::GetContentRegionAvail() };
                const core::f32 width{ eastl::min( available.x, available.y * 16.0f / 9.0f ) };

                if ( output && width > 0 ) {
                    imgui::widget::Image( output, { width, width * 9.0f / 16.0f } );
                }
            } catch ( const std::exception& error ) {
                mError = error.what();
            }
        }

        ImGui::End();
    }

    auto TextDebugLayer::OnRender( float ) -> void {
    }

    auto TextDebugLayer::GetName() const -> eastl::string_view {
        return mName;
    }

    auto TextDebugLayer::OnEvent( platform::Event& event ) -> void {
        if ( event.IsType( platform::EventType::KEY_PRESSED_EVENT ) &&
             static_cast<const platform::KeyPressedEvent&>( event ).GetKeyCode() == platform::KeyCode::Key_F10 ) {
            mVisible = !mVisible;
            event.SetHandled( true );
        }
    }

    auto TextDebugLayer::OnDestroy() -> void {
        if ( mRenderer ) {
            renderer::RenderSystem::Get()->GetGpuDevice()->WaitIdle();
            mRenderer->Shutdown();
            mRenderer.reset();
        }

        mScene.reset();
        mFonts = {};
    }
}// namespace mikoto::editor
