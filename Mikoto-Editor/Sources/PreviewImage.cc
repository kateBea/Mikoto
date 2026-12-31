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

#include <exception>

#include <Application/PreviewImage.hh>
#include <EASTL/algorithm.h>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureUploader.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <Logging/Logger.hh>

namespace mikoto::editor {

    auto LoadPreviewTexture( renderer::rhi::IGpuDevice *device, const filesystem::Path &path, core::cstr name ) -> renderer::rhi::TextureHandle {
        if ( !device || path.IsEmpty() || !path.IsFile() ) {
            return {};
        }

        try {
            const auto image{ asset::ProcessImage2D( filesystem::FileHandle::New( path ) ) };

            if ( !image || image->mFormat != asset::ImageFormat::eRGBA8_UINT ) {
                MKT_CORE_LOGGER_WARN( "The preview '{}' is not an RGBA image.", path.GetC_Str() );
                return {};
            }

            // The same raw upload as the editor's title bar logo ( EditorLayer::InitTitleBar ).
            return asset::CreateImageTexture( *device, *image, name );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "Cannot load the preview '{}': {}", path.GetC_Str(), error.what() );
            return {};
        }
    }

    auto DrawPreviewImage( ImDrawList *drawList, ImVec2 min, ImVec2 max, const renderer::rhi::TextureHandle &texture, core::f32 rounding,
        const ImDrawFlags corners ) -> void {
        const ImTextureID image{ texture ? imgui::ImGuiService::Get()->GetTextureID( texture ) : ImTextureID{} };

        if ( image && max.x > min.x && max.y > min.y ) {
            // Crop only the excess along the image's longer axis, keeping its centre.
            const core::f32 imageAspect{ core::as<core::f32>( texture->GetWidth() ) / core::as<core::f32>( texture->GetHeight() ) };
            const core::f32 previewAspect{ ( max.x - min.x ) / ( max.y - min.y ) };
            const core::f32 cropX{ eastl::min( 1.0f, previewAspect / imageAspect ) };
            const core::f32 cropY{ eastl::min( 1.0f, imageAspect / previewAspect ) };
            const ImVec2 uvMin{ ( 1.0f - cropX ) * 0.5f, ( 1.0f - cropY ) * 0.5f };
            const ImVec2 uvMax{ 1.0f - uvMin.x, 1.0f - uvMin.y };

            drawList->AddImageRounded( image, min, max, uvMin, uvMax, ImGui::GetColorU32( IM_COL32_WHITE ), rounding, corners );
            return;
        }

        const ImVec2 iconSize{ ImGui::CalcTextSize( ICON_MD_LANDSCAPE ) };
        const ImVec2 iconPosition{ ( min.x + max.x - iconSize.x ) * 0.5f, ( min.y + max.y - iconSize.y ) * 0.5f };

        drawList->AddRectFilled( min, max, ImGui::GetColorU32( ImGuiCol_FrameBg ), rounding, corners );
        drawList->AddText( iconPosition, ImGui::GetColorU32( ImGuiCol_TextDisabled ), ICON_MD_LANDSCAPE );
    }

    auto DrawPreviewShade( ImDrawList *drawList, ImVec2 min, ImVec2 max, const ImU32 color, core::f32 rounding ) -> void {
        const auto first{ drawList->VtxBuffer.Size };
        drawList->AddRectFilled( min, max, color, rounding, ImDrawFlags_RoundCornersBottom );

        // ImGui's own gradient rectangle has square corners, so the rounded one gets faded instead.
        for ( auto index{ first }; index < drawList->VtxBuffer.Size; ++index ) {
            auto &vertex{ drawList->VtxBuffer[index] };
            const auto fade{ eastl::clamp( ( vertex.pos.y - min.y ) / ( max.y - min.y ), 0.0f, 1.0f ) };
            const auto alpha{ core::as<ImU32>( core::as<core::f32>( vertex.col >> IM_COL32_A_SHIFT ) * fade ) };
            vertex.col = ( vertex.col & ~IM_COL32_A_MASK ) | ( alpha << IM_COL32_A_SHIFT );
        }
    }
}// namespace mikoto::editor
