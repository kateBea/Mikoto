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

#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Application/AddButton.hh>
#include <Application/CanvasTools.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/CanvasElementsPanel.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using imgui::ThemeColor;
    using renderer::Canvas;
    using renderer::CanvasElementId;

    static constexpr ImVec2 kFirstSize{ 320.0f, 480.0f };
    static constexpr cstr kPayload{ "MIKOTO_CANVAS_ELEMENT" };
    static constexpr usize kMostNameBytes{ 256 };
    static constexpr float2 kNewPlace{ 40.0f, 40.0f };
    static constexpr float2 kNewChildPlace{ 12.0f, 12.0f };

    // In font sizes.
    static constexpr f32 kIndent{ 1.1f };
    static constexpr f32 kArrow{ 1.3f };
    static constexpr f32 kIcon{ 1.5f };

    // The part of a row, from its top and its bottom, that puts something beside it instead of into it.
    static constexpr f32 kEdgeShare{ 0.25f };
    static constexpr f32 kDropLine{ 2.0f };
    static constexpr f32 kHiddenOpacity{ 0.45f };

    CanvasElementsPanel::CanvasElementsPanel( const CanvasElementsPanelCreateInfo &info )
        : Panel{ "Canvas Elements", "Canvas Elements", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_LAYERS, mPanelName );
    }

    auto CanvasElementsPanel::OnRender( f32 ) -> void {
        mPanelIsFocused = false;

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
            DrawContents();
        }

        ImGui::End();
    }

    auto CanvasElementsPanel::DrawContents() -> void {
        auto *actor{ mState->GetCurrentCanvas() };

        if ( !actor ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "canvas_editor_none" ).c_str() );
            return;
        }

        if ( const auto id{ actor->GetComponent<scene::TagComponent>().GetGuid() }; id != mEditedCanvas ) {
            mEditedCanvas = id;
            mRenamed = renderer::kInvalidCanvasElement;
            mClosed.clear();
            mUndoGesture.Reset();
        }

        const auto capture{ [this]() -> eastl::optional<ActorSnapshot> {
            return mState->mActiveScene ? eastl::optional<ActorSnapshot>{ CaptureActors( *mState->mActiveScene, { &mEditedCanvas, 1 } ) } : eastl::nullopt;
        } };
        mUndoGesture.Begin( mState->mUndo, capture );

        auto &canvas{ actor->GetComponent<scene::CanvasComponent>().GetCanvas() };

        DrawAddButton( imgui::widget::LocalizedLabel( "canvas_elements_add", "Add element" ).c_str(), [this, &canvas] {
            if ( const auto added{ DrawAddCanvasElementMenu( canvas, renderer::kInvalidCanvasElement, kNewPlace ) } ) {
                SelectCanvasElement( *mState, added );
            }
        } );

        UpdateKeys();

        if ( ImGui::BeginChild( "Elements" ) ) {
            DrawElements( canvas );
        }

        ImGui::EndChild();
        CarryOut( canvas );

        mUndoGesture.End( mState->mUndo, capture, [this]( ActorSnapshot before, ActorSnapshot after ) {
            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_canvas" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }

    auto CanvasElementsPanel::DrawElements( Canvas &canvas ) -> void {
        // An element picked elsewhere may be inside a closed one.
        if ( mShownElement != mState->mCanvasElement ) {
            for ( const auto *element{ canvas.FindElement( mState->mCanvasElement ) }; element; element = canvas.FindElement( element->mParentId ) ) {
                mClosed.erase( element->mParentId );
            }
        }

        mRows.clear();
        const auto commands{ canvas.GetCommands() };
        auto closedDepth{ ~0u };

        for ( const auto &element: canvas.GetResolvedElements() ) {
            if ( element.mDepth > 0 && !mRows.empty() && element.mDepth > mRows.back().mDepth ) {
                mRows.back().mHasChildren = true;
            }

            if ( element.mDepth > closedDepth ) {
                continue;
            }

            const auto id{ commands[element.mCommandIndex].mId };
            closedDepth = mClosed.contains( id ) ? element.mDepth : ~0u;
            mRows.push_back( { .mId = id, .mDepth = element.mDepth } );
        }

        if ( mRows.empty() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "canvas_elements_empty" ).c_str() );
        }

        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };

        for ( const auto &row: mRows ) {
            ImGui::PushID( static_cast<int>( row.mId ) );
            DrawRow( canvas, row );
            ImGui::PopID();
        }

        // What is left below the rows: a click picks nothing, a drop goes to the end of the canvas.
        const auto rest{ ImGui::GetContentRegionAvail() };

        if ( rest.x > 0.0f && rest.y > 0.0f ) {
            if ( ImGui::InvisibleButton( "##Rest", rest ) ) {
                mState->mCanvasElement = renderer::kInvalidCanvasElement;
            }

            if ( ImGui::BeginDragDropTarget() ) {
                if ( const auto *payload{ ImGui::AcceptDragDropPayload( kPayload ) } ) {
                    mRequest = { .mType = Request::Type::eMove, .mId = *static_cast<const CanvasElementId *>( payload->Data ) };
                }

                ImGui::EndDragDropTarget();
            }
        }

        mShownElement = mState->mCanvasElement;
    }

    auto CanvasElementsPanel::DrawRow( Canvas &canvas, const Row &row ) -> void {
        auto &element{ *canvas.FindElement( row.mId ) };
        const auto unit{ ImGui::GetFontSize() };
        const auto height{ ImGui::GetFrameHeight() };
        const auto origin{ ImGui::GetCursorScreenPos() };
        const auto width{ ImGui::GetContentRegionAvail().x };
        const bool isSelected{ row.mId == mState->mCanvasElement };

        if ( ImGui::Selectable( "##Row", isSelected, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, { 0.0f, height } ) ) {
            SelectCanvasElement( *mState, row.mId );

            if ( ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
                StartRename( row.mId );
            }
        }

        if ( isSelected && mShownElement != row.mId ) {
            ImGui::SetScrollHereY();
        }

        if ( ImGui::BeginDragDropSource() ) {
            ImGui::SetDragDropPayload( kPayload, &row.mId, sizeof( row.mId ) );
            ImGui::TextUnformatted( GetCanvasElementName( element ).c_str() );
            ImGui::EndDragDropSource();
        }

        AcceptElement( canvas, row );
        DrawRowMenu( canvas, row );

        // Over the row: the arrow, the kind, the name, and the eye at the right.
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto next{ ImGui::GetCursorScreenPos() };
        auto place{ origin.x + static_cast<f32>( row.mDepth ) * kIndent * unit };
        const auto color{ ImGui::GetColorU32( ImGuiCol_Text, element.mVisible ? 1.0f : kHiddenOpacity ) };

        if ( row.mHasChildren ) {
            const bool isClosed{ mClosed.contains( row.mId ) };
            ImGui::SetCursorScreenPos( { place, origin.y } );

            if ( ImGui::InvisibleButton( "##Arrow", { kArrow * unit, height } ) ) {
                if ( isClosed ) {
                    mClosed.erase( row.mId );
                }
                else {
                    mClosed.insert( row.mId );
                }
            }

            imgui::widget::DrawCenteredIcon( isClosed ? ICON_MD_CHEVRON_RIGHT : ICON_MD_EXPAND_MORE, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        }

        place += kArrow * unit;
        const auto textTop{ origin.y + ( height - unit ) * 0.5f };
        draw->AddText( { place, textTop }, color, GetCanvasElementLook( element.mType ).mIcon );
        place += kIcon * unit;

        if ( mRenamed == row.mId ) {
            ImGui::SetCursorScreenPos( { place, origin.y } );
            ImGui::SetNextItemWidth( origin.x + width - height - place );
            DrawNameField( element );
        }
        else {
            draw->PushClipRect( { place, origin.y }, { origin.x + width - height, origin.y + height }, true );
            draw->AddText( { place, textTop }, color, GetCanvasElementName( element ).c_str() );
            draw->PopClipRect();
        }

        ImGui::SetCursorScreenPos( { origin.x + width - height, origin.y } );

        if ( ImGui::InvisibleButton( "##Visible", { height, height } ) ) {
            element.mVisible = !element.mVisible;
        }

        if ( !element.mVisible || ImGui::IsItemHovered() || ImGui::IsMouseHoveringRect( origin, { origin.x + width, origin.y + height } ) ) {
            imgui::widget::DrawCenteredIcon( element.mVisible ? ICON_MD_VISIBILITY : ICON_MD_VISIBILITY_OFF, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() );
        }

        ImGui::SetCursorScreenPos( next );
        ImGui::Dummy( {} );
    }

    // In the middle of a row it goes into that element, at the edges beside it.
    auto CanvasElementsPanel::AcceptElement( const Canvas &canvas, const Row &row ) -> void {
        if ( !ImGui::BeginDragDropTarget() ) {
            return;
        }

        const auto low{ ImGui::GetItemRectMin() };
        const auto high{ ImGui::GetItemRectMax() };
        const auto share{ ( ImGui::GetMousePos().y - low.y ) / ( high.y - low.y ) };
        const bool isBefore{ share < kEdgeShare };
        const bool isAfter{ share > 1.0f - kEdgeShare && !( row.mHasChildren && !mClosed.contains( row.mId ) ) };

        if ( const auto *payload{ ImGui::AcceptDragDropPayload( kPayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect ) } ) {
            const auto accent{ imgui::GetColorU32( ThemeColor::eAccent ) };
            auto *draw{ ImGui::GetWindowDrawList() };

            if ( isBefore || isAfter ) {
                const auto line{ isBefore ? low.y : high.y };
                draw->AddLine( { low.x, line }, { high.x, line }, accent, kDropLine );
            }
            else {
                draw->AddRect( low, high, accent, ImGui::GetStyle().FrameRounding );
            }

            if ( payload->IsDelivery() ) {
                const auto parent{ canvas.FindElement( row.mId )->mParentId };
                mRequest = { .mType = Request::Type::eMove, .mId = *static_cast<const CanvasElementId *>( payload->Data ) };
                mRequest.mParent = isBefore || isAfter ? parent : row.mId;
                mRequest.mNext = isBefore ? row.mId : renderer::kInvalidCanvasElement;

                if ( isAfter ) {
                    bool isPassed{};

                    for ( const auto &element: canvas.GetCommands() ) {
                        if ( isPassed && element.mParentId == parent && element.mId != mRequest.mId ) {
                            mRequest.mNext = element.mId;
                            break;
                        }

                        isPassed |= element.mId == row.mId;
                    }
                }
            }
        }

        ImGui::EndDragDropTarget();
    }

    auto CanvasElementsPanel::DrawRowMenu( Canvas &canvas, const Row &row ) -> void {
        using imgui::widget::MenuItem;

        if ( ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
            SelectCanvasElement( *mState, row.mId );
        }

        if ( !ImGui::BeginPopupContextItem( "Menu" ) ) {
            return;
        }

        if ( imgui::widget::BeginMenu( MKT_LOC( "canvas_elements_add_child" ).c_str() ) ) {
            if ( const auto added{ DrawAddCanvasElementMenu( canvas, row.mId, kNewChildPlace ) } ) {
                SelectCanvasElement( *mState, added );
            }

            ImGui::EndMenu();
        }

        ImGui::Separator();

        if ( MenuItem( MKT_LOC( "hierarchy_rename" ).c_str(), "F2" ) ) {
            StartRename( row.mId );
        }

        if ( MenuItem( MKT_LOC( "workspaces_duplicate" ).c_str(), "Ctrl+D" ) ) {
            mRequest = { .mType = Request::Type::eDuplicate, .mId = row.mId };
        }

        if ( MenuItem( MKT_LOC( "inspector_move_earlier" ).c_str() ) ) {
            canvas.MoveElement( row.mId, -1 );
        }

        if ( MenuItem( MKT_LOC( "inspector_move_later" ).c_str() ) ) {
            canvas.MoveElement( row.mId, 1 );
        }

        ImGui::Separator();

        if ( MenuItem( MKT_LOC( "editor_layer_delete" ).c_str(), "Del" ) ) {
            mRequest = { .mType = Request::Type::eDelete, .mId = row.mId };
        }

        ImGui::EndPopup();
    }

    auto CanvasElementsPanel::StartRename( const CanvasElementId id ) -> void {
        mRenamed = id;
        mTakesFocus = true;
        mName.clear();
    }

    // The name changes when the field is left; Escape leaves it as it was.
    auto CanvasElementsPanel::DrawNameField( renderer::CanvasCommand &element ) -> void {
        if ( mTakesFocus ) {
            mName = GetCanvasElementName( element );
            mName.resize( kMostNameBytes );
            ImGui::SetKeyboardFocusHere();
            mTakesFocus = false;
        }

        ImGui::InputText( "##Name", mName.data(), mName.size(), ImGuiInputTextFlags_AutoSelectAll );

        if ( ImGui::IsItemDeactivated() ) {
            if ( !ImGui::IsKeyPressed( ImGuiKey_Escape ) && mName[0] != '\0' ) {
                element.mName = mName.c_str();
            }

            mRenamed = renderer::kInvalidCanvasElement;
        }
    }

    auto CanvasElementsPanel::UpdateKeys() -> void {
        const auto element{ mState->mCanvasElement };

        if ( !mPanelIsFocused || !element || ImGui::GetIO().WantTextInput ) {
            return;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Delete, false ) ) {
            mRequest = { .mType = Request::Type::eDelete, .mId = element };
        }
        else if ( ImGui::IsKeyChordPressed( ImGuiMod_Ctrl | ImGuiKey_D ) ) {
            mRequest = { .mType = Request::Type::eDuplicate, .mId = element };
        }
        else if ( ImGui::IsKeyPressed( ImGuiKey_F2, false ) ) {
            StartRename( element );
        }
    }

    auto CanvasElementsPanel::CarryOut( Canvas &canvas ) -> void {
        const auto request{ eastl::exchange( mRequest, {} ) };

        switch ( request.mType ) {
            case Request::Type::eDelete:
                canvas.RemoveElement( request.mId );
                break;
            case Request::Type::eDuplicate:
                SelectCanvasElement( *mState, DuplicateCanvasElement( canvas, request.mId ) );
                break;
            case Request::Type::eMove:
                PlaceCanvasElement( canvas, request.mId, request.mParent, request.mNext );
                mClosed.erase( request.mParent );
                break;
            default:
                break;
        }

        if ( !canvas.FindElement( mState->mCanvasElement ) ) {
            mState->mCanvasElement = renderer::kInvalidCanvasElement;
        }
    }
}// namespace mikoto::editor
