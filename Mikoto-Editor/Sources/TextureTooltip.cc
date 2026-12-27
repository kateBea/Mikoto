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
#include <EASTL/string.h>

#include <imgui.h>

#include <Application/TextureTooltip.hh>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <ImGui/ImGuiWidget.hh>

#include <Renderer/Rhi/Utility.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    auto DrawTextureProperties( const renderer::rhi::ITexture &texture ) -> void {
        // Auto-sized tooltip windows need content-sized columns, rather than
        // stretch columns whose width depends on the window being measured.
        if ( !ImGui::BeginTable( "TextureProperties", 2, ImGuiTableFlags_SizingFixedFit ) ) {
            return;
        }

        const auto row{ []( const char *label, const eastl::string &value ) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled( "%s", label );
            ImGui::TableNextColumn();
            ImGui::TextUnformatted( value.c_str() );
        } };
        const auto samples{ 1u << core::as<core::u32>( texture.GetSampleCount() ) };
        row( MKT_LOC( "inspector_dimensions" ).c_str(), string::Format( "{} x {}", texture.GetWidth(), texture.GetHeight() ) );
        row( MKT_LOC( "inspector_format" ).c_str(), renderer::rhi::GetFormatInfo( texture.GetFormat() ).mName );
        row( MKT_LOC( "inspector_mip_levels" ).c_str(), string::Format( "{}", texture.GetMipLevelCount() ) );
        // Storage counts compressed blocks, all mips and cube faces. Driver
        // allocation alignment is backend-dependent, so label this an estimate.
        row( MKT_LOC( "inspector_gpu_data_estimated" ).c_str(), string::Format( "{:.2f} MiB", texture.GetStorageSizeBytes() * core::as<core::f64>( samples ) / ( 1024.0 * 1024.0 ) ) );
        row( "MSAA", samples == 1 ? eastl::string{ MKT_LOC( "inspector_off" ).c_str() } : string::Format( "{}x", samples ) );
        ImGui::EndTable();
    }

    auto ShowTextureHoverTooltip( const renderer::rhi::TextureHandle &texture ) -> void {
        MKT_BEGIN_PROFILER();
        // A tooltip can own an auto-sized platform viewport. Measure its parent
        // before BeginTooltip so the preview cannot resize its own size limit.
        const ImVec2 available{ ImGui::GetWindowViewport()->WorkSize };

        if ( !imgui::widget::BeginItemTooltip() ) {
            return;
        }

        if ( texture ) {
            // Fit the longest edge while preserving rectangular texture proportions.
            const core::f32 edge{ eastl::min( ImGui::GetFontSize() * 16.0f,
                eastl::min( available.x * 0.5f, available.y * 0.4f ) ) };
            const core::f32 longest{ core::as<core::f32>( eastl::max( texture->GetWidth(), texture->GetHeight() ) ) };

            if ( longest > 0.0f ) {
                imgui::widget::Image( texture,
                    { edge * texture->GetWidth() / longest, edge * texture->GetHeight() / longest } );
            }

            ImGui::Separator();
            DrawTextureProperties( *texture );
        }
        else {
            ImGui::TextUnformatted( MKT_LOC( "inspector_click_me_to_load_a_texture" ).c_str() );
        }

        imgui::widget::EndItemTooltip();
    }

}// namespace mikoto::editor
