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

#include <imgui.h>

#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Rhi/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Theme/PopupStyle.hh>

#include <Application/FileDropDialog.hh>
#include <Application/ProjectApiDialog.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // On every platform, as the project is the same on all of them.
    static constexpr eastl::array kProjectApis{
        renderer::rhi::GraphicsAPI::eVulkan,
        renderer::rhi::GraphicsAPI::eD3D12,
        renderer::rhi::GraphicsAPI::eD3D11,
        renderer::rhi::GraphicsAPI::eOpenGL,
    };

    auto DrawProjectApiList( const cstr id, eastl::optional<renderer::rhi::GraphicsAPI> &api ) -> bool {
        const auto &automatic{ MKT_LOC( "project_api_automatic" ) };

        if ( !imgui::widget::BeginDropdown( id, api ? renderer::rhi::GetGraphicsApiName( *api ) : automatic.c_str() ) ) {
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

    auto HasSimplerPicture( const eastl::optional<renderer::rhi::GraphicsAPI> &api ) -> bool {
        return api && ( *api == renderer::rhi::GraphicsAPI::eD3D11 || renderer::rhi::IsOpenGL( *api ) );
    }

    auto ProjectApiDialog::Ask( const filesystem::Path &project, const renderer::rhi::GraphicsAPI api, const bool isProjectOpen ) -> void {
        mProject = project;
        mApi = api;
        mIsOpen = true;
        mIsProjectOpen = isProjectOpen;
        mIsRemembered = false;
    }

    auto ProjectApiDialog::DrawContents() -> ProjectApiAnswer {
        const auto *wanted{ renderer::rhi::GetGraphicsApiName( mApi ) };
        const auto *running{ renderer::rhi::GetGraphicsApiName( renderer::RenderSystem::Get()->GetActiveGraphicsApi() ) };
        ImGui::TextWrapped( "%s", string::Format( fmt::runtime( MKT_LOC( "project_api_text" ).c_str() ), mProject.GetStem(), wanted, running ).c_str() );
        ImGui::Spacing();
        DrawRememberedAnswer( mIsRemembered, "project_api_remember_help" );
        ImGui::Spacing();

        // Each button is an answer, so nothing has to be confirmed.
        const ImVec2 size{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f, 0.0f };
        auto answer{ ProjectApiAnswer::eAsk };

        if ( imgui::widget::AccentButton( string::Format( fmt::runtime( MKT_LOC( "project_api_restart" ).c_str() ), wanted ).c_str(), size ) ) {
            answer = ProjectApiAnswer::eRestart;
        }

        ImGui::SameLine();
        const auto &keep{ mIsProjectOpen ? MKT_LOC( "project_api_stay" ) : MKT_LOC( "project_api_open" ) };

        if ( ImGui::Button( string::Format( fmt::runtime( keep.c_str() ), running ).c_str(), size ) ) {
            answer = ProjectApiAnswer::eOpen;
        }

        return answer;
    }

    auto ProjectApiDialog::Draw() -> ProjectApiAnswer {
        static constexpr f32 kWidth{ 30.0f }; // In font sizes.

        if ( !mIsOpen ) {
            return ProjectApiAnswer::eAsk;
        }

        const auto title{ string::Format( fmt::runtime( MKT_LOC( "project_api_title" ).c_str() ), renderer::rhi::GetGraphicsApiName( mApi ) ) + "###ProjectApi" };

        if ( !ImGui::IsPopupOpen( title.c_str() ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Always, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( { ImGui::GetFontSize() * kWidth, 0.0f } );
        const PopupStyle style{};

        // Its cross and Escape leave everything as it is.
        if ( !imgui::widget::BeginDialog( title.c_str(), &mIsOpen, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking ) ) {
            return ProjectApiAnswer::eAsk;
        }

        const auto answer{ DrawContents() };

        if ( answer != ProjectApiAnswer::eAsk || ImGui::IsKeyPressed( ImGuiKey_Escape ) ) {
            mIsOpen = false;
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
        return answer;
    }

    auto ProjectApiDialog::IsOpen() const -> bool {
        return mIsOpen;
    }

    auto ProjectApiDialog::IsProjectOpen() const -> bool {
        return mIsProjectOpen;
    }

    auto ProjectApiDialog::IsRemembered() const -> bool {
        return mIsRemembered;
    }

    auto ProjectApiDialog::GetProject() const -> const filesystem::Path & {
        return mProject;
    }

    auto ProjectApiDialog::GetGraphicsApi() const -> renderer::rhi::GraphicsAPI {
        return mApi;
    }
}// namespace mikoto::editor
