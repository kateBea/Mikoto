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

#include <span>

#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/FontFactory.hh>

#include <Core/Profiler.hh>

#include <Renderer/Gui/CanvasPainter.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr cstr kDefaultFont{ "Resources/Fonts/Open_Sans/static/OpenSans-Regular.ttf" };

    // Option text starts this many canvas pixels in from the left of its row.
    static constexpr f32 kControlPadding{ 12.0f };

    // The arrow square of a dropdown is its colour at this brightness.
    static constexpr f32 kShadeScale{ 0.7f };
    static constexpr float3 kWellColor{ 0.11f, 0.12f, 0.14f };

    // What sliders and switched-off toggles are filled with.
    static constexpr float3 kTrackColor{ 0.18f, 0.18f, 0.18f };
    static constexpr f32 kDisabledOpacity{ 0.45f };
    static constexpr float3 kLabelColor{ 1.0f, 1.0f, 1.0f };
    static constexpr float4 kChosenColor{ 1.0f, 0.82f, 0.45f, 1.0f };

    static constexpr float4 kFocusColor{ 1.0f, 0.8f, 0.25f, 1.0f };
    static constexpr f32 kFocusStroke{ 2.0f };

    static constexpr f32 kPressedShade{ 0.75f };
    static constexpr f32 kHoveredLight{ 0.18f };

    static constexpr f32 kStickKnobShare{ 0.45f };
    static constexpr f32 kStickPlateOpacity{ 0.4f };

    static constexpr f32 kKnobWidth{ 8.0f };
    static constexpr f32 kKnobRounding{ 3.0f };

    // Open Sans has no arrow glyphs; a caret and a v read as up and down at label sizes.
    static constexpr eastl::string_view kArrowDown{ "v" };
    static constexpr eastl::string_view kArrowUp{ "^" };

    static auto ToVector( const rhi::Color &color ) -> float4 {
        return { color.mR, color.mG, color.mB, color.mA };
    }

    // Feedback changes RGB only: a translucent widget keeps its authored coverage
    // while it answers the pointer.
    static auto GetShownColor( const CanvasCommand &command, const bool isEnabled ) -> float4 {
        const auto color{ ToVector( command.mColor ) };

        if ( !isEnabled || !command.mInteractable ) {
            return color;
        }

        if ( command.mPressed ) {
            return float4{ float3{ color } * kPressedShade, color.a };
        }

        return command.mHovered ? float4{ glm::mix( float3{ color }, float3{ 1.0f }, kHoveredLight ), color.a } : color;
    }

    auto CanvasPainter::Paint( ICanvasSink &sink, const Canvas &canvas, const float4x4 &projection, const float2 &rootSize, const PictureFinder &findPicture ) -> void {
        MKT_BEGIN_PROFILER();

        // Drawing and input share the same hierarchy and transforms. Child
        // anchors are relative to their parent, not the full viewport.
        const auto commands{ canvas.GetCommands() };
        const CanvasResolvedElement *open{};

        const auto getPicture{ [&]( const CanvasCommand &command ) {
            return command.mPictureActor == 0 ? command.GetTexture() : findPicture ? findPicture( command.mPictureActor ) : rhi::TextureHandle{};
        } };

        const auto makeWidget{ [&]( const CanvasResolvedElement &element ) -> Widget {
            const auto &command{ commands[element.mCommandIndex] };

            return {
                .mSink = sink,
                .mCommand = command,
                .mRect = element.mRect,
                .mTransform = projection * element.mLocalToCanvas,
                .mColor = GetShownColor( command, element.mEnabled ),
                .mOpacity = element.mEnabled ? 1.0f : kDisabledOpacity,
                .mPicture = command.mType == CanvasCommandType::eSprite ? getPicture( command ) : rhi::TextureHandle{},
            };
        } };

        for ( const auto &element: canvas.GetResolvedElements( rootSize ) ) {
            if ( !element.mVisible ) {
                continue;
            }

            const auto widget{ makeWidget( element ) };
            const auto &command{ widget.mCommand };
            PaintWidget( widget );

            // Mouse press/hover feedback does not need a persistent focus ring.
            if ( canvas.HasNavigationFocus() && command.mFocused && element.mEnabled && command.mInteractable ) {
                AddBox( widget, widget.mRect, kFocusColor, command.mRounding, kFocusStroke );
            }

            if ( command.mType == CanvasCommandType::eText ) {
                AddText( widget, command.mText, widget.mRect, TextPlacement::eTopLeft, widget.mColor );
            }
            else if ( command.mType >= CanvasCommandType::eButton && command.mType <= CanvasCommandType::eSlider ) {
                AddText( widget, command.mText, widget.mRect, TextPlacement::eCentred, float4{ kLabelColor, widget.mColor.a } );
            }

            if ( command.mExpanded ) {
                open = &element;
            }
        }

        // An open dropdown's list draws last, over the canvas's other widgets.
        if ( open ) {
            PaintOptions( makeWidget( *open ) );
        }
    }

    auto CanvasPainter::PaintWidget( const Widget &widget ) -> void {
        const auto &[sink, command, rect, transform, color, opacity, picture]{ widget };

        switch ( command.mType ) {
            case CanvasCommandType::eQuad:
            case CanvasCommandType::eButton:
                AddBox( widget, rect, color, command.mRounding );
                break;
            case CanvasCommandType::eRect:
                AddBox( widget, rect, color, command.mRounding, command.mThickness );
                break;
            case CanvasCommandType::eSprite:
                if ( picture ) {
                    AddPicture( widget, picture );
                }

                break;
            case CanvasCommandType::eLine:
                PaintLine( widget );
                break;
            case CanvasCommandType::eToggle:
                AddBox( widget, rect, command.mValue > 0.5f ? color : float4{ kTrackColor, color.a }, command.mRounding );
                break;
            case CanvasCommandType::eSlider:
                PaintSlider( widget );
                break;
            case CanvasCommandType::eDropdown:
                PaintDropdown( widget );
                break;
            case CanvasCommandType::eList:
                PaintList( widget );
                break;
            case CanvasCommandType::eStick:
                PaintStick( widget );
                break;
            default:
                break;
        }
    }

    auto CanvasPainter::PaintLine( const Widget &widget ) const -> void {
        const auto &command{ widget.mCommand };
        const auto delta{ command.mEnd - command.mStart };
        const auto length{ glm::length( delta ) };

        if ( length <= 0.0f || command.mThickness <= 0.0f ) {
            return;
        }

        const auto normal{ float2{ -delta.y, delta.x } / length * command.mThickness * 0.5f };
        const float2 points[]{ command.mStart - normal, command.mEnd - normal, command.mEnd + normal, command.mStart + normal };
        CanvasQuad quad{};

        for ( i32 index{}; index < 4; ++index ) {
            quad.mPositions[index] = widget.mTransform * float4{ points[index], 0.0f, 1.0f };
        }

        quad.mColor = float4{ float3{ widget.mColor }, widget.mColor.a * widget.mOpacity };
        quad.mSize = { length, command.mThickness };
        widget.mSink.AddQuad( quad, {} );
    }

    auto CanvasPainter::PaintSlider( const Widget &widget ) const -> void {
        const auto &rect{ widget.mRect };
        const auto &color{ widget.mColor };
        const auto value{ glm::clamp( widget.mCommand.mValue, 0.0f, 1.0f ) };
        AddBox( widget, rect, float4{ kTrackColor, color.a } );
        AddBox( widget, { rect.mPosition, { rect.mSize.x * value, rect.mSize.y } }, color );

        // Soften the handle corners while keeping the drag area and travel.
        const auto width{ glm::min( kKnobWidth, rect.mSize.x ) };
        const auto rounding{ glm::min( kKnobRounding, glm::min( width, rect.mSize.y ) * 0.5f ) };
        AddBox( widget, { { value * glm::max( 0.0f, rect.mSize.x - width ), 0.0f }, { width, rect.mSize.y } }, float4{ 1.0f, 1.0f, 1.0f, color.a }, rounding );
    }

    // A round plate with a knob where the thumb pushes it.
    auto CanvasPainter::PaintStick( const Widget &widget ) const -> void {
        const auto &rect{ widget.mRect };
        const auto &color{ widget.mColor };
        const auto radius{ glm::min( rect.mSize.x, rect.mSize.y ) * 0.5f };
        const auto middle{ rect.mPosition + rect.mSize * 0.5f };
        const auto knob{ radius * kStickKnobShare };
        const auto place{ middle + widget.mCommand.mStick * ( radius - knob ) };

        const auto addDisc{ [&]( const float2 &center, const f32 size, const float4 &filled ) {
            AddBox( widget, { center - size, float2{ size * 2.0f } }, filled, size );
        } };

        addDisc( middle, radius, float4{ float3{ color }, color.a * kStickPlateOpacity } );
        addDisc( place, knob, color );
    }

    // The box, the chosen option, and a darker square with an arrow at the right.
    auto CanvasPainter::PaintDropdown( const Widget &widget ) -> void {
        const auto &[sink, command, rect, transform, color, opacity, picture]{ widget };
        const auto arrowWidth{ glm::min( rect.mSize.y, rect.mSize.x * 0.5f ) };
        const CanvasRect arrow{ { rect.mPosition.x + rect.mSize.x - arrowWidth, rect.mPosition.y }, { arrowWidth, rect.mSize.y } };
        const float4 textColor{ kLabelColor, color.a };

        AddBox( widget, rect, color, command.mRounding );
        AddBox( widget, arrow, float4{ float3{ color } * kShadeScale, color.a }, command.mRounding );
        AddText( widget, command.GetOption( command.mSelected ), { rect.mPosition, { rect.mSize.x - arrowWidth, rect.mSize.y } }, TextPlacement::eLeft, textColor );
        AddText( widget, command.mExpanded ? kArrowUp : kArrowDown, arrow, TextPlacement::eCentred, textColor );
    }

    // A dark well with one row per visible option; the chosen one is filled.
    auto CanvasPainter::PaintList( const Widget &widget ) -> void {
        const auto &[sink, command, rect, transform, color, opacity, picture]{ widget };
        const auto rowHeight{ command.GetRowHeight() };
        const auto rows{ glm::min( command.GetVisibleRows( rect.mSize.y ), command.GetOptionCount() - command.mScroll ) };
        AddBox( widget, rect, float4{ kWellColor, color.a }, command.mRounding );

        for ( i32 row{}; row < rows; ++row ) {
            const auto option{ command.mScroll + row };
            const CanvasRect line{ { rect.mPosition.x, rect.mPosition.y + static_cast<f32>( row ) * rowHeight }, { rect.mSize.x, rowHeight } };

            if ( option == command.mSelected ) {
                AddBox( widget, line, color, command.mRounding );
            }

            AddText( widget, command.GetOption( option ), line, TextPlacement::eLeft, float4{ kLabelColor, color.a } );
        }
    }

    auto CanvasPainter::PaintOptions( const Widget &widget ) -> void {
        const auto &command{ widget.mCommand };
        const auto &rect{ widget.mRect };
        const auto rowHeight{ command.GetRowHeight() };
        const auto options{ command.GetOptionCount() };
        const float2 origin{ rect.mPosition.x, rect.mPosition.y + rect.mSize.y };
        AddBox( widget, { origin, { rect.mSize.x, rowHeight * static_cast<f32>( options ) } }, float4{ kWellColor, 1.0f }, command.mRounding );

        for ( i32 option{}; option < options; ++option ) {
            const CanvasRect line{ { origin.x, origin.y + static_cast<f32>( option ) * rowHeight }, { rect.mSize.x, rowHeight } };

            if ( option == command.mHighlighted ) {
                const auto color{ ToVector( command.mColor ) };
                AddBox( widget, line, color.a > 0.0f ? float4{ float3{ color }, 1.0f } : float4{ 1.0f } );
            }

            AddText( widget, command.GetOption( option ), line, TextPlacement::eLeft, option == command.mSelected ? kChosenColor : float4{ kLabelColor, 1.0f } );
        }
    }

    auto CanvasPainter::AddBox( const Widget &widget, const CanvasRect &box, float4 color, const f32 rounding, const f32 stroke ) -> void {
        if ( box.mSize.x <= 0.0f || box.mSize.y <= 0.0f ) {
            return;
        }

        color.a *= widget.mOpacity;
        auto quad{ MakeCanvasRectangle( widget.mTransform, box, color ) };
        quad.mRounding = rounding;
        quad.mStroke = stroke;
        widget.mSink.AddQuad( quad, {} );
    }

    auto CanvasPainter::AddPicture( const Widget &widget, const rhi::TextureHandle &picture ) -> void {
        const auto &rect{ widget.mRect };

        if ( rect.mSize.x <= 0.0f || rect.mSize.y <= 0.0f ) {
            return;
        }

        auto quad{ MakeCanvasRectangle( widget.mTransform, rect, float4{ float3{ widget.mColor }, widget.mColor.a * widget.mOpacity } ) };
        quad.mRounding = widget.mCommand.mRounding;
        quad.mKind = widget.mCommand.mIsPixelArt ? CanvasQuadKind::ePixelSprite : CanvasQuadKind::eSprite;
        widget.mSink.AddQuad( quad, picture );
    }

    auto CanvasPainter::AddText( const Widget &widget, const eastl::string_view text, const CanvasRect &box, const TextPlacement placement, float4 color ) -> void {
        if ( text.empty() ) {
            return;
        }

        const auto &command{ widget.mCommand };

        if ( command.mFont.IsEmpty() && mDefaultFont.IsEmpty() ) {
            mDefaultFont = asset::AssetRegistryService::Get()->LoadNow<asset::Font>( filesystem::Path{ kDefaultFont } ).GetResource();
        }

        auto font{ command.mFont.IsEmpty() ? mDefaultFont : command.mFont };

        if ( font.IsEmpty() ) {
            return;
        }

        eastl::vector<u32> points{};
        text::ForEachUtf8CodePoint( text, [&points]( const u32 point ) {
            points.push_back( point );
        } );

        asset::FontFactory::Get()->EnsureGlyphs( *font, { points.data(), points.size() } );

        const auto layout{ text::LayoutText( *font, std::span<const u32>{ points.data(), points.size() },
            { command.mFontSize, 0, 1, text::Alignment::eLeft, true }, widget.mSink.GetFreeCount() ) };
        const auto extent{ layout.mMaximum - layout.mMinimum };
        auto origin{ box.mPosition };

        if ( placement == TextPlacement::eCentred ) {
            origin += ( box.mSize - extent ) * 0.5f - layout.mMinimum;
        }
        else if ( placement == TextPlacement::eLeft ) {
            origin += float2{ kControlPadding, ( box.mSize.y - extent.y ) * 0.5f } - layout.mMinimum;
        }

        color.a *= widget.mOpacity;

        // Canvases give the outline in pixels, as they do the font size.
        widget.mSink.AddText( CanvasText{
            .mFont = font.GetPtr(),
            .mLayout = &layout,
            .mTransform = widget.mTransform * glm::translate( float4x4{ 1.0f }, float3{ origin, 0.0f } ),
            .mSize = command.mFontSize,
            .mStyle = {
                .mColor = color,
                .mOutlineColor = command.mOutlineColor,
                .mOutlineWidth = command.mFontSize > 0.0f ? command.mOutlineWidth / command.mFontSize : 0.0f,
            },
        } );
    }
}// namespace mikoto::renderer
