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

#include <EASTL/sort.h>
#include <EASTL/vector.h>
#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>
#include <Core/LocalizationService.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/ImGuiService.hh>
#include <ImGui/IconsMaterialDesign.h>

#include <Panels/AssetsBrowser.hh>

#include <Application/EditorState.hh>

namespace mikoto::editor {

    using namespace core;
    using namespace asset;
    using namespace filesystem;
    using namespace renderer;
    using namespace renderer::rhi;

    // Prefab cards: a rounded panel with a subtle drop shadow cast straight down, as if lit from
    // above. The shadow is copies of the card's shape, each one a little lower and fainter, so it
    // only shows under the bottom edge ( a cheap one-sided blur ). Hovered cards lift a little more.
    static constexpr f32 kCardRounding{ 4.0f };
    static constexpr f32 kCardPadding{ 6.0f };          // Inside the card, around its contents.
    static constexpr f32 kCardMargin{ 2.0f };           // Around the card; with the cell padding, half the gap between cards.
    static constexpr f32 kCardLineSpacing{ 1.0f };      // Between the name and detail lines.
    static constexpr f32 kMinThumbnailSize{ 48.0f };
    static constexpr f32 kMaxThumbnailSize{ 256.0f };
    static constexpr i32 kMaxPrefabColumns{ 64 };
    static constexpr f32 kColumnFitTolerance{ 1e-3f };  // Keeps a size computed for n columns at n after rounding.

    // Width a card adds around its thumbnail in its column: frame and cell padding on both sides,
    // plus the card's own padding and margin.
    static auto GetCardChrome() -> f32 {
        const auto &style{ ImGui::GetStyle() };
        return 2.0f * ( style.FramePadding.x + style.CellPadding.x + kCardPadding + kCardMargin );
    }

    // How many columns of at least this thumbnail size fit, and the thumbnail size that fills a
    // row of n columns exactly. The grid uses both, so the slider's steps match the grid.
    static auto GetPrefabColumns( f32 gridWidth, f32 thumbnailSize ) -> i32 {
        return eastl::clamp( as<i32>( gridWidth / ( thumbnailSize + GetCardChrome() ) + kColumnFitTolerance ), 1, kMaxPrefabColumns );
    }

    static auto GetPrefabThumbnailSize( f32 gridWidth, i32 columns ) -> f32 {
        return eastl::max( 1.0f, gridWidth / as<f32>( columns ) - GetCardChrome() );
    }
    static constexpr u32 kCardShadowLayers{ 4 };
    static constexpr f32 kCardShadowStep{ 1.0f };       // Pixels each layer drops below the previous one.
    static constexpr f32 kCardShadowAlpha{ .05f };      // Opacity of the nearest layer.
    static constexpr f32 kCardShadowOffset{ 1.0f };     // Pixels the first layer drops below the card.
    static constexpr f32 kCardHoverLift{ 1.6f };        // Shadow offset and opacity scale on hover.
    static constexpr f32 kCardFillLighten{ .045f };     // Text colour mixed into the window background.
    static constexpr f32 kCardBorderAlpha{ .07f };
    static constexpr f32 kCardSelectedBorder{ 1.5f };

    static auto DrawPrefabCard( ImDrawList &drawList, ImVec2 min, ImVec2 max, bool hovered, bool selected ) -> void {
        const auto &style{ ImGui::GetStyle() };
        const auto text{ style.Colors[ImGuiCol_Text] };
        const auto window{ style.Colors[ImGuiCol_WindowBg] };
        const f32 lift{ hovered ? kCardHoverLift : 1.0f };

        // Layer i drops ( offset + i * step ) * lift and fades linearly to zero, so the shadow is
        // darkest right under the edge. Layers never grow sideways: the sides and top stay clean.
        for ( u32 layer{}; layer < kCardShadowLayers; ++layer ) {
            const f32 drop{ ( kCardShadowOffset + kCardShadowStep * as<f32>( layer ) ) * lift };
            const f32 fade{ 1.0f - as<f32>( layer ) / as<f32>( kCardShadowLayers ) };
            drawList.AddRectFilled( ImVec2{ min.x, min.y + drop }, ImVec2{ max.x, max.y + drop },
                ImGui::GetColorU32( ImVec4{ 0.0f, 0.0f, 0.0f, kCardShadowAlpha * fade * lift } ), kCardRounding );
        }

        const ImVec4 fill{ window.x + ( text.x - window.x ) * kCardFillLighten, window.y + ( text.y - window.y ) * kCardFillLighten,
            window.z + ( text.z - window.z ) * kCardFillLighten, 1.0f };
        drawList.AddRectFilled( min, max, ImGui::GetColorU32( fill ), kCardRounding );

        const auto border{ selected ? ImGui::GetColorU32( ImGuiCol_CheckMark ) : ImGui::GetColorU32( ImVec4{ text.x, text.y, text.z, kCardBorderAlpha } ) };
        drawList.AddRect( min, max, border, kCardRounding, 0, selected ? kCardSelectedBorder : 1.0f );
    }


    // One line of card text cut to the card's width: the longest prefix ( whole UTF-8 code
    // points ) that fits with "..." after it. Cards stay one size and text never leaves them;
    // the item tooltip shows the full name and path.
    static auto FittedText( eastl::string_view text, f32 width, bool disabled ) -> void {
        static constexpr eastl::string_view kEllipsis{ "..." };
        static constexpr u8 kContinuationMask{ 0xC0 };
        static constexpr u8 kContinuationByte{ 0x80 };

        const auto widthOf{ []( eastl::string_view part ) {
            return ImGui::CalcTextSize( part.data(), part.data() + part.size() ).x;
        } };

        eastl::string fitted{ text };

        if ( widthOf( text ) > width ) {
            const f32 room{ width - widthOf( kEllipsis ) };
            usize end{ text.size() };

            while ( end > 0 && widthOf( text.substr( 0, end ) ) > room ) {
                --end;

                while ( end > 0 && ( as<u8>( text[end] ) & kContinuationMask ) == kContinuationByte ) {
                    --end;
                }
            }

            fitted = eastl::string{ text.substr( 0, end ) };
            fitted.append( kEllipsis.data(), kEllipsis.size() );
        }

        if ( disabled ) {
            ImGui::TextDisabled( "%s", fitted.c_str() );
        }
        else {
            ImGui::TextUnformatted( fitted.c_str() );
        }
    }


    static auto GetPrefabModelName( const EditorState::Prefab &prefab ) -> eastl::string {
        if ( const auto model{ prefab.mRequest.GetIfReady() }; model && !model->GetName().empty() ) {
            return eastl::string{ model->GetName() };
        }
        const auto &path{ prefab.mReference.GetPath() };
        // scene.gltf is a common export filename; its folder identifies the model
        // while it is loading, without forcing a load just to label a browser entry.
        const auto stem{ path.GetStem() };
        return eastl::string{ stem == "scene" ? path.GetDirectory().GetFilename() : stem };
    }

    MaterialsBrowserPanel::MaterialsBrowserPanel( const MaterialsBrowserPanelCreateInfo& info )
        : Panel{ "Materials Browser", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_PALETTE, mPanelName );
        mPanelIsVisible = false;
    }

    auto MaterialsBrowserPanel::OnRender( core::f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            // Placeholder until the material browser's data source and interactions are defined.
            ImGui::TextDisabled( MKT_LOC( "materials_browser_materials_browser" ).c_str() );
            ImGui::TextWrapped( MKT_LOC( "materials_browser_material_tracking_is_not_implemented_yet" ).c_str() );
        }

        ImGui::End();
    }

    PrefabsBrowserPanel::PrefabsBrowserPanel( const PrefabsBrowserPanelCreateInfo& info )
        : Panel{ "Prefabs Browser", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_VIEW_IN_AR, mPanelName );
        mPanelIsVisible = false;
    }

    auto PrefabsBrowserPanel::OnRender( core::f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( ImVec2{ 540.0f, 400.0f }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered();
        mPanelIsFocused = ImGui::IsWindowFocused();

        if ( !mEditorState ) {
            ImGui::TextDisabled( MKT_LOC( "prefabs_browser_no_editor_state_available" ).c_str() );
            ImGui::End();
            return;
        }

        // Allocate the cache only when opened. Queue previews asynchronously
        // through the same renderer used by the other preview consumers.
        if ( !mThumbnailCache && mEditorState->mThumbnailRenderer ) {
            mThumbnailCache = eastl::make_unique<ThumbnailCache>(
                mEditorState->mThumbnailRenderer, renderer::RenderSystem::Get()->GetGpuDevice() );
        }

        if ( mThumbnailCache ) {
            mThumbnailCache->UploadReady();
        }

        // Labelled rows share one label column, so the thumbnail-size and path frames start at the
        // same x whatever the language. The filter sits under them at full width.
        const auto &sizeLabel{ MKT_LOC( "prefabs_browser_thumbnail_size" ) };
        const auto &pathLabel{ MKT_LOC( "prefabs_browser_path" ) };
        // SameLine's offset counts from the window's edge, so the column starts after the line's
        // own start ( the window padding ), then the widest label, then the usual item gap.
        const f32 labelColumn{ ImGui::GetCursorPosX()
            + eastl::max( ImGui::CalcTextSize( sizeLabel.c_str() ).x, ImGui::CalcTextSize( pathLabel.c_str() ).x )
            + ImGui::GetStyle().ItemSpacing.x };

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( sizeLabel.c_str() );
        ImGui::SameLine( labelColumn );
        ImGui::SetNextItemWidth( -1.0f );

        // The slider moves through the sizes the grid can show: one step per column count whose
        // filled thumbnail lands between the minimum and maximum, from many small cards to few
        // large ones. In-between sizes would round to the same columns and change nothing.
        const f32 gridWidth{ mPrefabGridWidth > 0.0f ? mPrefabGridWidth : ImGui::GetContentRegionAvail().x };
        eastl::vector<i32> steps{};

        for ( i32 columns{ kMaxPrefabColumns }; columns >= 1; --columns ) {
            const f32 size{ GetPrefabThumbnailSize( gridWidth, columns ) };

            if ( size >= kMinThumbnailSize && size <= kMaxThumbnailSize ) {
                steps.push_back( columns );
            }
        }

        if ( steps.empty() ) {
            steps.push_back( GetPrefabColumns( gridWidth, eastl::clamp( mThumbnailSize, kMinThumbnailSize, kMaxThumbnailSize ) ) );
        }

        // The current step is the one closest to the columns the grid shows now.
        const i32 currentColumns{ GetPrefabColumns( gridWidth, mThumbnailSize ) };
        const auto distance{ [currentColumns]( i32 columns ) {
            return columns > currentColumns ? columns - currentColumns : currentColumns - columns;
        } };
        i32 step{};

        for ( i32 index{}; index < as<i32>( steps.size() ); ++index ) {
            if ( distance( steps[index] ) < distance( steps[step] ) ) {
                step = index;
            }
        }

        const auto sizeText{ string::Format( "{:.0f} px", GetPrefabThumbnailSize( gridWidth, steps[step] ) ) };

        if ( ImGui::SliderInt( "##ThumbnailSize", &step, 0, as<i32>( steps.size() ) - 1, sizeText.c_str(), ImGuiSliderFlags_AlwaysClamp ) ) {
            mThumbnailSize = GetPrefabThumbnailSize( gridWidth, steps[step] );
        }

        // Resolve selection against the live collection rather than retaining
        // an iterator across editor-state changes.
        const auto& prefabs{ mEditorState->mPrefabs };
        const auto selected{ prefabs.find( static_cast<PrefabModelType>( mSelectedPrefab ) ) };
        const filesystem::Path path{ selected != prefabs.end() ? selected->second.mReference.GetPath() : filesystem::Path{} };
        eastl::string pathText{ path.IsEmpty() ? "Resources/Prefabs" : path.GetC_Str() };

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( pathLabel.c_str() );
        ImGui::SameLine( labelColumn );
        ImGui::SetNextItemWidth( -1.0f );
        ImGui::InputText( "##PrefabPath", pathText.data(), pathText.size() + 1, ImGuiInputTextFlags_ReadOnly );
        mikoto::imgui::widget::ItemTooltip( "%s", pathText.c_str() );

        ImGui::SetNextItemWidth( -1.0f );
        const auto filterHint{ string::Format( "{}{}", ICON_MD_SEARCH, MKT_LOC( "prefabs_browser_filter_prefabs" ).c_str() ) };

        if ( ImGui::InputTextWithHint( "##Filter", filterHint.c_str(), mFilter.InputBuf, IM_ARRAYSIZE( mFilter.InputBuf ) ) ) {
            mFilter.Build();
        }

        ImGui::Separator();

        eastl::vector<PrefabModelType> filtered{};
        filtered.reserve( prefabs.size() );

        for ( const auto& prefabEntry: prefabs ) {
            const auto& type{ prefabEntry.first };

            const auto searchText{ string::Format( "{} {}", GetPrefabModelName( prefabEntry.second ), prefabEntry.second.mReference.GetPath().GetPath() ) };
            if ( mFilter.PassFilter( searchText.c_str() ) ) {
                filtered.push_back( type );
            }
        }

        eastl::sort( filtered.begin(), filtered.end(), [&prefabs]( PrefabModelType lhs, PrefabModelType rhs ) {
            return GetPrefabModelName( prefabs.at( lhs ) ) < GetPrefabModelName( prefabs.at( rhs ) );
        } );

        if ( ImGui::BeginChild( "PrefabGrid", ImVec2{ 0.0f, 0.0f } ) ) {
            if ( filtered.empty() ) {
                ImGui::TextDisabled( mFilter.IsActive() ? MKT_LOC( "prefabs_browser_no_matching_prefabs" ).c_str() : MKT_LOC( "prefabs_browser_no_prefabs_loaded" ).c_str() );
            }
            else {
                const auto& style{ ImGui::GetStyle() };
                const core::f32 availableWidth{ ImGui::GetContentRegionAvail().x };
                mPrefabGridWidth = availableWidth;
                // The slider picks how many columns fit; the cards then grow to fill their column,
                // so the grid stays packed instead of leaving the leftover width between cards.
                const core::i32 columns{ GetPrefabColumns( availableWidth, mThumbnailSize ) };
                const core::f32 size{ GetPrefabThumbnailSize( availableWidth, columns ) };

                // Gap between cards. Across: the column pitch minus the card's width, which leaves
                // 2 ( margin + cell padding x ). Down: the margins above and below the card plus the
                // cell padding y of both rows. The vertical margin is chosen so the two gaps match.
                const core::f32 rowMargin{ kCardMargin + style.CellPadding.x - style.CellPadding.y };

                if ( ImGui::BeginTable( "Prefabs", columns, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings ) ) {
                    for ( const auto type: filtered ) {
                        ImGui::TableNextColumn();
                        ImGui::PushID( static_cast<core::i32>( type ) );

                        const auto& prefab{ prefabs.at( type ) };
                        const auto& modelPath{ prefab.mReference.GetPath() };
                        const auto modelName{ GetPrefabModelName( prefab ) };
                        const auto model{ prefab.mRequest.GetIfReady() };
                        renderer::rhi::TextureHandle thumbnail{};

                        // The card's height from its contents: the thumbnail, then the name and two or
                        // three detail lines ( see below ), each one line cut to the card's width. Drawn
                        // first so it sits behind them. The lines are packed with kCardLineSpacing.
                        const core::f32 contentWidth{ size + 2.0f * style.FramePadding.x };
                        const core::f32 lineStep{ ImGui::GetTextLineHeight() + kCardLineSpacing };
                        const core::u32 textLines{ model ? 4u : 3u };
                        const core::f32 contentHeight{ size + 2.0f * style.FramePadding.y + style.ItemSpacing.y + lineStep * as<core::f32>( textLines ) };

                        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + rowMargin );
                        ImGui::Indent( kCardMargin + kCardPadding );

                        const ImVec2 cardMin{ ImGui::GetCursorScreenPos().x - kCardPadding, ImGui::GetCursorScreenPos().y };
                        const ImVec2 cardMax{ cardMin.x + contentWidth + 2.0f * kCardPadding, cardMin.y + contentHeight + 2.0f * kCardPadding };
                        auto &drawList{ *ImGui::GetWindowDrawList() };

                        // The shadow spreads past the table cell, which would clip it.
                        drawList.PushClipRect( ImGui::GetWindowPos(), ImVec2{ ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                            ImGui::GetWindowPos().y + ImGui::GetWindowSize().y }, true );
                        DrawPrefabCard( drawList, cardMin, cardMax, ImGui::IsMouseHoveringRect( cardMin, cardMax ),
                            mSelectedPrefab == static_cast<core::i32>( type ) );
                        drawList.PopClipRect();

                        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + kCardPadding );

                        if ( mThumbnailCache && prefab.mRequest.GetState() == asset::AssetState::eReady && !modelPath.IsEmpty() ) {
                            if ( !mThumbnailCache->Contains( modelPath ) ) {
                                mThumbnailCache->CreateThumbnailAsync( modelPath );
                            }

                            thumbnail = mThumbnailCache->GetThumbnail( modelPath ).mThumbnail;
                        }

                        // Register the texture every frame; cached ImGui IDs may
                        // be retired while this panel is hidden.
                        const ImTextureID image{ thumbnail ? imgui::ImGuiService::Get()->GetTextureID( thumbnail ) : ImTextureID{} };
                        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
                        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
                        const auto tint{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
                        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImVec4{ tint.x, tint.y, tint.z, 0.035f } );
                        ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImVec4{ tint.x, tint.y, tint.z, 0.06f } );

                        if ( image != ImTextureID{} ) {
                            imgui::widget::FadingImageButton( "##Prefab", image, ImVec2{ size, size } );
                        }
                        else {
                            ImGui::Button( ICON_MD_VIEW_IN_AR, ImVec2{ size + 2.0f * style.FramePadding.x, size + 2.0f * style.FramePadding.y } );
                        }

                        ImGui::PopStyleColor( 3 );
                        ImGui::PopStyleVar();

                        if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                            mSelectedPrefab = static_cast<core::i32>( type );
                        }

                        mikoto::imgui::widget::ItemTooltip( MKT_LOC( "prefabs_browser_drag_into_the_scene_panel_to_add_an_instance" ).c_str(), modelName.c_str(), modelPath.GetC_Str() );

                        if ( ImGui::IsItemHovered() ) {
                            if ( prefab.mRequest.GetState() == asset::AssetState::eFailed ) {
                                ImGui::SetTooltip( "%s", prefab.mRequest.GetError().c_str() );
                            }
                            else if ( prefab.mRequest.GetState() != asset::AssetState::eReady ) {
                                ImGui::SetTooltip( "%s: loading...", modelName.c_str() );
                            }
                        }

                        if ( !modelPath.IsEmpty() && ImGui::BeginDragDropSource() ) {
                            const auto text{ modelPath.GetPath() };
                            ImGui::SetDragDropPayload( "CONTENT_BROWSER_TEXT_MODEL", text.data(), text.size() + 1 );

                            if ( image != ImTextureID{} ) {
                                ImGui::Image( image, ImVec2{ 48.0f, 48.0f } );
                            }

                            ImGui::TextUnformatted( modelName.c_str() );
                            ImGui::EndDragDropSource();
                        }

                        if ( ImGui::BeginPopupContextItem( "PrefabActions" ) ) {
                            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "prefabs_browser_copy_path", "Copy path" ).c_str(), nullptr, false, !modelPath.IsEmpty() ) ) {
                                ImGui::SetClipboardText( modelPath.GetC_Str() );
                            }

                            ImGui::EndPopup();
                        }

                        const core::f32 labelWidth{ size + 2.0f * style.FramePadding.x };
                        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{} );
                        ImGui::PushStyleVar( ImGuiStyleVar_ButtonTextAlign, ImVec2{ 0.5f, 0.5f } );
                        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{ style.ItemSpacing.x, kCardLineSpacing } );
                        FittedText( modelName, labelWidth, false );

                        if ( model ) {
                            FittedText( string::Format( "{} nodes / {} rigs", model->GetMeshNodeCount(), model->GetRigs().size() ), labelWidth, true );

                            core::usize clips{};

                            for ( core::u32 rig{}; rig < model->GetRigs().size(); ++rig ) {
                                clips += model->GetAnimations( rig ).size();
                            }

                            FittedText( string::Format( "{} clips", clips ), labelWidth, true );
                        }
                        else {
                            FittedText( prefab.mRequest.GetState() == asset::AssetState::eFailed ? "Load failed" : "Loading...", labelWidth, true );
                        }

                        FittedText( modelPath.GetFilename(), labelWidth, true );
                        ImGui::PopStyleVar( 3 );

                        ImGui::Unindent( kCardMargin + kCardPadding );
                        ImGui::Dummy( ImVec2{ 0.0f, kCardPadding + rowMargin } );
                        ImGui::PopID();
                    }

                    ImGui::EndTable();
                }
            }
        }

        ImGui::EndChild();
        ImGui::End();
    }

}// namespace mikoto::editor
