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
#include <Application/RendererTools.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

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
