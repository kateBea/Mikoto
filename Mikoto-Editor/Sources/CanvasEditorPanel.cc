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
#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Application/CanvasTools.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/Path.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/CanvasEditorPanel.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using imgui::ThemeColor;
    using renderer::Canvas;
    using renderer::CanvasCommand;
    using renderer::CanvasCommandType;
    using renderer::CanvasElementId;
    using renderer::CanvasLayoutMode;
    using renderer::CanvasRect;
    using renderer::CanvasResolvedElement;

    static constexpr ImVec2 kFirstSize{ 1000.0f, 640.0f };

    // In font sizes.
    static constexpr f32 kCanvasListWidth{ 12.0f };
    static constexpr f32 kScreenListWidth{ 15.0f };
    static constexpr f32 kToolWidth{ 2.2f };
    static constexpr f32 kAnchorPicture{ 2.6f };

    // On the screen, in pixels.
    static constexpr f32 kFitMargin{ 36.0f };
    static constexpr f32 kHandleRadius{ 4.0f };
    static constexpr f32 kHandleReach{ 8.0f };
    static constexpr f32 kRotationDistance{ 24.0f };
    static constexpr f32 kSnapReach{ 6.0f };
    static constexpr f32 kLineReach{ 6.0f };
    static constexpr f32 kAnchorSize{ 8.0f };
    static constexpr f32 kPickedWidth{ 1.5f };
    static constexpr f32 kOutlineOpacity{ 0.28f };

    static constexpr float2 kZoomLimits{ 0.05f, 16.0f };
    static constexpr f32 kZoomStep{ 1.15f };
    static constexpr f32 kSmallStep{ 1.0f };
    static constexpr f32 kLargeStep{ 10.0f };
    static constexpr f32 kSmallestSide{ 1.0f };
    static constexpr f32 kRotationStep{ 15.0f };
    static constexpr f32 kAnchorStep{ 0.25f };
    static constexpr f32 kAnchorReach{ 0.02f };
    static constexpr f32 kSmallestDeterminant{ 1e-10f };

    // Behind the elements, and around the canvas.
    static constexpr float4 kBackdrop{ 0.17f, 0.18f, 0.2f, 1.0f };
    static constexpr float4 kSurroundings{ 0.075f, 0.08f, 0.09f, 1.0f };

    // The handles, as shares of the element: corners and the middles of its sides.
    static constexpr eastl::array<float2, 8> kHandles{
        float2{ 0.0f, 0.0f }, float2{ 0.5f, 0.0f }, float2{ 1.0f, 0.0f }, float2{ 1.0f, 0.5f },
        float2{ 1.0f, 1.0f }, float2{ 0.5f, 1.0f }, float2{ 0.0f, 1.0f }, float2{ 0.0f, 0.5f },
    };

    struct ScreenSize {
        cstr mNameKey{};
        cstr mName{}; // One that is the same in every language.
        float2 mSize{};
    };

    static constexpr eastl::array<ScreenSize, 10> kScreens{ {
        { .mNameKey = "canvas_screen_own" },
        { .mName = "HD", .mSize = { 1280.0f, 720.0f } },
        { .mName = "Full HD", .mSize = { 1920.0f, 1080.0f } },
        { .mName = "QHD", .mSize = { 2560.0f, 1440.0f } },
        { .mName = "4K", .mSize = { 3840.0f, 2160.0f } },
        { .mNameKey = "canvas_screen_wide", .mSize = { 3440.0f, 1440.0f } },
        { .mName = "Steam Deck", .mSize = { 1280.0f, 800.0f } },
        { .mNameKey = "canvas_screen_phone_wide", .mSize = { 2400.0f, 1080.0f } },
        { .mNameKey = "canvas_screen_phone_tall", .mSize = { 1080.0f, 2400.0f } },
        { .mNameKey = "canvas_screen_tablet", .mSize = { 2048.0f, 1536.0f } },
    } };

    static auto GetScreenLabel( const ScreenSize &screen, const Canvas &canvas ) -> eastl::string {
        const auto size{ screen.mSize.x > 0.0f ? screen.mSize : canvas.GetReferenceSize() };
        return string::Format( "{}  {:.0f} x {:.0f}", screen.mName ? eastl::string{ screen.mName } : MKT_LOC( screen.mNameKey ), size.x, size.y );
    }

    static auto TransformPoint( const float4x4 &transform, const float2 &point ) -> float2 {
        return float2{ transform * float4{ point, 0.0f, 1.0f } };
    }

    static auto TransformDirection( const float4x4 &transform, const float2 &direction ) -> float2 {
        return float2{ transform * float4{ direction, 0.0f, 0.0f } };
    }

    static auto IsInvertible( const float4x4 &transform ) -> bool {
        return glm::abs( glm::determinant( transform ) ) > kSmallestDeterminant;
    }

    static auto GetDistance( const float2 &point, const float2 &from, const float2 &to ) -> f32 {
        const auto line{ to - from };
        const auto length{ glm::dot( line, line ) };
        const auto share{ length > 0.0f ? glm::clamp( glm::dot( point - from, line ) / length, 0.0f, 1.0f ) : 0.0f };
        return glm::distance( point, from + line * share );
    }

    // An element's box in its parent, with its scale. One that is turned has no straight edges to snap.
    static auto FindBox( const renderer::CanvasRectTransform &transform, const float2 &parentSize ) -> eastl::optional<CanvasRect> {
        if ( transform.mRotation != 0.0f ) {
            return eastl::nullopt;
        }

        const auto rect{ transform.Resolve( parentSize ) };
        const auto pivot{ rect.mPosition + rect.mSize * transform.mPivot };
        const auto low{ pivot + ( rect.mPosition - pivot ) * transform.mScale };
        const auto high{ pivot + ( rect.mPosition + rect.mSize - pivot ) * transform.mScale };
        return CanvasRect{ glm::min( low, high ), glm::abs( high - low ) };
    }

    CanvasEditorPanel::CanvasEditorPanel( const CanvasEditorPanelCreateInfo &info )
        : Panel{ "Canvas Editor", "Canvas Editor", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_DASHBOARD, mPanelName );
    }

    CanvasEditorPanel::~CanvasEditorPanel() {
        if ( mRenderer ) {
            mRenderer->Shutdown();
        }
    }

    auto CanvasEditorPanel::OnRender( f32 ) -> void {
        mPanelIsFocused = false;

        if ( mState->mOpen.mCanvasEditor.Take() ) {
            Focus();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        if ( imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
            DrawContents();
        }

        ImGui::End();
    }

    auto CanvasEditorPanel::DrawContents() -> void {
        auto *actor{ mState->GetCurrentCanvas() };

        if ( !actor ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "canvas_editor_none" ).c_str() );
            ImGui::Spacing();
            ImGui::BeginDisabled( !mState->mActiveScene );

            if ( ImGui::Button( MKT_LOC( "canvas_editor_new" ).c_str() ) ) {
                ( void )CreateCanvas( *mState );
            }

            ImGui::EndDisabled();
            return;
        }

        if ( const auto id{ actor->GetComponent<scene::TagComponent>().GetGuid() }; id != mEditedCanvas ) {
            mEditedCanvas = id;
            mGesture = {};
            mFits = true;
            mUndoGesture.Reset();
        }

        const auto capture{ [this]() -> eastl::optional<ActorSnapshot> {
            return mState->mActiveScene ? eastl::optional<ActorSnapshot>{ CaptureActors( *mState->mActiveScene, { &mEditedCanvas, 1 } ) } : eastl::nullopt;
        } };
        mUndoGesture.Begin( mState->mUndo, capture );

        auto &canvas{ actor->GetComponent<scene::CanvasComponent>().GetCanvas() };
        DrawToolbar( *actor, canvas );
        DrawView( canvas );

        mUndoGesture.End( mState->mUndo, capture, [this]( ActorSnapshot before, ActorSnapshot after ) {
            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_canvas" ), eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), eastl::move( after ) ) );
        } );
    }

    // =================================================
    // The bar above the view

    auto CanvasEditorPanel::DrawToolbar( scene::Actor &actor, Canvas &canvas ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const ImVec2 toolSize{ kToolWidth * unit, ImGui::GetFrameHeight() };
        DrawCanvases( actor );
        ImGui::SameLine();

        if ( ImGui::Button( string::Format( "{}  {}", ICON_MD_ADD, MKT_LOC( "canvas_editor_add" ) ).c_str() ) ) {
            ImGui::OpenPopup( "Add" );
        }

        if ( ImGui::BeginPopup( "Add" ) ) {
            // Into the middle of what is seen.
            const auto middle{ glm::clamp( ToCanvas( { mCorner.x + mSize.x * 0.5f, mCorner.y + mSize.y * 0.5f } ), float2{ 0.0f }, mRootSize ) };

            if ( const auto added{ DrawAddCanvasElementMenu( canvas, renderer::kInvalidCanvasElement, glm::round( middle ) ) } ) {
                SelectCanvasElement( *mState, added );
            }

            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !canvas.FindElement( mState->mCanvasElement ) );

        if ( ImGui::Button( string::Format( "{}  {}", ICON_MD_FILTER_CENTER_FOCUS, MKT_LOC( "canvas_editor_anchors" ) ).c_str() ) ) {
            ImGui::OpenPopup( "Anchors" );
        }

        imgui::widget::TooltipText( MKT_LOC( "canvas_editor_anchors_help" ) );
        ImGui::EndDisabled();

        if ( ImGui::BeginPopup( "Anchors" ) ) {
            DrawAnchorMenu( canvas );
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        DrawScreens( canvas );
        ImGui::SameLine();

        if ( imgui::widget::ToggleIconButton( "##Outlines", ICON_MD_HIGHLIGHT_ALT, mHasOutlines, toolSize ) ) {
            mHasOutlines = !mHasOutlines;
        }

        imgui::widget::TooltipText( MKT_LOC( "canvas_editor_outlines" ) );
        ImGui::SameLine();

        if ( imgui::widget::ToggleIconButton( "##Fit", ICON_MD_FIT_SCREEN, mFits, toolSize ) ) {
            mFits = true;
        }

        imgui::widget::TooltipText( MKT_LOC( "canvas_editor_fit" ) );
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled( "%.0f%%", mZoom * 100.0f );
    }

    auto CanvasEditorPanel::DrawCanvases( const scene::Actor &current ) -> void {
        ImGui::SetNextItemWidth( kCanvasListWidth * ImGui::GetFontSize() );

        if ( !imgui::widget::BeginDropdown( "##Canvas", current.GetComponent<scene::TagComponent>().GetTag().c_str() ) ) {
            return;
        }

        for ( const auto [entity, canvas, tag]: mState->mActiveScene->GetRegistry().view<scene::CanvasComponent, scene::TagComponent>().each() ) {
            ImGui::PushID( static_cast<int>( entity ) );

            if ( ImGui::Selectable( tag.GetTag().c_str(), entity == current.Get() ) ) {
                mState->SelectEntity( mState->mActiveScene->FindByID( tag.GetGuid() ) );
            }

            ImGui::PopID();
        }

        ImGui::Separator();

        if ( ImGui::Selectable( MKT_LOC( "canvas_editor_new" ).c_str() ) ) {
            ( void )CreateCanvas( *mState );
        }

        ImGui::EndCombo();
    }

    // Four by four: left, middle, right and the whole width; top, middle, bottom and the whole height.
    auto CanvasEditorPanel::DrawAnchorMenu( Canvas &canvas ) -> void {
        static constexpr eastl::array<float2, 4> kSpans{ float2{ 0.0f, 0.0f }, float2{ 0.5f, 0.5f }, float2{ 1.0f, 1.0f }, float2{ 0.0f, 1.0f } };
        static constexpr f32 kInset{ 0.18f };
        static constexpr f32 kDot{ 2.5f };

        auto *element{ canvas.FindElement( mState->mCanvasElement ) };

        if ( !element ) {
            ImGui::CloseCurrentPopup();
            return;
        }

        const auto side{ kAnchorPicture * ImGui::GetFontSize() };
        const auto accent{ imgui::GetColorU32( ThemeColor::eAccent ) };
        const auto &transform{ element->mTransform };
        const bool isAnchored{ transform.mLayoutMode != CanvasLayoutMode::eNone };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImGui::GetStyle().ItemInnerSpacing };

        for ( usize row{}; row < kSpans.size(); ++row ) {
            for ( usize column{}; column < kSpans.size(); ++column ) {
                const float2 low{ kSpans[column].x, kSpans[row].x };
                const float2 high{ kSpans[column].y, kSpans[row].y };
                const bool isCurrent{ isAnchored && transform.mAnchorMin == low && transform.mAnchorMax == high };
                ImGui::PushID( static_cast<int>( row * kSpans.size() + column ) );

                if ( column > 0 ) {
                    ImGui::SameLine();
                }

                const auto origin{ ImGui::GetCursorScreenPos() };

                if ( ImGui::InvisibleButton( "##Anchor", { side, side } ) ) {
                    SetCanvasAnchors( element->mTransform, low, high, GetParentSize( canvas, *element ) );
                    ImGui::CloseCurrentPopup();
                }

                // The parent, and what the element holds on to in it.
                auto *draw{ ImGui::GetWindowDrawList() };
                const auto color{ isCurrent ? accent : ImGui::GetColorU32( ImGuiCol_Text ) };
                const auto inner{ side * ( 1.0f - 2.0f * kInset ) };
                const ImVec2 corner{ origin.x + side * kInset, origin.y + side * kInset };
                const ImVec2 from{ corner.x + inner * low.x, corner.y + inner * low.y };
                const ImVec2 to{ corner.x + inner * high.x, corner.y + inner * high.y };
                draw->AddRectFilled( origin, { origin.x + side, origin.y + side }, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );
                draw->AddRect( corner, { corner.x + inner, corner.y + inner }, ImGui::GetColorU32( ImGuiCol_TextDisabled ) );

                if ( low == high ) {
                    draw->AddCircleFilled( from, kDot * 1.4f, color );
                }
                else if ( low.x == high.x || low.y == high.y ) {
                    draw->AddLine( from, to, color, kDot );
                }
                else {
                    draw->AddRectFilled( from, to, isCurrent ? accent : ImGui::GetColorU32( ImGuiCol_TextDisabled ) );
                }

                ImGui::PopID();
            }
        }

        if ( ImGui::Button( MKT_LOC( "canvas_editor_anchors_none" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            const auto parentSize{ GetParentSize( canvas, *element ) };
            const auto rectangle{ transform.Resolve( parentSize ) };
            element->mTransform.mLayoutMode = CanvasLayoutMode::eNone;
            SetCanvasRectangle( element->mTransform, rectangle, parentSize );
            ImGui::CloseCurrentPopup();
        }
    }

    // A canvas in the world has one size; only one over the game follows the screen.
    auto CanvasEditorPanel::DrawScreens( const Canvas &canvas ) -> void {
        const bool isOverlay{ canvas.IsOverlay() };
        const auto shown{ isOverlay ? mScreen : 0 };
        ImGui::BeginDisabled( !isOverlay );
        ImGui::SetNextItemWidth( kScreenListWidth * ImGui::GetFontSize() );

        if ( imgui::widget::BeginDropdown( "##Screen", GetScreenLabel( kScreens[shown], canvas ).c_str(), ImGuiComboFlags_HeightLargest ) ) {
            for ( usize index{}; index < kScreens.size(); ++index ) {
                if ( ImGui::Selectable( GetScreenLabel( kScreens[index], canvas ).c_str(), index == mScreen ) ) {
                    mScreen = index;
                    mFits = true;
                }
            }

            ImGui::EndCombo();
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "canvas_editor_screen_help" ) );
    }

    // =================================================
    // The view

    auto CanvasEditorPanel::DrawView( Canvas &canvas ) -> void {
        mCorner = ImGui::GetCursorScreenPos();
        mSize = ImGui::GetContentRegionAvail();

        if ( mSize.x < 1.0f || mSize.y < 1.0f ) {
            return;
        }

        ImGui::InvisibleButton( "##View", mSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle );
        mIsHovered = ImGui::IsItemHovered();
        AcceptImage( canvas );

        UpdateKeys( canvas );
        UpdateLayout( canvas );
        UpdateNavigation();
        UpdateMouse( canvas );

        // What was just changed shows in this frame.
        UpdateLayout( canvas );
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( mCorner, { mCorner.x + mSize.x, mCorner.y + mSize.y }, true );
        DrawPicture( canvas );
        DrawOutlines( canvas );
        DrawHandles( canvas );

        for ( const auto &guide: mGuides ) {
            draw->AddLine( ToScreen( guide.mFrom ), ToScreen( guide.mTo ), imgui::GetColorU32( ThemeColor::eSnapTarget ), 1.0f );
        }

        draw->PopClipRect();
    }

    auto CanvasEditorPanel::UpdateLayout( const Canvas &canvas ) -> void {
        const auto &screen{ kScreens[canvas.IsOverlay() ? mScreen : 0] };
        mRootSize = screen.mSize.x > 0.0f ? canvas.GetLayoutSize( screen.mSize ) : canvas.GetReferenceSize();
        const auto elements{ canvas.GetResolvedElements( mRootSize ) };
        mElements.assign( elements.begin(), elements.end() );

        if ( mFits ) {
            const auto room{ glm::max( float2{ mSize.x, mSize.y } - 2.0f * kFitMargin, float2{ 1.0f } ) };
            const auto zooms{ room / glm::max( mRootSize, float2{ 1.0f } ) };
            mZoom = glm::clamp( glm::min( zooms.x, zooms.y ), kZoomLimits.x, kZoomLimits.y );
            mPan = {};
        }
    }

    auto CanvasEditorPanel::UpdateNavigation() -> void {
        const auto &io{ ImGui::GetIO() };

        if ( mIsHovered && io.MouseWheel != 0.0f ) {
            // What is under the mouse stays there.
            const auto place{ ToCanvas( io.MousePos ) };
            mFits = false;
            mZoom = glm::clamp( mZoom * glm::pow( kZoomStep, io.MouseWheel ), kZoomLimits.x, kZoomLimits.y );
            const auto moved{ ToScreen( place ) };
            mPan += float2{ io.MousePos.x - moved.x, io.MousePos.y - moved.y };
        }

        if ( mIsHovered && mGesture.mType == GestureType::eNone && ( ImGui::IsMouseClicked( ImGuiMouseButton_Middle ) || ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) ) {
            mGesture = { .mType = GestureType::ePan, .mStart = { io.MousePos.x, io.MousePos.y }, .mPan = mPan };
        }

        if ( mGesture.mType == GestureType::ePan ) {
            if ( !ImGui::IsMouseDown( ImGuiMouseButton_Middle ) && !ImGui::IsMouseDown( ImGuiMouseButton_Right ) ) {
                mGesture = {};
                return;
            }

            const auto moved{ float2{ io.MousePos.x, io.MousePos.y } - mGesture.mStart };
            mFits &= moved == float2{ 0.0f };
            mPan = mGesture.mPan + moved;
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeAll );
        }
    }

    auto CanvasEditorPanel::UpdateMouse( Canvas &canvas ) -> void {
        mGuides.clear();

        if ( mGesture.mType == GestureType::ePan ) {
            return;
        }

        const auto place{ ToCanvas( ImGui::GetMousePos() ) };

        if ( mGesture.mType == GestureType::eNone ) {
            if ( !mIsHovered ) {
                return;
            }

            const auto handle{ FindHandle( canvas ) };

            if ( handle ) {
                const bool isCorner{ handle->first == GestureType::eResize };
                ImGui::SetMouseCursor( isCorner ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Hand );
            }

            if ( !ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                return;
            }

            if ( handle ) {
                Begin( handle->first, handle->second, canvas );
                return;
            }

            // What is picked already is moved, also when something else covers it.
            if ( const auto *picked{ FindLayout( canvas, mState->mCanvasElement ) }; picked && IsAt( canvas, *picked, place ) ) {
                Begin( GestureType::ePick, 0, canvas );
                return;
            }

            SelectCanvasElement( *mState, FindElementAt( canvas, place ) );

            if ( mState->mCanvasElement ) {
                Begin( GestureType::ePick, 0, canvas );
            }

            return;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
            Cancel( canvas );
            return;
        }

        if ( ImGui::IsMouseReleased( ImGuiMouseButton_Left ) || !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
            // A click that moved nothing picks what is in front there.
            if ( mGesture.mType == GestureType::ePick ) {
                SelectCanvasElement( *mState, FindElementAt( canvas, place ) );
            }

            mGesture = {};
            return;
        }

        if ( mGesture.mType == GestureType::ePick && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            mGesture.mType = GestureType::eMove;
        }

        if ( mGesture.mType != GestureType::ePick ) {
            Apply( canvas );
        }
    }

    auto CanvasEditorPanel::UpdateKeys( Canvas &canvas ) -> void {
        if ( !mPanelIsFocused || ImGui::GetIO().WantTextInput || mGesture.mType != GestureType::eNone ) {
            return;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_F, false ) ) {
            mFits = true;
        }

        auto *element{ canvas.FindElement( mState->mCanvasElement ) };

        if ( !element ) {
            return;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) ) {
            SelectCanvasElement( *mState, renderer::kInvalidCanvasElement );
            return;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Delete, false ) ) {
            canvas.RemoveElement( mState->mCanvasElement );
            SelectCanvasElement( *mState, renderer::kInvalidCanvasElement );
            return;
        }

        if ( ImGui::IsKeyChordPressed( ImGuiMod_Ctrl | ImGuiKey_D ) ) {
            SelectCanvasElement( *mState, DuplicateCanvasElement( canvas, mState->mCanvasElement ) );
            return;
        }

        const auto step{ ImGui::GetIO().KeyShift ? kLargeStep : kSmallStep };
        float2 moved{};
        moved.x += ImGui::IsKeyPressed( ImGuiKey_RightArrow ) ? step : 0.0f;
        moved.x -= ImGui::IsKeyPressed( ImGuiKey_LeftArrow ) ? step : 0.0f;
        moved.y += ImGui::IsKeyPressed( ImGuiKey_DownArrow ) ? step : 0.0f;
        moved.y -= ImGui::IsKeyPressed( ImGuiKey_UpArrow ) ? step : 0.0f;

        if ( moved != float2{ 0.0f } ) {
            const auto parentSize{ GetParentSize( canvas, *element ) };
            auto rectangle{ element->mTransform.Resolve( parentSize ) };
            rectangle.mPosition += moved;
            SetCanvasRectangle( element->mTransform, rectangle, parentSize );
        }
    }

    // A picture dropped from the Content Browser becomes an image where it was dropped.
    auto CanvasEditorPanel::AcceptImage( Canvas &canvas ) -> void {
        if ( !ImGui::BeginDragDropTarget() ) {
            return;
        }

        if ( const auto *payload{ ImGui::AcceptDragDropPayload( "CONTENT_BROWSER_TEXT_IMAGE" ) }; payload && payload->DataSize > 1 ) {
            const filesystem::Path path{ static_cast<cstr>( payload->Data ) };
            const auto added{ AddCanvasElement( canvas, CanvasCommandType::eSprite, renderer::kInvalidCanvasElement, {} ) };
            auto &element{ *canvas.FindElement( added ) };
            element.mName = eastl::string{ path.GetStem() };
            element.mRounding = 0.0f;
            element.mTransform.mUniformResize = true;
            element.SetTexture( asset::AssetRegistryService::Get()->LoadNow<asset::Texture>( path, renderer::rhi::TextureDimension::eTexture2D ) );

            // Its own size, or as much of it as the canvas has room for.
            if ( const auto texture{ element.GetTexture() } ) {
                const float2 size{ texture->GetWidth(), texture->GetHeight() };
                const auto room{ mRootSize * 0.5f / size };
                element.mTransform.mSizeDelta = glm::round( size * glm::min( 1.0f, glm::min( room.x, room.y ) ) );
            }

            element.mTransform.mAnchoredPosition = glm::round( ToCanvas( ImGui::GetMousePos() ) - element.mTransform.mSizeDelta * 0.5f );
            SelectCanvasElement( *mState, added );
        }

        ImGui::EndDragDropTarget();
    }

    // =================================================
    // Changing an element

    auto CanvasEditorPanel::Begin( const GestureType type, const i32 handle, const Canvas &canvas ) -> void {
        const auto *element{ canvas.FindElement( mState->mCanvasElement ) };
        const auto *layout{ FindLayout( canvas, mState->mCanvasElement ) };

        if ( !element || !layout || !IsInvertible( layout->mLocalToCanvas ) ) {
            return;
        }

        mGesture = {
            .mType = type,
            .mHandle = handle,
            .mStart = ToCanvas( ImGui::GetMousePos() ),
            .mElement = *element,
            .mParentSize = GetParentSize( canvas, *element ),
            .mParentToCanvas = GetParentTransform( canvas, *element ),
            .mLocalToCanvas = layout->mLocalToCanvas,
        };
    }

    // Always from how it was at the start, so that nothing adds up.
    auto CanvasEditorPanel::Apply( Canvas &canvas ) -> void {
        auto *element{ canvas.FindElement( mGesture.mElement.mId ) };

        if ( !element ) {
            mGesture = {};
            return;
        }

        element->mTransform = mGesture.mElement.mTransform;

        switch ( mGesture.mType ) {
            case GestureType::eMove:
                ApplyMove( canvas, *element );
                break;
            case GestureType::eResize:
                ApplyResize( canvas, *element );
                break;
            case GestureType::eRotate:
                ApplyRotation( *element );
                break;
            case GestureType::eLinePoint:
                ApplyLinePoint( *element );
                break;
            case GestureType::eAnchors:
                ApplyAnchors( *element );
                break;
            default:
                break;
        }
    }

    auto CanvasEditorPanel::Cancel( Canvas &canvas ) -> void {
        if ( auto *element{ canvas.FindElement( mGesture.mElement.mId ) } ) {
            element->mTransform = mGesture.mElement.mTransform;
            element->mStart = mGesture.mElement.mStart;
            element->mEnd = mGesture.mElement.mEnd;
        }

        mGesture = {};
    }

    auto CanvasEditorPanel::FindSnap( const Canvas &canvas, const i32 axis, const eastl::span<const f32> places ) const -> Snap {
        const auto scale{ glm::length( TransformDirection( mGesture.mParentToCanvas, axis == 0 ? float2{ 1.0f, 0.0f } : float2{ 0.0f, 1.0f } ) ) };
        Snap best{ .mOffset = kSnapReach / glm::max( mZoom * scale, kSmallestDeterminant ) };

        const auto tryLine{ [&]( const f32 line ) {
            for ( const auto place: places ) {
                if ( const auto offset{ line - place }; glm::abs( offset ) < glm::abs( best.mOffset ) ) {
                    best = { .mOffset = offset, .mLine = line, .mIsFound = true };
                }
            }
        } };
        const auto tryBox{ [&]( const CanvasRect &box ) {
            tryLine( box.mPosition[axis] );
            tryLine( box.mPosition[axis] + box.mSize[axis] * 0.5f );
            tryLine( box.mPosition[axis] + box.mSize[axis] );
        } };

        tryBox( { {}, mGesture.mParentSize } );

        for ( const auto &sibling: canvas.GetCommands() ) {
            if ( sibling.mParentId != mGesture.mElement.mParentId || sibling.mId == mGesture.mElement.mId || !sibling.mVisible || sibling.mType == CanvasCommandType::eLine ) {
                continue;
            }

            if ( const auto box{ FindBox( sibling.mTransform, mGesture.mParentSize ) } ) {
                tryBox( *box );
            }
        }

        best.mOffset = best.mIsFound ? best.mOffset : 0.0f;
        return best;
    }

    auto CanvasEditorPanel::AddGuide( const i32 axis, const f32 line ) -> void {
        float2 from{};
        float2 to{ mGesture.mParentSize };
        from[axis] = to[axis] = line;
        mGuides.push_back( { TransformPoint( mGesture.mParentToCanvas, from ), TransformPoint( mGesture.mParentToCanvas, to ) } );
    }

    auto CanvasEditorPanel::ApplyMove( Canvas &canvas, CanvasCommand &element ) -> void {
        const auto &io{ ImGui::GetIO() };
        auto moved{ TransformDirection( glm::inverse( mGesture.mParentToCanvas ), ToCanvas( io.MousePos ) - mGesture.mStart ) };

        // Along one axis only.
        if ( io.KeyShift ) {
            moved[glm::abs( moved.x ) > glm::abs( moved.y ) ? 1 : 0] = 0.0f;
        }

        auto rectangle{ element.mTransform.Resolve( mGesture.mParentSize ) };
        const auto box{ io.KeyCtrl ? eastl::nullopt : FindBox( element.mTransform, mGesture.mParentSize ) };

        for ( i32 axis{}; axis < 2; ++axis ) {
            Snap snap{};

            if ( box && moved[axis] != 0.0f ) {
                const auto low{ box->mPosition[axis] + moved[axis] };
                const eastl::array<f32, 3> places{ low, low + box->mSize[axis] * 0.5f, low + box->mSize[axis] };
                snap = FindSnap( canvas, axis, places );
            }

            if ( snap.mIsFound ) {
                rectangle.mPosition[axis] += moved[axis] + snap.mOffset;
                AddGuide( axis, snap.mLine );
            }
            else if ( moved[axis] != 0.0f ) {
                rectangle.mPosition[axis] = glm::round( rectangle.mPosition[axis] + moved[axis] );
            }
        }

        SetCanvasRectangle( element.mTransform, rectangle, mGesture.mParentSize );
    }

    auto CanvasEditorPanel::ApplyResize( Canvas &canvas, CanvasCommand &element ) -> void {
        const auto &io{ ImGui::GetIO() };
        const auto &handle{ kHandles[static_cast<usize>( mGesture.mHandle )] };
        const auto before{ element.mTransform.Resolve( mGesture.mParentSize ) };
        const auto toLocal{ glm::inverse( mGesture.mLocalToCanvas ) };
        const auto moved{ TransformPoint( toLocal, ToCanvas( io.MousePos ) ) - TransformPoint( toLocal, mGesture.mStart ) };

        // Where the element's edges go, in its own pixels.
        float2 low{};
        float2 high{ before.mSize };
        const bool isCorner{ handle.x != 0.5f && handle.y != 0.5f };
        const bool keepsShape{ isCorner && io.KeyShift != element.mTransform.mUniformResize };
        const bool canSnap{ !io.KeyCtrl && !keepsShape && element.mTransform.mRotation == 0.0f && element.mTransform.mScale == float2{ 1.0f } };

        for ( i32 axis{}; axis < 2; ++axis ) {
            if ( handle[axis] == 0.5f ) {
                continue;
            }

            auto &edge{ handle[axis] < 0.5f ? low[axis] : high[axis] };
            edge = glm::round( edge + moved[axis] );

            if ( canSnap ) {
                const auto place{ before.mPosition[axis] + edge };

                if ( const auto snap{ FindSnap( canvas, axis, { &place, 1 } ) }; snap.mIsFound ) {
                    edge += snap.mOffset;
                    AddGuide( axis, snap.mLine );
                }
            }

            edge = handle[axis] < 0.5f ? glm::min( edge, high[axis] - kSmallestSide ) : glm::max( edge, low[axis] + kSmallestSide );
        }

        if ( keepsShape && before.mSize.x > 0.0f && before.mSize.y > 0.0f ) {
            const auto shares{ ( high - low ) / before.mSize };
            const auto size{ before.mSize * glm::max( shares.x, shares.y ) };

            for ( i32 axis{}; axis < 2; ++axis ) {
                ( handle[axis] < 0.5f ? low[axis] : high[axis] ) = handle[axis] < 0.5f ? high[axis] - size[axis] : low[axis] + size[axis];
            }
        }

        // The opposite corner stays, also when the element is turned or scaled around its pivot.
        const auto size{ high - low };
        const auto pivot{ size * element.mTransform.mPivot };
        const auto fromLocal{ glm::inverse( mGesture.mParentToCanvas ) * mGesture.mLocalToCanvas };
        const auto corner{ TransformPoint( fromLocal, low ) };
        SetCanvasRectangle( element.mTransform, { corner - pivot + TransformDirection( fromLocal, pivot ), size }, mGesture.mParentSize );
    }

    auto CanvasEditorPanel::ApplyRotation( CanvasCommand &element ) const -> void {
        const auto toParent{ glm::inverse( mGesture.mParentToCanvas ) };
        const auto rectangle{ element.mTransform.Resolve( mGesture.mParentSize ) };
        const auto pivot{ rectangle.mPosition + rectangle.mSize * element.mTransform.mPivot };
        const auto from{ TransformPoint( toParent, mGesture.mStart ) - pivot };
        const auto to{ TransformPoint( toParent, ToCanvas( ImGui::GetMousePos() ) ) - pivot };
        const auto turned{ glm::degrees( glm::atan( to.y, to.x ) - glm::atan( from.y, from.x ) ) };
        const auto step{ ImGui::GetIO().KeyShift ? kRotationStep : 1.0f };
        const auto angle{ glm::round( ( element.mTransform.mRotation + turned ) / step ) * step };

        // Between -180 and 180, as one would type it.
        element.mTransform.mRotation = angle - 360.0f * glm::round( angle / 360.0f );
    }

    auto CanvasEditorPanel::ApplyLinePoint( CanvasCommand &element ) const -> void {
        const bool isStart{ mGesture.mHandle == 0 };
        const auto &fixed{ isStart ? mGesture.mElement.mEnd : mGesture.mElement.mStart };
        auto place{ glm::round( TransformPoint( glm::inverse( mGesture.mLocalToCanvas ), ToCanvas( ImGui::GetMousePos() ) ) ) };

        // Straight across, or straight down.
        if ( ImGui::GetIO().KeyShift ) {
            const auto line{ glm::abs( place - fixed ) };
            place[line.x > line.y ? 1 : 0] = fixed[line.x > line.y ? 1 : 0];
        }

        ( isStart ? element.mStart : element.mEnd ) = place;
    }

    auto CanvasEditorPanel::ApplyAnchors( CanvasCommand &element ) const -> void {
        const auto &before{ mGesture.mElement.mTransform };
        auto share{ TransformPoint( glm::inverse( mGesture.mParentToCanvas ), ToCanvas( ImGui::GetMousePos() ) ) / glm::max( mGesture.mParentSize, float2{ kSmallestSide } ) };
        share = glm::clamp( share, float2{ 0.0f }, float2{ 1.0f } );

        for ( i32 axis{}; axis < 2 && !ImGui::GetIO().KeyCtrl; ++axis ) {
            const auto nearest{ glm::round( share[axis] / kAnchorStep ) * kAnchorStep };
            share[axis] = glm::abs( nearest - share[axis] ) < kAnchorReach ? nearest : share[axis];
        }

        // Both ends together while they are one point, otherwise the one that was taken.
        const bool isPoint{ before.mAnchorMin == before.mAnchorMax };
        const auto low{ isPoint ? share : mGesture.mHandle == 0 ? glm::min( share, before.mAnchorMax ) : before.mAnchorMin };
        const auto high{ isPoint ? share : mGesture.mHandle == 0 ? before.mAnchorMax : glm::max( share, before.mAnchorMin ) };
        SetCanvasAnchors( element.mTransform, low, high, mGesture.mParentSize );
    }

    // =================================================
    // Drawing

    auto CanvasEditorPanel::DrawPicture( const Canvas &canvas ) -> void {
        MKT_BEGIN_PROFILER();
        auto *draw{ ImGui::GetWindowDrawList() };
        const ImVec2 end{ mCorner.x + mSize.x, mCorner.y + mSize.y };
        draw->AddRectFilled( mCorner, end, ImGui::ColorConvertFloat4ToU32( { kSurroundings.r, kSurroundings.g, kSurroundings.b, kSurroundings.a } ) );

        if ( !mRenderer ) {
            mRenderer = eastl::make_unique<renderer::CanvasRenderer>( "CanvasEditor" );
            mRenderer->Initialize();
        }

        const auto origin{ ToScreen( {} ) };
        mRenderer->Render( canvas, {
            .mSize = core::uint2{ glm::ceil( float2{ mSize.x, mSize.y } ) },
            .mRootSize = mRootSize,
            .mOrigin = { origin.x - mCorner.x, origin.y - mCorner.y },
            .mScale = mZoom,
            .mSurroundings = kSurroundings,
            .mBackdrop = kBackdrop,
        } );

        if ( const auto image{ mRenderer->GetImage() } ) {
            const float2 whole{ mRenderer->GetImageSize() };
            const auto shown{ glm::min( float2{ mSize.x, mSize.y }, whole ) };
            draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( image ), mCorner, { mCorner.x + shown.x, mCorner.y + shown.y }, {}, { shown.x / whole.x, shown.y / whole.y } );
        }
        else {
            draw->AddRectFilled( origin, ToScreen( mRootSize ), ImGui::ColorConvertFloat4ToU32( { kBackdrop.r, kBackdrop.g, kBackdrop.b, kBackdrop.a } ) );
            DrawStandIn( canvas );
        }

        draw->AddRect( origin, ToScreen( mRootSize ), ImGui::GetColorU32( ImGuiCol_TextDisabled ) );
    }

    auto CanvasEditorPanel::DrawStandIn( const Canvas &canvas ) const -> void {
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto commands{ canvas.GetCommands() };

        for ( const auto &layout: mElements ) {
            const auto &element{ commands[layout.mCommandIndex] };

            if ( !layout.mVisible ) {
                continue;
            }

            const auto &size{ layout.mRect.mSize };
            const auto color{ ImGui::ColorConvertFloat4ToU32( { element.mColor.mR, element.mColor.mG, element.mColor.mB, element.mColor.mA } ) };
            const auto getPoint{ [&]( const float2 &place ) { return ToScreen( TransformPoint( layout.mLocalToCanvas, place ) ); } };
            const eastl::array<ImVec2, 4> corners{ getPoint( {} ), getPoint( { size.x, 0.0f } ), getPoint( size ), getPoint( { 0.0f, size.y } ) };

            if ( element.mType == CanvasCommandType::eLine ) {
                draw->AddLine( getPoint( element.mStart ), getPoint( element.mEnd ), color, element.mThickness * mZoom );
            }
            else if ( element.mType == CanvasCommandType::eRect ) {
                draw->AddPolyline( corners.data(), static_cast<int>( corners.size() ), color, ImDrawFlags_Closed, element.mThickness * mZoom );
            }
            else if ( const auto texture{ element.mType == CanvasCommandType::eSprite ? element.GetTexture() : renderer::rhi::TextureHandle{} } ) {
                draw->AddImageQuad( imgui::ImGuiService::Get()->GetTextureID( texture ), corners[0], corners[1], corners[2], corners[3], { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f }, color );
            }
            else if ( element.mType == CanvasCommandType::eStick ) {
                const auto middle{ getPoint( size * 0.5f ) };
                const auto edge{ getPoint( { size.x * 0.5f, 0.0f } ) };
                draw->AddCircleFilled( middle, glm::length( float2{ edge.x - middle.x, edge.y - middle.y } ), color );
            }
            else if ( element.mType != CanvasCommandType::eText && element.mType != CanvasCommandType::eSprite ) {
                draw->AddConvexPolyFilled( corners.data(), static_cast<int>( corners.size() ), color );
            }

            // Text from the top left; what stands on a control in its middle.
            if ( !element.mText.empty() ) {
                const auto fontSize{ element.mFontSize * mZoom };
                const bool isControl{ IsCanvasControl( element.mType ) };
                const auto extent{ ImGui::GetFont()->CalcTextSizeA( fontSize, FLT_MAX, 0.0f, element.mText.c_str() ) };
                const auto middle{ getPoint( size * 0.5f ) };
                const ImVec2 place{ isControl ? ImVec2{ middle.x - extent.x * 0.5f, middle.y - extent.y * 0.5f } : corners[0] };
                draw->AddText( ImGui::GetFont(), fontSize, place, isControl ? IM_COL32_WHITE : color, element.mText.c_str() );
            }
        }
    }

    auto CanvasEditorPanel::DrawElementBox( const CanvasResolvedElement &element, const ImU32 color, const f32 width ) const -> void {
        eastl::array<ImVec2, 4> corners{};

        // Corners and sides take turns.
        for ( usize index{}; index < corners.size(); ++index ) {
            corners[index] = ToScreen( TransformPoint( element.mLocalToCanvas, element.mRect.mSize * kHandles[index * 2] ) );
        }

        ImGui::GetWindowDrawList()->AddPolyline( corners.data(), static_cast<int>( corners.size() ), color, ImDrawFlags_Closed, width );
    }

    auto CanvasEditorPanel::DrawOutlines( const Canvas &canvas ) const -> void {
        const auto commands{ canvas.GetCommands() };

        if ( mHasOutlines ) {
            const auto color{ ImGui::GetColorU32( ImGuiCol_Text, kOutlineOpacity ) };

            for ( const auto &element: mElements ) {
                if ( element.mVisible && commands[element.mCommandIndex].mType != CanvasCommandType::eLine ) {
                    DrawElementBox( element, color, 1.0f );
                }
            }
        }

        // What a click would pick.
        if ( mIsHovered && mGesture.mType == GestureType::eNone ) {
            if ( const auto *hovered{ FindLayout( canvas, FindElementAt( canvas, ToCanvas( ImGui::GetMousePos() ) ) ) } ) {
                DrawElementBox( *hovered, imgui::GetColorU32( ThemeColor::eAccent, 0.6f ), 1.0f );
            }
        }
    }

    auto CanvasEditorPanel::DrawHandles( const Canvas &canvas ) const -> void {
        const auto *element{ canvas.FindElement( mState->mCanvasElement ) };
        const auto *layout{ FindLayout( canvas, mState->mCanvasElement ) };

        if ( !element || !layout ) {
            return;
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto accent{ imgui::GetColorU32( ThemeColor::eAccent ) };
        const auto drawHandle{ [draw, accent]( const ImVec2 &place ) {
            draw->AddCircleFilled( place, kHandleRadius + 1.0f, accent );
            draw->AddCircleFilled( place, kHandleRadius - 0.5f, IM_COL32_WHITE );
        } };

        if ( element->mType == CanvasCommandType::eLine ) {
            const auto from{ ToScreen( TransformPoint( layout->mLocalToCanvas, element->mStart ) ) };
            const auto to{ ToScreen( TransformPoint( layout->mLocalToCanvas, element->mEnd ) ) };
            draw->AddLine( from, to, accent, kPickedWidth );
            drawHandle( from );
            drawHandle( to );
            return;
        }

        DrawAnchors( canvas, *element );
        DrawElementBox( *layout, accent, kPickedWidth );
        const auto rotation{ GetRotationHandle( *layout ) };
        draw->AddLine( ToScreen( TransformPoint( layout->mLocalToCanvas, layout->mRect.mSize * kHandles[1] ) ), rotation, accent, 1.0f );
        drawHandle( rotation );

        for ( const auto &handle: kHandles ) {
            drawHandle( ToScreen( TransformPoint( layout->mLocalToCanvas, layout->mRect.mSize * handle ) ) );
        }

        // Its size while it changes.
        if ( mGesture.mType == GestureType::eResize || mGesture.mType == GestureType::eMove || mGesture.mType == GestureType::eRotate ) {
            const auto rectangle{ element->mTransform.Resolve( mGesture.mParentSize ) };
            const auto text{ mGesture.mType == GestureType::eResize ? string::Format( "{:.0f} x {:.0f}", rectangle.mSize.x, rectangle.mSize.y )
                             : mGesture.mType == GestureType::eMove ? string::Format( "{:.0f}, {:.0f}", rectangle.mPosition.x, rectangle.mPosition.y )
                                                                    : string::Format( "{:.0f}\xc2\xb0", element->mTransform.mRotation ) };
            ImGui::SetTooltip( "%s", text.c_str() );
        }
    }

    // Where the element holds on to its parent: small arrowheads that point to the place, or to the two ends.
    auto CanvasEditorPanel::DrawAnchors( const Canvas &canvas, const CanvasCommand &element ) const -> void {
        const auto &transform{ element.mTransform };

        if ( transform.mLayoutMode == CanvasLayoutMode::eNone ) {
            return;
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto color{ imgui::GetColorU32( ThemeColor::eSnapSource ) };
        const auto drawMark{ [draw, color]( const ImVec2 &place, const float2 &way ) {
            const ImVec2 along{ place.x + way.x * kAnchorSize, place.y + way.y * kAnchorSize * 0.35f };
            const ImVec2 down{ place.x + way.x * kAnchorSize * 0.35f, place.y + way.y * kAnchorSize };
            draw->AddTriangleFilled( place, along, down, color );
            draw->AddTriangle( place, along, down, IM_COL32_BLACK );
        } };

        const auto size{ GetParentSize( canvas, element ) };
        const auto toCanvas{ GetParentTransform( canvas, element ) };
        const auto low{ size * transform.mAnchorMin };
        const auto high{ size * transform.mAnchorMax };
        drawMark( ToScreen( TransformPoint( toCanvas, low ) ), { -1.0f, -1.0f } );
        drawMark( ToScreen( TransformPoint( toCanvas, { high.x, low.y } ) ), { 1.0f, -1.0f } );
        drawMark( ToScreen( TransformPoint( toCanvas, high ) ), { 1.0f, 1.0f } );
        drawMark( ToScreen( TransformPoint( toCanvas, { low.x, high.y } ) ), { -1.0f, 1.0f } );
    }

    // =================================================
    // Places

    auto CanvasEditorPanel::ToScreen( const float2 &place ) const -> ImVec2 {
        const auto offset{ ( place - mRootSize * 0.5f ) * mZoom + mPan };
        return { mCorner.x + mSize.x * 0.5f + offset.x, mCorner.y + mSize.y * 0.5f + offset.y };
    }

    auto CanvasEditorPanel::ToCanvas( const ImVec2 &place ) const -> float2 {
        const float2 offset{ place.x - mCorner.x - mSize.x * 0.5f, place.y - mCorner.y - mSize.y * 0.5f };
        return ( offset - mPan ) / mZoom + mRootSize * 0.5f;
    }

    auto CanvasEditorPanel::FindLayout( const Canvas &canvas, const CanvasElementId id ) const -> const CanvasResolvedElement * {
        const auto commands{ canvas.GetCommands() };
        const auto *found{ eastl::find_if( mElements.begin(), mElements.end(), [&]( const CanvasResolvedElement &element ) {
            return element.mCommandIndex < commands.size() && commands[element.mCommandIndex].mId == id;
        } ) };
        return found == mElements.end() ? nullptr : found;
    }

    auto CanvasEditorPanel::IsAt( const Canvas &canvas, const CanvasResolvedElement &element, const float2 &place ) const -> bool {
        const auto &command{ canvas.GetCommands()[element.mCommandIndex] };

        if ( command.mType == CanvasCommandType::eLine ) {
            const auto reach{ glm::max( command.mThickness * 0.5f, kLineReach / mZoom ) };
            return GetDistance( place, TransformPoint( element.mLocalToCanvas, command.mStart ), TransformPoint( element.mLocalToCanvas, command.mEnd ) ) <= reach;
        }

        if ( !IsInvertible( element.mLocalToCanvas ) ) {
            return false;
        }

        const auto local{ TransformPoint( glm::inverse( element.mLocalToCanvas ), place ) };
        return local.x >= 0.0f && local.y >= 0.0f && local.x <= element.mRect.mSize.x && local.y <= element.mRect.mSize.y;
    }

    // The one in front, which is the last.
    auto CanvasEditorPanel::FindElementAt( const Canvas &canvas, const float2 &place ) const -> CanvasElementId {
        for ( auto index{ mElements.size() }; index-- > 0; ) {
            if ( mElements[index].mVisible && IsAt( canvas, mElements[index], place ) ) {
                return canvas.GetCommands()[mElements[index].mCommandIndex].mId;
            }
        }

        return renderer::kInvalidCanvasElement;
    }

    auto CanvasEditorPanel::GetRotationHandle( const CanvasResolvedElement &element ) const -> ImVec2 {
        const auto top{ ToScreen( TransformPoint( element.mLocalToCanvas, element.mRect.mSize * kHandles[1] ) ) };
        const auto up{ TransformDirection( element.mLocalToCanvas, { 0.0f, -1.0f } ) };
        const auto length{ glm::length( up ) };
        const auto way{ length > 0.0f ? up / length : float2{ 0.0f, -1.0f } };
        return { top.x + way.x * kRotationDistance, top.y + way.y * kRotationDistance };
    }

    auto CanvasEditorPanel::FindHandle( const Canvas &canvas ) const -> eastl::optional<eastl::pair<GestureType, i32>> {
        const auto *element{ canvas.FindElement( mState->mCanvasElement ) };
        const auto *layout{ FindLayout( canvas, mState->mCanvasElement ) };

        if ( !element || !layout ) {
            return eastl::nullopt;
        }

        const auto mouse{ ImGui::GetMousePos() };
        const auto isAt{ [&mouse]( const ImVec2 &place ) {
            return glm::distance( float2{ mouse.x, mouse.y }, float2{ place.x, place.y } ) <= kHandleReach;
        } };
        const auto getPlace{ [&]( const float2 &place ) { return ToScreen( TransformPoint( layout->mLocalToCanvas, place ) ); } };

        if ( element->mType == CanvasCommandType::eLine ) {
            if ( isAt( getPlace( element->mStart ) ) ) {
                return eastl::pair{ GestureType::eLinePoint, 0 };
            }

            return isAt( getPlace( element->mEnd ) ) ? eastl::optional{ eastl::pair{ GestureType::eLinePoint, 1 } } : eastl::nullopt;
        }

        for ( i32 index{}; index < static_cast<i32>( kHandles.size() ); ++index ) {
            if ( isAt( getPlace( layout->mRect.mSize * kHandles[static_cast<usize>( index )] ) ) ) {
                return eastl::pair{ GestureType::eResize, index };
            }
        }

        if ( isAt( GetRotationHandle( *layout ) ) ) {
            return eastl::pair{ GestureType::eRotate, 0 };
        }

        if ( element->mTransform.mLayoutMode != CanvasLayoutMode::eNone ) {
            const auto size{ GetParentSize( canvas, *element ) };
            const auto toCanvas{ GetParentTransform( canvas, *element ) };

            if ( isAt( ToScreen( TransformPoint( toCanvas, size * element->mTransform.mAnchorMin ) ) ) ) {
                return eastl::pair{ GestureType::eAnchors, 0 };
            }

            if ( isAt( ToScreen( TransformPoint( toCanvas, size * element->mTransform.mAnchorMax ) ) ) ) {
                return eastl::pair{ GestureType::eAnchors, 1 };
            }
        }

        return eastl::nullopt;
    }

    auto CanvasEditorPanel::GetParentSize( const Canvas &canvas, const CanvasCommand &element ) const -> float2 {
        const auto *parent{ FindLayout( canvas, element.mParentId ) };
        return parent ? parent->mRect.mSize : mRootSize;
    }

    auto CanvasEditorPanel::GetParentTransform( const Canvas &canvas, const CanvasCommand &element ) const -> float4x4 {
        const auto *parent{ FindLayout( canvas, element.mParentId ) };
        return parent ? parent->mLocalToCanvas : float4x4{ 1.0f };
    }
}// namespace mikoto::editor
