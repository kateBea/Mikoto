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
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Application/CanvasTools.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>

#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/ImGuiWidget.hh>

#include <Platform/InputActions.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;
    using renderer::Canvas;
    using renderer::CanvasCommand;
    using renderer::CanvasCommandType;
    using renderer::CanvasElementId;
    using renderer::CanvasLayoutMode;
    using renderer::CanvasRectTransform;

    static constexpr eastl::array<CanvasElementLook, 11> kLooks{ {
        { ICON_MD_RECTANGLE, "inspector_panel" },
        { ICON_MD_CROP_LANDSCAPE, "inspector_rectangle_outline" },
        { ICON_MD_IMAGE, "inspector_image" },
        { ICON_MD_TEXT_FIELDS, "inspector_text" },
        { ICON_MD_REMOVE, "inspector_line" },
        { ICON_MD_TOUCH_APP, "inspector_button" },
        { ICON_MD_TOGGLE_ON, "inspector_toggle" },
        { ICON_MD_TUNE, "inspector_slider" },
        { ICON_MD_ARROW_DROP_DOWN_CIRCLE, "inspector_dropdown" },
        { ICON_MD_LIST, "inspector_list" },
        { ICON_MDI_GAMEPAD_CIRCLE_OUTLINE, "canvas_stick" },
    } };

    // What a new element starts with, in canvas pixels.
    static constexpr float2 kFirstSize{ 240.0f, 64.0f };
    static constexpr f32 kDropdownHeight{ 48.0f };
    static constexpr f32 kListHeight{ 160.0f };
    static constexpr f32 kStickSize{ 260.0f };
    static constexpr float2 kStickInset{ 60.0f, -60.0f };
    static constexpr float4 kStickColor{ 1.0f, 1.0f, 1.0f, 0.55f };
    static constexpr f32 kFirstThickness{ 2.0f };
    static constexpr f32 kFirstRounding{ 6.0f };
    static constexpr float2 kCopyOffset{ 16.0f, 16.0f };

    auto GetCanvasElementLook( const CanvasCommandType type ) -> CanvasElementLook {
        return kLooks[static_cast<usize>( type )];
    }

    auto GetCanvasElementName( const CanvasCommand &element ) -> eastl::string {
        return element.mName.empty() ? MKT_LOC( GetCanvasElementLook( element.mType ).mNameKey ) : element.mName;
    }

    auto AddCanvasElement( Canvas &canvas, const CanvasCommandType type, const CanvasElementId parent, const float2 &position ) -> CanvasElementId {
        const auto &name{ MKT_LOC( GetCanvasElementLook( type ).mNameKey ) };
        CanvasCommand element{};
        element.mType = type;
        element.mName = name;
        element.mTransform.mAnchoredPosition = position;
        element.mTransform.mSizeDelta = kFirstSize;
        element.mColor = { 0.25f, 0.45f, 0.8f, 1.0f };
        element.mEnd = { kFirstSize.x, 0.0f };
        element.mThickness = kFirstThickness;
        element.mRounding = kFirstRounding;

        if ( type == CanvasCommandType::eText || type == CanvasCommandType::eSprite ) {
            element.mColor = { 1.0f, 1.0f, 1.0f, 1.0f };
        }

        if ( type == CanvasCommandType::eText || IsCanvasControl( type ) ) {
            element.mText = name;
        }

        // A choice starts with three options to rename.
        if ( type == CanvasCommandType::eDropdown || type == CanvasCommandType::eList ) {
            element.mText = "Option 1\nOption 2\nOption 3";
            element.mTransform.mSizeDelta.y = type == CanvasCommandType::eList ? kListHeight : kDropdownHeight;
        }

        // Under the left thumb.
        if ( type == CanvasCommandType::eStick ) {
            element.mColor = renderer::rhi::Color{ kStickColor };
            element.mGamepadControl = static_cast<i32>( renderer::CanvasStickSide::eLeft );
            element.mTransform = {
                .mAnchorMin = { 0.0f, 1.0f },
                .mAnchorMax = { 0.0f, 1.0f },
                .mPivot = { 0.0f, 1.0f },
                .mAnchoredPosition = kStickInset,
                .mSizeDelta = float2{ kStickSize },
                .mLayoutMode = CanvasLayoutMode::eAnchored,
            };
        }

        return canvas.AddElement( eastl::move( element ), parent );
    }

    auto DrawCanvasTouchRows( CanvasCommand &element ) -> void {
        const bool isStick{ element.mType == CanvasCommandType::eStick };

        if ( !isStick && element.mType != CanvasCommandType::eButton ) {
            return;
        }

        const eastl::array<cstr, 2> sides{ MKT_LOC( "canvas_stick_left" ).c_str(), MKT_LOC( "canvas_stick_right" ).c_str() };
        const auto choices{ isStick ? eastl::span<const cstr>{ sides } : platform::GetGamepadButtonNames() };
        const auto &nothing{ MKT_LOC( "canvas_gamepad_nothing" ) };
        const auto picked{ element.mGamepadControl };
        const bool isKnown{ picked >= 0 && static_cast<usize>( picked ) < choices.size() };

        if ( imgui::widget::BeginDropdown( PropertyLabel( MKT_LOC( "canvas_gamepad_control" ) ).c_str(), isKnown ? choices[picked] : nothing.c_str() ) ) {
            if ( ImGui::Selectable( nothing.c_str(), !isKnown ) ) {
                element.mGamepadControl = renderer::kNoGamepadControl;
            }

            for ( usize index{}; index < choices.size(); ++index ) {
                if ( ImGui::Selectable( choices[index], picked == static_cast<i32>( index ) ) ) {
                    element.mGamepadControl = static_cast<i32>( index );
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "canvas_gamepad_control_help" ).c_str() );
        ( void )DrawSwitchProperty( MKT_LOC( "canvas_only_touch" ), element.mIsForTouch );
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "canvas_only_touch_help" ).c_str() );
    }

    auto DrawAddCanvasElementMenu( Canvas &canvas, const CanvasElementId parent, const float2 &position ) -> CanvasElementId {
        CanvasElementId added{};

        for ( usize type{}; type < kLooks.size(); ++type ) {
            const auto &look{ kLooks[type] };

            if ( imgui::widget::MenuItem( string::Format( "{}  {}###{}", look.mIcon, MKT_LOC( look.mNameKey ), type ).c_str() ) ) {
                added = AddCanvasElement( canvas, static_cast<CanvasCommandType>( type ), parent, position );
            }
        }

        return added;
    }

    static auto GetChildren( const Canvas &canvas, const CanvasElementId parent ) -> eastl::vector<CanvasElementId> {
        eastl::vector<CanvasElementId> children{};

        for ( const auto &element: canvas.GetCommands() ) {
            if ( element.mParentId == parent ) {
                children.push_back( element.mId );
            }
        }

        return children;
    }

    static auto CopyInto( Canvas &canvas, const CanvasElementId id, const CanvasElementId parent, const float2 &offset ) -> CanvasElementId {
        const auto *source{ canvas.FindElement( id ) };

        if ( !source ) {
            return renderer::kInvalidCanvasElement;
        }

        auto copy{ *source };
        copy.mId = renderer::kInvalidCanvasElement;
        auto &transform{ copy.mTransform };

        if ( transform.mLayoutMode == CanvasLayoutMode::eStretched ) {
            transform.mEdges.mLeft += offset.x;
            transform.mEdges.mRight -= offset.x;
            transform.mEdges.mTop += offset.y;
            transform.mEdges.mBottom -= offset.y;
        }
        else {
            transform.mAnchoredPosition += offset;
        }

        const auto children{ GetChildren( canvas, id ) };
        const auto added{ canvas.AddElement( eastl::move( copy ), parent ) };

        for ( const auto child: children ) {
            CopyInto( canvas, child, added, {} );
        }

        return added;
    }

    auto DuplicateCanvasElement( Canvas &canvas, const CanvasElementId id ) -> CanvasElementId {
        const auto *source{ canvas.FindElement( id ) };
        return source ? CopyInto( canvas, id, source->mParentId, kCopyOffset ) : renderer::kInvalidCanvasElement;
    }

    auto PlaceCanvasElement( Canvas &canvas, const CanvasElementId id, const CanvasElementId parent, const CanvasElementId next ) -> void {
        if ( id == next || !canvas.SetParent( id, parent ) ) {
            return;
        }

        const auto getPlace{ []( const eastl::vector<CanvasElementId> &siblings, const CanvasElementId element ) {
            return static_cast<i32>( eastl::find( siblings.begin(), siblings.end(), element ) - siblings.begin() );
        } };

        const auto siblings{ GetChildren( canvas, parent ) };
        const auto place{ getPlace( siblings, id ) };
        auto wanted{ next ? getPlace( siblings, next ) : static_cast<i32>( siblings.size() ) };

        // Those behind it move up when it leaves its place.
        wanted -= wanted > place ? 1 : 0;

        for ( auto step{ place }; step != wanted; step += wanted > place ? 1 : -1 ) {
            canvas.MoveElement( id, wanted > place ? 1 : -1 );
        }
    }

    auto SetCanvasRectangle( CanvasRectTransform &transform, const renderer::CanvasRect &rectangle, const float2 &parentSize ) -> void {
        const auto low{ parentSize * transform.mAnchorMin };
        const auto high{ parentSize * transform.mAnchorMax };

        switch ( transform.mLayoutMode ) {
            case CanvasLayoutMode::eStretched:
                transform.mEdges = {
                    .mLeft = rectangle.mPosition.x - low.x,
                    .mTop = rectangle.mPosition.y - low.y,
                    .mRight = high.x - rectangle.mPosition.x - rectangle.mSize.x,
                    .mBottom = high.y - rectangle.mPosition.y - rectangle.mSize.y,
                };
                break;
            case CanvasLayoutMode::eAnchored:
                transform.mSizeDelta = rectangle.mSize - ( high - low );
                transform.mAnchoredPosition = rectangle.mPosition + rectangle.mSize * transform.mPivot - glm::mix( low, high, transform.mPivot );
                break;
            default:
                transform.mAnchoredPosition = rectangle.mPosition;
                transform.mSizeDelta = rectangle.mSize;
                break;
        }
    }

    auto SetCanvasAnchors( CanvasRectTransform &transform, const float2 &low, const float2 &high, const float2 &parentSize ) -> void {
        const auto rectangle{ transform.Resolve( parentSize ) };
        const bool isStretched{ high.x > low.x && high.y > low.y };
        transform.mAnchorMin = low;
        transform.mAnchorMax = glm::max( low, high );
        transform.mLayoutMode = isStretched ? CanvasLayoutMode::eStretched : CanvasLayoutMode::eAnchored;
        SetCanvasRectangle( transform, rectangle, parentSize );
    }

    auto CreateCanvas( EditorState &state ) -> scene::Actor * {
        auto *actor{ state.mActiveScene ? state.mActiveScene->CreateActor( MKT_LOC( "component_menu_canvas" ) ) : nullptr };

        if ( actor ) {
            actor->AddComponent<scene::CanvasComponent>();
            RecordCreatedActor( state, *actor );
            state.SelectEntity( actor );
        }

        return actor;
    }

    auto SelectCanvasElement( EditorState &state, const CanvasElementId id ) -> void {
        // Selecting the actor picks no element of its own, so the element comes after it.
        if ( auto *canvas{ state.GetCurrentCanvas() }; canvas && state.mSelectedEntity != canvas ) {
            state.SelectEntity( canvas );
        }

        state.mCanvasElement = id;
    }
}// namespace mikoto::editor
