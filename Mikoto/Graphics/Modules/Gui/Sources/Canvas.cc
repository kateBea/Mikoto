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

#include <cmath>
#include <limits>
#include <span>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/packing.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/vector.h>

#include <Assets/AssetRegistryService.hh>
#include <Assets/FontFactory.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Graphics/Modules/Gui/Canvas.hh>

#include <Text/TextLayout.hh>
#include <Text/Utility.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace core;

    // =================================================
    // Text on a canvas
    // =================================================

    struct LetterLook {
        CanvasQuadKind mKind{ CanvasQuadKind::eGlyph };
        float4 mColor{};
        float2 mOffset{};// in ems, y down
        f32 mGrowth{};   // how far beyond the letter it draws, in ems
        f32 mInner{};    // a soft edge's reach into the letter
        u32 mRecord{};   // the text's record, for the letters themselves
    };

    auto MakeCanvasRectangle( const float4x4 &transform, const CanvasRect &rectangle, const float4 &color ) -> CanvasQuad {
        const auto &[position, size]{ rectangle };
        CanvasQuad quad{};
        quad.mPositions[0] = transform * float4{ position, 0.0f, 1.0f };
        quad.mPositions[1] = transform * float4{ position.x + size.x, position.y, 0.0f, 1.0f };
        quad.mPositions[2] = transform * float4{ position + size, 0.0f, 1.0f };
        quad.mPositions[3] = transform * float4{ position.x, position.y + size.y, 0.0f, 1.0f };
        quad.mSize = size;
        quad.mColor = color;
        return quad;
    }

    static auto AddLetters( const CanvasText &text, const CanvasTextSink &sink, const LetterLook &look ) -> void {
        const auto pages{ text.mFont->GetPages() };
        const auto &style{ text.mStyle };
        const bool isSoft{ look.mKind == CanvasQuadKind::eSoftGlyph };
        const auto growth{ look.mGrowth * text.mSize };
        const auto offset{ look.mOffset * text.mSize * float2{ 1.0f, text.mIsYDown ? 1.0f : -1.0f } };
        const auto record{ look.mRecord << kCanvasRecordShift };

        // The outline fades with the letters too.
        const auto outline{ glm::packUnorm4x8( float4{ float3{ style.mOutlineColor }, style.mOutlineColor.a * style.mColor.a } ) };

        for ( const auto &letter: text.mLayout->mGlyphs ) {
            const auto *glyph{ text.mFont->FindGlyph( letter.mKey ) };

            if ( !glyph || glyph->mPage >= pages.size() ) {
                continue;
            }

            const auto &page{ pages[glyph->mPage] };

            // An emoji is a picture: it has no outline to soften or draw around.
            if ( glyph->mImageType == GlyphImageType::eColor ) {
                if ( isSoft || !page.mColor ) {
                    continue;
                }

                const auto &image{ glyph->mImageBounds };
                auto quad{ MakeCanvasRectangle( text.mTransform, { letter.mPosition, letter.mSize }, look.mColor ) };
                quad.mUV = text.mIsYDown ? float4{ image.x, image.w, image.z, image.y } : image;
                quad.mKind = CanvasQuadKind::eColorGlyph;

                if ( !sink( quad, page, *glyph ) ) {
                    return;
                }

                continue;
            }

            if ( !page.mCurves || glyph->mStrokeCount == 0 ) {
                continue;
            }

            auto quad{ MakeCanvasRectangle( text.mTransform, { letter.mPosition + offset - growth, letter.mSize + 2.0f * growth }, look.mColor ) };
            const auto bounds{ glyph->mBounds + float4{ -look.mGrowth, -look.mGrowth, look.mGrowth, look.mGrowth } };
            quad.mUV = text.mIsYDown ? float4{ bounds.x, bounds.w, bounds.z, bounds.y } : bounds;
            quad.mKind = static_cast<CanvasQuadKind>( static_cast<u32>( look.mKind ) | record );
            quad.mStroke = isSoft ? look.mGrowth : 0.0f;
            quad.mBlur = look.mInner;
            quad.mRounding = isSoft ? 0.0f : look.mGrowth;
            quad.mTexture = outline;

            if ( !sink( quad, page, *glyph ) ) {
                return;
            }
        }
    }

    auto AddTextQuads( const CanvasText &text, const CanvasTextSink &sink ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &style{ text.mStyle };
        const auto opacity{ style.mColor.a };

        // What lies behind the letters fades with them.
        const auto fade{ [opacity]( const float4 &color ) {
            return float4{ float3{ color }, color.a * opacity };
        } };

        if ( style.mShadowColor.a > 0.0f ) {
            AddLetters( text, sink, {
                .mKind = style.mShadowBlur > 0.0f ? CanvasQuadKind::eSoftGlyph : CanvasQuadKind::eGlyph,
                .mColor = fade( style.mShadowColor ),
                .mOffset = style.mShadowOffset,
                .mGrowth = style.mShadowBlur,
                .mInner = style.mShadowBlur,
            } );
        }

        if ( style.mGlowColor.a > 0.0f && style.mGlowRadius > 0.0f ) {
            AddLetters( text, sink, {
                .mKind = CanvasQuadKind::eSoftGlyph,
                .mColor = fade( style.mGlowColor ),
                .mGrowth = style.mGlowRadius,
            } );
        }

        AddLetters( text, sink, {
            .mKind = CanvasQuadKind::eGlyph,
            .mColor = style.mColor,
            .mGrowth = style.mOutlineWidth,
            .mRecord = text.mRecord,
        } );
    }

    // =================================================
    // Painting
    // =================================================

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

    // =================================================
    // The canvas
    // =================================================

    static constexpr core::usize kMissing{ ~core::usize{} };

    // A dropdown's or list's row is this many times the font size: the text plus some air.
    static constexpr core::f32 kRowHeightScale{ 1.6f };
    // One arrow press or stick push moves a slider by this much of its range.
    static constexpr core::f32 kSliderStep{ 0.05f };
    // Directional focus scores a candidate by its distance along the direction plus this much
    // of its distance across it, so the control straight ahead wins over a nearer diagonal one.
    static constexpr core::f32 kCrossDistanceWeight{ 2.0f };
    // Candidates must lie at least this far ahead ( canvas pixels ), not beside the focus.
    static constexpr core::f32 kMinimumAhead{ 1.0f };

    static auto ClearState( CanvasCommand& command ) -> void {
        command.mClicked = false;
        command.mValueChanged = false;
        command.mHovered = false;
        command.mPressed = false;
        command.mFocused = false;
        command.mExpanded = false;
        command.mHighlighted = 0;
        command.mScroll = 0;
        command.mStick = {};
        command.mFinger = 0;
    }

    auto CanvasCommand::GetOptionCount() const -> core::i32 {
        if ( mText.empty() ) {
            return 0;
        }

        // One option per line; a trailing line break adds none.
        const auto breaks{ eastl::count( mText.begin(), mText.end(), '\n' ) };
        return static_cast<core::i32>( breaks ) + ( mText.back() == '\n' ? 0 : 1 );
    }

    auto CanvasCommand::GetOption( core::i32 index ) const -> eastl::string_view {
        const eastl::string_view text{ mText };
        core::usize start{};

        for ( core::i32 line{}; line < index && start <= text.size(); ++line ) {
            const auto end{ text.find( '\n', start ) };

            if ( end == eastl::string_view::npos ) {
                return {};
            }

            start = end + 1;
        }

        if ( index < 0 || start >= text.size() ) {
            return {};
        }

        const auto end{ text.find( '\n', start ) };
        auto option{ text.substr( start, end == eastl::string_view::npos ? eastl::string_view::npos : end - start ) };

        // Text written on Windows keeps its carriage returns out of the option.
        if ( !option.empty() && option.back() == '\r' ) {
            option.remove_suffix( 1 );
        }

        return option;
    }

    auto CanvasCommand::GetRowHeight() const -> core::f32 {
        return glm::max( 1.0f, mFontSize * kRowHeightScale );
    }

    auto CanvasCommand::GetVisibleRows( core::f32 height ) const -> core::i32 {
        return glm::max( 1, static_cast<core::i32>( height / GetRowHeight() ) );
    }

    Canvas::Canvas( const Canvas& other ) {
        *this = other;
    }

    auto Canvas::operator=( const Canvas& other ) -> Canvas& {
        if ( this == &other ) {
            return *this;
        }

        mCommands = other.mCommands;
        mIsOverlay = other.mIsOverlay;
        mReferenceSize = other.mReferenceSize;
        mWorldScale = other.mWorldScale;
        mSortOrder = other.mSortOrder;
        mNextElementId = other.mNextElementId;

        // A runtime scene copy owns new interaction state and must not keep a
        // camera pointer, pending click or capture from its source scene.

        mCamera = nullptr;
        mPressedElement = mFocusedElement = 0;
        mNavigationFocus = false;
        mCancelled = false;
        mIsTouchShown = true;
        mIndexDirty = true;
        mResolvedElements.clear();

        for ( auto& command: mCommands ) {
            ClearState( command );
        }

        return *this;
    }

    auto Canvas::RebuildIndex() const -> void {
        if ( !mIndexDirty ) {
            return;
        }

        mElementIndices.clear();
        // Old scenes and callers using the legacy editable list have no IDs.
        // Assign metadata once; ordinary frame updates reuse the lookup storage.
        for ( const auto& command: mCommands ) {
            if ( command.mId == std::numeric_limits<CanvasElementId>::max() ) {
                MKT_THROW_RUNTIME_ERROR( "Canvas element ID exhausted." );
            }

            mNextElementId = eastl::max( mNextElementId, command.mId + 1 );
        }

        for ( core::usize i{}; i < mCommands.size(); ++i ) {
            auto& id{ mCommands[i].mId };

            if ( !id ) {
                if ( mNextElementId == std::numeric_limits<CanvasElementId>::max() ) {
                    MKT_THROW_RUNTIME_ERROR( "Canvas element ID exhausted." );
                }

                id = mNextElementId++;
            }

            if ( !mElementIndices.emplace( id, i ).second ) {
                MKT_THROW_RUNTIME_ERROR( "Duplicate Canvas element ID." );
            }
        }

        mIndexDirty = false;
    }

    auto Canvas::GetEditableCommands() -> eastl::vector<CanvasCommand>& {
        mIndexDirty = true;
        return mCommands;
    }

    auto Canvas::GetCommands() const -> eastl::span<const CanvasCommand> {
        RebuildIndex();
        return mCommands;
    }

    auto Canvas::FindElement( CanvasElementId id ) const -> const CanvasCommand* {
        RebuildIndex();
        const auto found{ mElementIndices.find( id ) };
        return found == mElementIndices.end() ? nullptr : &mCommands[found->second];
    }

    auto Canvas::FindElement( CanvasElementId id ) -> CanvasCommand* {
        return const_cast<CanvasCommand*>( static_cast<const Canvas*>( this )->FindElement( id ) );
    }

    auto Canvas::FindElement( eastl::string_view name ) const -> CanvasElementId {
        RebuildIndex();

        for ( const auto& command: mCommands ) {
            if ( command.mName == name ) {
                return command.mId;
            }
        }

        return 0;
    }

    auto Canvas::AddElement( CanvasCommand command, CanvasElementId parent ) -> CanvasElementId {
        RebuildIndex();

        if ( parent && !FindElement( parent ) ) {
            return 0;
        }

        if ( mNextElementId == std::numeric_limits<CanvasElementId>::max() ) {
            return 0;
        }

        command.mId = mNextElementId++;
        command.mParentId = parent;

        ClearState( command );

        const auto id{ command.mId };
        mCommands.push_back( eastl::move( command ) );
        mElementIndices.emplace( id, mCommands.size() - 1 );
        return id;
    }

    auto Canvas::SetParent( CanvasElementId id, CanvasElementId parent ) -> bool {
        auto* command{ FindElement( id ) };

        if ( !command || ( parent && !FindElement( parent ) ) ) {
            return false;
        }

        // Reject cycles before touching the hierarchy; input and drawing must
        // always terminate even when an editor reparents a large subtree.
        auto ancestor{ parent };

        for ( core::usize depth{}; ancestor; ++depth ) {
            if ( ancestor == id || depth >= mCommands.size() ) {
                return false;
            }

            const auto* value{ FindElement( ancestor ) };

            if ( !value ) {
                return false;
            }

            ancestor = value->mParentId;
        }

        command->mParentId = parent;

        CancelPointer();

        return true;
    }

    auto Canvas::MoveElement( CanvasElementId id, core::i32 direction ) -> bool {
        RebuildIndex();

        const auto found{ mElementIndices.find( id ) };

        if ( found == mElementIndices.end() || !direction ) {
            return false;
        }

        const auto index{ found->second };
        const auto parent{ mCommands[index].mParentId };

        for ( core::i64 next{ static_cast<core::i64>( index ) + ( direction < 0 ? -1 : 1 ) };
            next >= 0 && next < static_cast<core::i64>( mCommands.size() ); next += direction < 0 ? -1 : 1 ) {
            if ( mCommands[next].mParentId == parent ) {
                eastl::swap( mCommands[index], mCommands[next] );
                mIndexDirty = true;
                return true;
            }
        }

        return false;
    }

    auto Canvas::RemoveElement( CanvasElementId id ) -> bool {
        if ( !FindElement( id ) ) {
            return false;
        }

        const auto elements{ GetResolvedElements() };
        eastl::vector<CanvasElementId> removed;
        bool removing{};
        core::u32 depth{};

        for ( const auto& element: elements ) {
            const auto candidate{ mCommands[element.mCommandIndex].mId };

            if ( candidate == id ) {
                removing = true;
                depth = element.mDepth;
            }
            else if ( removing && element.mDepth <= depth ) {
                break;
            }

            if ( removing ) {
                removed.push_back( candidate );
            }
        }

        // Mark first, compact once: deleting a parent removes its whole subtree
        // without repeatedly shifting the retained command buffer.
        for ( const auto key: removed ) {
            mCommands[mElementIndices.at( key )].mId = 0;
        }

        eastl::erase_if( mCommands, []( const CanvasCommand& command ) {
            return !command.mId;
        } );

        mIndexDirty = true;

        CancelPointer();

        if ( !FindElement( mFocusedElement ) ) {
            ClearFocus();
        }

        return true;
    }

    auto CanvasRectTransform::Resolve( core::float2 parentSize ) const -> CanvasRect {
        const core::float2 anchorMin{ parentSize * mAnchorMin };
        const core::float2 anchorMax{ parentSize * mAnchorMax };

        if ( mLayoutMode == CanvasLayoutMode::eNone ) {
            return { mAnchoredPosition, mSizeDelta };
        }

        if ( mLayoutMode == CanvasLayoutMode::eStretched ) {
            const core::float2 minimum{ anchorMin.x + mEdges.mLeft, anchorMin.y + mEdges.mTop };
            const core::float2 maximum{ anchorMax.x - mEdges.mRight, anchorMax.y - mEdges.mBottom };
            return { minimum, maximum - minimum };
        }

        const auto size{ anchorMax - anchorMin + mSizeDelta };
        return { glm::mix( anchorMin, anchorMax, mPivot ) + mAnchoredPosition - size * mPivot, size };
    }

    auto CanvasRectTransform::SetSize( core::float2 size, core::float2 parentSize ) -> void {
        const auto anchorSpan{ parentSize * ( mAnchorMax - mAnchorMin ) };

        if ( mLayoutMode == CanvasLayoutMode::eStretched ) {
            mEdges.mRight = anchorSpan.x - mEdges.mLeft - size.x;
            mEdges.mBottom = anchorSpan.y - mEdges.mTop - size.y;
        }
        else {
            mSizeDelta = mLayoutMode == CanvasLayoutMode::eAnchored ? size - anchorSpan : size;
        }
    }

    auto Canvas::GetResolvedElements( core::float2 rootSize ) const -> eastl::span<const CanvasResolvedElement> {
        if ( rootSize.x <= 0 || rootSize.y <= 0 ) {
            rootSize = mReferenceSize;
        }

        RebuildIndex();
        mResolvedElements.clear();
        mHierarchy.assign( mCommands.size(), HierarchyLink{} );
        mTraversal.clear();
        core::usize firstRoot{ kMissing };
        core::usize lastRoot{ kMissing };

        for ( core::usize i{}; i < mCommands.size(); ++i ) {
            const auto parentId{ mCommands[i].mParentId };
            const auto parent{ mElementIndices.find( parentId ) };

            if ( parentId && parent == mElementIndices.end() ) {
                continue;
            }

            const core::usize parentIndex{ parentId ? parent->second : kMissing };
            mHierarchy[i].mParent = parentIndex;

            auto& first{ parentIndex == kMissing ? firstRoot : mHierarchy[parentIndex].mFirstChild };
            auto& last{ parentIndex == kMissing ? lastRoot : mHierarchy[parentIndex].mLastChild };

            if ( last != kMissing ) {
                mHierarchy[last].mNextSibling = i;
            }
            else {
                first = i;
            }

            last = i;
        }

        if ( firstRoot != kMissing ) {
            mTraversal.push_back( firstRoot );
        }

        // Iterative preorder avoids stack overflow for deeply nested UI. Each
        // widget is visited once, in the same painter order used for hit testing.
        while ( !mTraversal.empty() ) {
            const auto index{ mTraversal.back() };
            mTraversal.pop_back();
            auto& link{ mHierarchy[index] };
            const auto& command{ mCommands[index] };
            const CanvasResolvedElement* parent{ link.mParent == kMissing ? nullptr : &mResolvedElements[mHierarchy[link.mParent].mResolvedIndex] };
            const auto rect{ command.mTransform.Resolve( parent ? parent->mRect.mSize : rootSize ) };
            const auto pivot{ rect.mSize * command.mTransform.mPivot };
            CanvasResolvedElement element{};
            element.mCommandIndex = index;
            element.mDepth = parent ? parent->mDepth + 1 : 0;
            element.mRect = { {}, rect.mSize };
            element.mLocalToCanvas = ( parent ? parent->mLocalToCanvas : core::float4x4{ 1 } ) *
                                     glm::translate( core::float4x4{ 1 }, core::float3{ rect.mPosition + pivot, 0 } ) *
                                     glm::rotate( core::float4x4{ 1 }, glm::radians( command.mTransform.mRotation ), core::float3{ 0, 0, 1 } ) *
                                     glm::scale( core::float4x4{ 1 }, core::float3{ command.mTransform.mScale, 1 } ) *
                                     glm::translate( core::float4x4{ 1 }, core::float3{ -pivot, 0 } );
            element.mVisible = command.mVisible && ( mIsTouchShown || !command.mIsForTouch ) && ( !parent || parent->mVisible );
            element.mEnabled = command.mEnabled && ( !parent || parent->mEnabled );
            link.mResolvedIndex = mResolvedElements.size();
            mResolvedElements.push_back( element );

            if ( link.mNextSibling != kMissing ) {
                mTraversal.push_back( link.mNextSibling );
            }

            if ( link.mFirstChild != kMissing ) {
                mTraversal.push_back( link.mFirstChild );
            }
        }

        return mResolvedElements;
    }

    auto Canvas::IsHierarchyValid() const -> bool {
        return GetResolvedElements().size() == mCommands.size();
    }

    auto Canvas::ToLocal( const CanvasResolvedElement& element, core::float2 position ) const -> core::float2 {
        const core::f32 determinant{ glm::determinant( element.mLocalToCanvas ) };

        if ( glm::abs( determinant ) < 1e-10f ) {
            return core::float2{ std::numeric_limits<core::f32>::infinity() };
        }

        return core::float2{ glm::inverse( element.mLocalToCanvas ) * core::float4{ position, 0, 1 } };
    }

    auto Canvas::HitTest( const CanvasResolvedElement& element, core::float2 position ) const -> bool {
        const auto& command{ mCommands[element.mCommandIndex] };

        if ( !element.mVisible || !element.mEnabled || !command.mInteractable ) {
            return false;
        }

        const auto local{ ToLocal( element, position ) };

        if ( command.mType == CanvasCommandType::eLine ) {
            const auto segment{ command.mEnd - command.mStart };
            const core::f32 lengthSquared{ glm::dot( segment, segment ) };

            if ( lengthSquared <= 0 || command.mThickness <= 0 ) {
                return false;
            }

            const core::f32 t{ glm::dot( local - command.mStart, segment ) / lengthSquared };

            if ( t < 0 || t > 1 ) {
                return false;
            }

            return glm::length( local - command.mStart - segment * t ) <= command.mThickness * 0.5f;
        }

        const auto size{ element.mRect.mSize };

        // An open dropdown's list hangs below it and takes the pointer too.
        if ( FindRow( element, local ) >= 0 ) {
            return true;
        }

        if ( size.x <= 0 || size.y <= 0 || local.x < 0 || local.y < 0 || local.x >= size.x || local.y >= size.y ) {
            return false;
        }

        const core::f32 radius{ command.mType == CanvasCommandType::eText || command.mType == CanvasCommandType::eSlider ? 0.0f : glm::clamp( command.mRounding, 0.0f, glm::min( size.x, size.y ) * 0.5f ) };
        const auto q{ glm::abs( local - size * 0.5f ) - size * 0.5f + radius };
        const core::f32 distance{ glm::length( glm::max( q, core::float2{ 0 } ) ) + glm::min( glm::max( q.x, q.y ), 0.0f ) - radius };
        return distance <= 0 && ( command.mType != CanvasCommandType::eRect || distance >= -command.mThickness );
    }

    auto Canvas::SetFocus( CanvasElementId id, bool navigation ) -> void {
        mFocusedElement = id;
        mNavigationFocus = id != 0 && navigation;

        for ( auto& command: mCommands ) {
            command.mFocused = command.mId == id && id != 0;
            // Moving on closes a dropdown left open.
            command.mExpanded &= command.mFocused;
        }
    }

    auto Canvas::CloseDropdowns() -> void {
        for ( auto& command: mCommands ) {
            command.mExpanded = false;
        }
    }

    auto Canvas::Focus( CanvasElementId id ) -> void {
        const auto* command{ id != 0 ? FindElement( id ) : nullptr };
        SetFocus( command && IsCanvasControl( command->mType ) ? id : 0, true );
    }

    auto Canvas::GetFocusedElement() const -> CanvasElementId {
        return mFocusedElement;
    }

    auto Canvas::ConsumeCancel() -> bool {
        const bool cancelled{ mCancelled };
        mCancelled = false;
        return cancelled;
    }

    auto Canvas::FindRow( const CanvasResolvedElement& element, core::float2 local ) const -> core::i32 {
        const auto& command{ mCommands[element.mCommandIndex] };
        const auto size{ element.mRect.mSize };
        const auto rowHeight{ command.GetRowHeight() };

        if ( local.x < 0 || local.x >= size.x ) {
            return -1;
        }

        core::f32 top{};
        core::i32 first{};
        core::i32 rows{};

        if ( command.mType == CanvasCommandType::eDropdown && command.mExpanded ) {
            top = size.y;
            rows = command.GetOptionCount();
        }
        else if ( command.mType == CanvasCommandType::eList ) {
            first = command.mScroll;
            rows = glm::min( command.GetVisibleRows( size.y ), command.GetOptionCount() - first );
        }

        const auto row{ static_cast<core::i32>( glm::floor( ( local.y - top ) / rowHeight ) ) };
        return local.y >= top && row < rows ? first + row : -1;
    }

    auto Canvas::ScrollToSelection( CanvasCommand& command, core::f32 height ) const -> void {
        const auto rows{ command.GetVisibleRows( height ) };

        if ( command.mSelected < command.mScroll ) {
            command.mScroll = command.mSelected;
        }
        else if ( command.mSelected >= command.mScroll + rows ) {
            command.mScroll = command.mSelected - rows + 1;
        }

        command.mScroll = glm::clamp( command.mScroll, 0, glm::max( 0, command.GetOptionCount() - rows ) );
    }

    auto Canvas::FindNeighbour( eastl::span<const CanvasResolvedElement> elements, core::float2 direction ) const -> CanvasElementId {
        const auto centreOf = []( const CanvasResolvedElement& element ) {
            return core::float2{ element.mLocalToCanvas * core::float4{ element.mRect.mSize * 0.5f, 0, 1 } };
        };

        const auto focused{ eastl::find_if( elements.begin(), elements.end(), [&]( const CanvasResolvedElement& element ) {
            return mCommands[element.mCommandIndex].mId == mFocusedElement;
        } ) };

        if ( focused == elements.end() ) {
            return 0;
        }

        const auto origin{ centreOf( *focused ) };
        CanvasElementId best{};
        core::f32 bestScore{ std::numeric_limits<core::f32>::max() };

        for ( const auto& element: elements ) {
            const auto& command{ mCommands[element.mCommandIndex] };

            if ( &element == focused || !element.mVisible || !element.mEnabled || !command.mInteractable || !IsCanvasControl( command.mType ) ) {
                continue;
            }

            const auto offset{ centreOf( element ) - origin };
            const auto ahead{ glm::dot( offset, direction ) };

            if ( ahead < kMinimumAhead ) {
                continue;
            }

            const auto score{ ahead + kCrossDistanceWeight * glm::length( offset - direction * ahead ) };

            if ( score < bestScore ) {
                bestScore = score;
                best = command.mId;
            }
        }

        return best;
    }

    auto Canvas::ClearFocus() -> void {
        SetFocus( 0 );
    }

    auto Canvas::CancelPointer() -> void {
        mPressedElement = 0;

        for ( auto& command: mCommands ) {
            command.mHovered = command.mPressed = false;
        }
    }

    auto Canvas::HasPointerCapture() const -> bool {
        return mPressedElement != 0;
    }

    auto Canvas::HasFocus() const -> bool {
        return mFocusedElement != 0;
    }

    auto Canvas::HasNavigationFocus() const -> bool {
        return mNavigationFocus && HasFocus();
    }

    auto Canvas::SetValue( CanvasElementId id, core::f32 value ) -> void {
        auto* command{ FindElement( id ) };

        if ( !command ) {
            return;
        }

        value = glm::clamp( value, 0.0f, 1.0f );

        if ( value != command->mValue ) {
            command->mValue = value;
            command->mValueChanged = true;
        }
    }

    auto Canvas::SetSelected( CanvasElementId id, core::i32 index ) -> void {
        auto* command{ FindElement( id ) };

        if ( !command ) {
            return;
        }

        index = glm::clamp( index, 0, glm::max( 0, command->GetOptionCount() - 1 ) );

        if ( index != command->mSelected ) {
            command->mSelected = index;
            command->mValueChanged = true;
        }
    }

    auto Canvas::Activate( CanvasCommand& command ) -> void {
        // A dropdown opens on the first activation and takes the highlighted option on the next.
        if ( command.mType == CanvasCommandType::eDropdown ) {
            if ( command.mExpanded ) {
                SetSelected( command.mId, command.mHighlighted );
                command.mExpanded = false;
            }
            else {
                CloseDropdowns();
                command.mExpanded = command.GetOptionCount() > 0;
                command.mHighlighted = command.mSelected;
            }

            return;
        }

        command.mClicked = true;

        if ( command.mType == CanvasCommandType::eToggle ) {
            SetValue( command.mId, command.mValue > 0.5f ? 0.0f : 1.0f );
        }
    }

    auto Canvas::ConsumeClick( core::usize index ) -> bool {
        if ( index >= mCommands.size() ) {
            return false;
        }

        const bool clicked{ mCommands[index].mClicked };
        mCommands[index].mClicked = false;
        return clicked;
    }

    auto Canvas::ConsumeElementClick( CanvasElementId id ) -> bool {
        auto* command{ FindElement( id ) };

        if ( !command ) {
            return false;
        }

        const bool clicked{ command->mClicked };
        command->mClicked = false;
        return clicked;
    }

    auto Canvas::ConsumeValueChange( CanvasElementId id ) -> bool {
        auto* command{ FindElement( id ) };

        if ( !command ) {
            return false;
        }

        const bool changed{ command->mValueChanged };
        command->mValueChanged = false;
        return changed;
    }

    auto Canvas::HandlePointer( core::float2 position, bool down, bool pressed, bool released, core::float2 rootSize ) -> bool {
        const auto elements{ GetResolvedElements( rootSize ) };
        const CanvasResolvedElement* hovered{};
        const CanvasResolvedElement* captured{};
        bool focusValid{};

        for ( auto& command: mCommands ) {
            command.mHovered = command.mPressed = false;
        }

        const CanvasResolvedElement* popup{};

        for ( const auto& element: elements ) {
            auto& command{ mCommands[element.mCommandIndex] };

            if ( HitTest( element, position ) ) {
                hovered = &element;

                if ( command.mExpanded && FindRow( element, ToLocal( element, position ) ) >= 0 ) {
                    popup = &element;
                }
            }

            if ( element.mVisible && element.mEnabled && command.mInteractable ) {
                if ( command.mId == mPressedElement ) {
                    captured = &element;
                }

                focusValid |= command.mId == mFocusedElement;
            }
        }

        if ( !focusValid ) {
            ClearFocus();
        }

        // An open dropdown's list draws over everything, so it takes the pointer first.
        if ( popup ) {
            hovered = popup;
            mCommands[popup->mCommandIndex].mHighlighted = FindRow( *popup, ToLocal( *popup, position ) );
        }

        if ( hovered ) {
            mCommands[hovered->mCommandIndex].mHovered = true;
        }

        if ( pressed ) {
            // A press anywhere else closes an open dropdown.
            for ( auto& command: mCommands ) {
                command.mExpanded &= hovered && command.mId == mCommands[hovered->mCommandIndex].mId;
            }

            captured = hovered;
            mPressedElement = hovered ? mCommands[hovered->mCommandIndex].mId : 0;
            SetFocus( mPressedElement );
        }

        if ( !captured ) {
            mPressedElement = 0;
            return hovered != nullptr;
        }

        auto& command{ mCommands[captured->mCommandIndex] };
        command.mPressed = down;
        // Capture owns the drag until release, even outside the widget/canvas.
        // A different control under the release position never receives the click.
        if ( command.mType == CanvasCommandType::eSlider && ( down || released ) ) {
            SetValue( command.mId, ToLocal( *captured, position ).x / glm::max( 1.0f, captured->mRect.mSize.x ) );
        }

        if ( released ) {
            if ( HitTest( *captured, position ) ) {
                const auto row{ FindRow( *captured, ToLocal( *captured, position ) ) };

                // A click on a list's row chooses it, and is the list's click.
                if ( row >= 0 && command.mType == CanvasCommandType::eList ) {
                    SetSelected( command.mId, row );
                }

                // On an open dropdown's row it is the option the next activation takes; its
                // own box closes it unchanged.
                if ( row >= 0 && command.mType == CanvasCommandType::eDropdown ) {
                    command.mHighlighted = row;
                }

                if ( row < 0 && command.mExpanded ) {
                    command.mExpanded = false;
                }
                else {
                    Activate( command );
                }
            }

            mPressedElement = 0;
            command.mPressed = false;
        }
        else if ( !down ) {
            mPressedElement = 0;
            command.mPressed = false;
        }

        return true;
    }

    auto Canvas::SetTouchShown( const bool isShown ) -> void {
        mIsTouchShown = isShown;
    }

    // A stick takes a finger anywhere in its round base.
    static auto GetStickRadius( const CanvasResolvedElement& element ) -> core::f32 {
        return glm::max( glm::min( element.mRect.mSize.x, element.mRect.mSize.y ) * 0.5f, 1.0f );
    }

    auto Canvas::HoldControls( const eastl::span<const CanvasFinger> fingers, const core::float2 rootSize, platform::TouchGamepad& gamepad ) -> bool {
        const auto elements{ GetResolvedElements( rootSize ) };
        const auto getOffset{ [this]( const CanvasResolvedElement& element, const CanvasFinger& finger ) {
            return ToLocal( element, finger.mPosition ) - element.mRect.mSize * 0.5f;
        } };
        const auto isHeld{ []( const CanvasCommand& command ) {
            return command.mType == CanvasCommandType::eStick || ( command.mType == CanvasCommandType::eButton && command.mGamepadControl != kNoGamepadControl );
        } };
        const auto isOn{ [&]( const CanvasResolvedElement& element, const CanvasFinger& finger ) {
            const bool isStick{ mCommands[element.mCommandIndex].mType == CanvasCommandType::eStick };
            return HitTest( element, finger.mPosition ) && ( !isStick || glm::length( getOffset( element, finger ) ) <= GetStickRadius( element ) );
        } };

        bool hasControls{};

        // What is in front takes a new finger first.
        for ( auto element{ elements.rbegin() }; element != elements.rend(); ++element ) {
            auto& command{ mCommands[element->mCommandIndex] };
            command.mStick = {};

            if ( !isHeld( command ) || !element->mVisible || !element->mEnabled || !command.mInteractable ) {
                command.mFinger = 0;
                continue;
            }

            hasControls = true;

            const auto finger{ eastl::find_if( fingers.begin(), fingers.end(), [&]( const CanvasFinger& other ) {
                if ( command.mFinger != 0 ) {
                    return other.mId == command.mFinger;
                }

                const bool isTaken{ eastl::any_of( mCommands.begin(), mCommands.end(), [&other]( const CanvasCommand& holder ) { return holder.mFinger == other.mId; } ) };
                return other.mIsNew && !isTaken && isOn( *element, other );
            } ) };

            if ( finger == fingers.end() ) {
                command.mFinger = 0;
                continue;
            }

            command.mFinger = finger->mId;
            command.mPressed = true;

            if ( command.mType == CanvasCommandType::eButton ) {
                gamepad.mButtons.set( static_cast<core::usize>( command.mGamepadControl ) );
                continue;
            }

            const auto push{ getOffset( *element, *finger ) / GetStickRadius( *element ) };
            command.mStick = push / glm::max( glm::length( push ), 1.0f );

            if ( command.mGamepadControl != kNoGamepadControl ) {
                const bool isLeft{ command.mGamepadControl == static_cast<core::i32>( CanvasStickSide::eLeft ) };
                const auto x{ isLeft ? platform::GamepadAxis::eLeftX : platform::GamepadAxis::eRightX };
                const auto y{ isLeft ? platform::GamepadAxis::eLeftY : platform::GamepadAxis::eRightY };
                gamepad.mAxes[static_cast<core::usize>( x )] = command.mStick.x;
                gamepad.mAxes[static_cast<core::usize>( y )] = command.mStick.y;
            }
        }

        return hasControls;
    }

    auto Canvas::HandleNavigation( CanvasNavigation action ) -> bool {
        const auto elements{ GetResolvedElements() };
        eastl::vector<CanvasElementId> eligible;

        for ( const auto& element: elements ) {
            const auto& command{ mCommands[element.mCommandIndex] };

            if ( element.mVisible && element.mEnabled && command.mInteractable && IsCanvasControl( command.mType ) ) {
                eligible.push_back( command.mId );
            }
        }

        // A canvas without controls takes nothing, Cancel included: the game's fade overlay sits
        // above every menu. Gameplay opens its pause menu from Input instead.
        if ( eligible.empty() ) {
            ClearFocus();
            return false;
        }

        const auto found{ eastl::find( eligible.begin(), eligible.end(), mFocusedElement ) };
        auto* focused{ found != eligible.end() ? FindElement( mFocusedElement ) : nullptr };

        // Cancel closes an open dropdown first; otherwise the menu reads it ( ConsumeCancel ).
        if ( action == CanvasNavigation::eCancel ) {
            if ( focused && focused->mExpanded ) {
                focused->mExpanded = false;
            }
            else {
                mCancelled = true;
            }

            return true;
        }

        if ( action == CanvasNavigation::eNext || action == CanvasNavigation::ePrevious ) {
            core::i64 index{ found == eligible.end() ? ( action == CanvasNavigation::eNext ? -1 : 0 ) : found - eligible.begin() };
            index = ( index + ( action == CanvasNavigation::eNext ? 1 : -1 ) + eligible.size() ) % eligible.size();
            SetFocus( eligible[index], true );
            return true;
        }

        const core::float2 direction{
            action == CanvasNavigation::eDecrease ? -1.0f : action == CanvasNavigation::eIncrease ? 1.0f : 0.0f,
            action == CanvasNavigation::eUp ? -1.0f : action == CanvasNavigation::eDown ? 1.0f : 0.0f
        };
        const bool directional{ direction != core::float2{ 0.0f } };

        if ( !focused ) {
            // The first arrow press or stick push picks the first control to start from.
            if ( directional ) {
                SetFocus( eligible.front(), true );
                return true;
            }

            ClearFocus();
            return false;
        }

        auto& command{ *focused };
        const auto options{ command.GetOptionCount() };
        SetFocus( command.mId, true );

        if ( action == CanvasNavigation::eActivate ) {
            Activate( command );
            return true;
        }

        // An open dropdown keeps the arrows: they move the highlight, activation takes it.
        if ( command.mExpanded ) {
            const auto step{ action == CanvasNavigation::eUp ? -1 : action == CanvasNavigation::eDown ? 1 : 0 };
            command.mHighlighted = action == CanvasNavigation::eHome ? 0
                                 : action == CanvasNavigation::eEnd  ? options - 1
                                                                     : command.mHighlighted + step;
            command.mHighlighted = glm::clamp( command.mHighlighted, 0, glm::max( 0, options - 1 ) );
            return true;
        }

        // A list moves its choice up and down; past either end the arrows move on.
        if ( command.mType == CanvasCommandType::eList ) {
            const auto target{ action == CanvasNavigation::eHome ? 0
                             : action == CanvasNavigation::eEnd  ? options - 1
                             : action == CanvasNavigation::eUp   ? command.mSelected - 1
                             : action == CanvasNavigation::eDown ? command.mSelected + 1
                                                                 : -1 };

            if ( target >= 0 && target < options && ( target != command.mSelected || !directional ) ) {
                SetSelected( command.mId, target );
                const auto element{ eastl::find_if( elements.begin(), elements.end(), [&]( const CanvasResolvedElement& resolved ) {
                    return mCommands[resolved.mCommandIndex].mId == command.mId;
                } ) };

                ScrollToSelection( command, element != elements.end() ? element->mRect.mSize.y : command.GetRowHeight() );
                return true;
            }
        }

        const bool horizontal{ action == CanvasNavigation::eDecrease || action == CanvasNavigation::eIncrease };

        if ( command.mType == CanvasCommandType::eSlider && ( horizontal || action == CanvasNavigation::eHome || action == CanvasNavigation::eEnd ) ) {
            const core::f32 value{ action == CanvasNavigation::eHome ? 0.0f
                                 : action == CanvasNavigation::eEnd  ? 1.0f
                                                                     : command.mValue + direction.x * kSliderStep };
            SetValue( command.mId, value );
            return true;
        }

        // Left and right step a closed dropdown through its options, as game menus do.
        if ( command.mType == CanvasCommandType::eDropdown && horizontal ) {
            SetSelected( command.mId, command.mSelected + static_cast<core::i32>( direction.x ) );
            return true;
        }

        if ( !directional ) {
            return false;
        }

        // Anything else moves the focus to the nearest control that way; at the menu's edge
        // the focus stays, so another canvas never takes it.
        if ( const auto neighbour{ FindNeighbour( elements, direction ) } ) {
            SetFocus( neighbour, true );
        }

        return true;
    }

    auto Canvas::Begin() -> void {
        mCommands.clear();
        mIndexDirty = true;
        CancelPointer();
        ClearFocus();
    }

    auto Canvas::End() -> void {
    }

    auto Canvas::SetCamera( const scene::Camera* camera ) -> void {
        mCamera = camera;
    }

    auto Canvas::GetCamera() const -> const scene::Camera* {
        return mCamera;
    }

    auto Canvas::SetOverlay( bool overlay ) -> void {
        mIsOverlay = overlay;
    }

    auto Canvas::IsOverlay() const -> bool {
        return mIsOverlay;
    }

    auto Canvas::SetReferenceSize( core::float2 size ) -> void {
        mReferenceSize = glm::max( size, core::float2{ 1 } );
    }

    auto Canvas::GetReferenceSize() const -> core::float2 {
        return mReferenceSize;
    }

    auto Canvas::GetLayoutSize( core::float2 viewportSize ) const -> core::float2 {
        if ( !mIsOverlay ) {
            return mReferenceSize;
        }

        // Height controls UI scale. Narrowing a viewport changes the available
        // layout width without shrinking every widget and its text.
        viewportSize = glm::max( viewportSize, core::float2{ 1 } );
        const auto scale{ viewportSize.y / mReferenceSize.y };
        return viewportSize / scale;
    }

    auto Canvas::SetWorldScale( core::f32 value ) -> void {
        mWorldScale = glm::max( value, 0.000001f );
    }

    auto Canvas::GetWorldScale() const -> core::f32 {
        return mWorldScale;
    }

    auto Canvas::SetSortOrder( core::i32 value ) -> void {
        mSortOrder = value;
    }

    auto Canvas::GetSortOrder() const -> core::i32 {
        return mSortOrder;
    }

    auto Canvas::DrawQuad( const CanvasRectTransform& rect, const rhi::Color& color ) -> void {
        CanvasCommand command{};
        command.mType = CanvasCommandType::eQuad;
        command.mTransform = rect;
        command.mColor = color;
        static_cast<void>( AddElement( eastl::move( command ) ) );
    }

    auto Canvas::DrawRect( const CanvasRectTransform& rect, const rhi::Color& color, core::f32 rounding, core::f32 thickness ) -> void {
        DrawQuad( rect, color );
        auto& command{ mCommands.back() };
        command.mType = CanvasCommandType::eRect;
        command.mRounding = glm::max( 0.0f, rounding );
        command.mThickness = glm::max( 0.0f, thickness );
    }

    auto CanvasCommand::SetTexture( asset::AssetHandle<asset::Texture> texture ) -> void {
        mTextureAsset = eastl::move( texture );
        mGeneratedTexture.Reset();
    }

    auto CanvasCommand::SetTexture( rhi::TextureHandle texture ) -> void {
        mTextureAsset = {};
        mGeneratedTexture = eastl::move( texture );
    }

    auto CanvasCommand::GetTexture() const -> rhi::TextureHandle {
        if ( mTextureAsset ) {
            const auto resource{ mTextureAsset.GetIfReady() };
            return resource ? resource->GetResource() : rhi::TextureHandle{};
        }

        return mGeneratedTexture;
    }

    auto CanvasCommand::GetTextureAsset() const -> const asset::AssetHandle<asset::Texture>& {
        return mTextureAsset;
    }

    auto Canvas::DrawSprite( asset::AssetHandle<asset::Texture> texture, const CanvasRectTransform& rect, const rhi::Color& color ) -> void {
        DrawQuad( rect, color );
        mCommands.back().mType = CanvasCommandType::eSprite;
        mCommands.back().SetTexture( eastl::move( texture ) );
    }

    auto Canvas::DrawSprite( rhi::TextureHandle texture, const CanvasRectTransform& rect, const rhi::Color& color ) -> void {
        DrawQuad( rect, color );
        mCommands.back().mType = CanvasCommandType::eSprite;
        mCommands.back().SetTexture( texture );
    }

    auto Canvas::DrawText( FontHandle font, eastl::string_view text, core::float2 position, const rhi::Color& color ) -> void {
        CanvasCommand command{};
        command.mType = CanvasCommandType::eText;
        command.mFont = font;
        command.mText = text;
        command.mTransform.mAnchoredPosition = position;
        command.mTransform.mSizeDelta = { 240, 40 };
        command.mColor = color;
        static_cast<void>( AddElement( eastl::move( command ) ) );
    }

    auto Canvas::DrawLine( core::float2 start, core::float2 end, core::f32 thickness, const rhi::Color& color ) -> void {
        CanvasCommand command{};
        command.mType = CanvasCommandType::eLine;
        const auto origin{ glm::min( start, end ) };
        command.mTransform.mAnchoredPosition = origin;
        command.mTransform.mSizeDelta = glm::max( glm::abs( end - start ), core::float2{ thickness } );
        command.mStart = start - origin;
        command.mEnd = end - origin;
        command.mThickness = glm::max( 0.0f, thickness );
        command.mColor = color;
        static_cast<void>( AddElement( eastl::move( command ) ) );
    }

    auto Canvas::AddButton( const CanvasRectTransform& rect, eastl::string_view label, const rhi::Color& color ) -> core::usize {
        DrawQuad( rect, color );
        auto& command{ mCommands.back() };
        command.mType = CanvasCommandType::eButton;
        command.mText = label;
        command.mRounding = 4;
        return mCommands.size() - 1;
    }

    auto Canvas::AddToggle( const CanvasRectTransform& rect, eastl::string_view label, bool checked, const rhi::Color& color ) -> core::usize {
        const auto index{ AddButton( rect, label, color ) };
        mCommands[index].mType = CanvasCommandType::eToggle;
        mCommands[index].mValue = checked ? 1.0f : 0.0f;
        return index;
    }

    auto Canvas::AddSlider( const CanvasRectTransform& rect, core::f32 value, const rhi::Color& color ) -> core::usize {
        const auto index{ AddButton( rect, "", color ) };
        mCommands[index].mType = CanvasCommandType::eSlider;
        mCommands[index].mValue = glm::clamp( value, 0.0f, 1.0f );
        return index;
    }

}// namespace mikoto::graphics
