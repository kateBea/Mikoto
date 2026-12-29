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

#include <fmt/format.h>

#include <imgui.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/numeric.h>
#include <EASTL/sort.h>

#include <Application/PartColors.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Diagnostics/MemoryOwners.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Panels/FrameGraphPanel.hh>

#include <Text/LocalizationService.hh>

// What the Frame Graph panel draws in its middle: the graph, the memory and the problems.

namespace mikoto::editor {
    using namespace mikoto::core;
    using namespace mikoto::renderer;

    static constexpr u32 kNone{ FGSnapshotResource::kNone };

    static constexpr f32 kLeastZoom{ 0.1f };
    static constexpr f32 kMostZoom{ 2.0f };
    static constexpr f32 kRowsZoom{ 0.45f }; /**< Below it, a box is only its name. */
    static constexpr f32 kReadableZoom{ 0.7f };
    static constexpr f32 kWheelStep{ 1.15f };
    static constexpr f32 kMostMemoryZoom{ 64.0f };
    static constexpr f32 kZoomTextWidth{ 3.5f }; /**< in font sizes */
    static constexpr float3 kQuietKind{ 0.55f, 0.58f, 0.62f };

    MKT_NODISCARD static auto ToColor( const float3 &color, const f32 alpha = 1.0f ) -> ImVec4 {
        return { color.r, color.g, color.b, alpha };
    }

    MKT_NODISCARD static auto GetKindColor( const FGPassType type ) -> float3 {
        switch ( type ) {
            case FGPassType::eGraphics:
                return part_color::kBlue;
            case FGPassType::eCompute:
                return part_color::kViolet;
            case FGPassType::eRayTracing:
                return part_color::kOrange;
            default:
                return kQuietKind;
        }
    }

    /** One line, cut with dots at @p width. */
    static auto DrawClipped( ImDrawList &draw, const f32 size, const ImVec2 &position, const f32 width, const ImU32 color, const eastl::string &text ) -> void {
        const ImVec4 clip{ position.x, position.y, position.x + width, position.y + size * 1.5f };
        draw.AddText( ImGui::GetFont(), size, position, color, text.c_str(), text.c_str() + text.size(), 0.0f, &clip );
    }

    /** Changes the zoom of a picture and leaves @p point where it is. Both are in pixels from the corner of its place. */
    static auto ZoomAround( const ImVec2 &point, const f32 wanted, ImVec2 &offset, f32 &zoom ) -> void {
        const auto factor{ wanted / zoom };
        offset = { point.x - ( point.x - offset.x ) * factor, point.y - ( point.y - offset.y ) * factor };
        zoom = wanted;
    }

    /** Whether the last item was clicked, and not dragged. */
    MKT_NODISCARD static auto IsItemClickedInPlace() -> bool {
        const auto &io{ ImGui::GetIO() };
        const bool wasDragged{ io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] > io.MouseDragThreshold * io.MouseDragThreshold };
        return ImGui::IsItemHovered() && ImGui::IsMouseReleased( ImGuiMouseButton_Left ) && !wasDragged;
    }

    /** What the buttons for the zoom ask for. */
    struct ZoomRequest {
        f32 mFactor{ 1.0f };
        bool mShowsAll{};
    };

    /** Where the buttons for the zoom begin, for a picture that ends at @p maximum. */
    MKT_NODISCARD static auto GetZoomPosition( const ImVec2 &maximum ) -> ImVec2 {
        const auto height{ ImGui::GetFrameHeight() };
        const auto margin{ ImGui::GetFontSize() * 0.6f };
        return { maximum.x - margin - ( height + ImGui::GetStyle().ItemSpacing.x ) * 2.0f - ImGui::GetFontSize() * kZoomTextWidth, maximum.y - margin - height };
    }

    /** In the lower right corner of a picture, which allows items over it. */
    MKT_NODISCARD static auto DrawZoomButtons( const ImVec2 &maximum, const f32 zoom ) -> ZoomRequest {
        static constexpr f32 kStep{ 1.25f };
        const auto height{ ImGui::GetFrameHeight() };
        ZoomRequest request{};
        ImGui::SetCursorScreenPos( GetZoomPosition( maximum ) );

        if ( imgui::widget::IconButton( "##ZoomOut", ICON_MD_REMOVE, { height, height } ) ) {
            request.mFactor = 1.0f / kStep;
        }

        ImGui::SameLine();
        request.mShowsAll = ImGui::Button( string::Format( "{:.0f} %###Fit", zoom * 100.0f ).c_str(), { ImGui::GetFontSize() * kZoomTextWidth, height } );
        imgui::widget::TooltipText( MKT_LOC( "frame_graph_fit" ) );
        ImGui::SameLine();

        if ( imgui::widget::IconButton( "##ZoomIn", ICON_MD_ADD, { height, height } ) ) {
            request.mFactor = kStep;
        }

        return request;
    }

    auto FrameGraphPanel::GetColor( const u32 pass ) const -> ImVec4 {
        const auto &value{ mGraph.mPasses[pass] };

        if ( mColorBy == ColorBy::eQueue ) {
            return ToColor( value.mQueue == rhi::QueueType::eCompute ? part_color::kViolet : part_color::kBlue );
        }

        if ( mColorBy == ColorBy::eTime ) {
            // The costliest pass is all orange. The square root keeps the others apart.
            const auto most{ eastl::max_element( mNumbers.begin(), mNumbers.end(), []( const FrameGraphPassNumbers &left, const FrameGraphPassNumbers &right ) { return left.mGpu < right.mGpu; } ) };
            const auto share{ most->mGpu > 0.0 ? glm::sqrt( mNumbers[pass].mGpu / most->mGpu ) : 0.0 };
            return ToColor( glm::mix( kQuietKind * 0.7f, part_color::kOrange, static_cast<f32>( share ) ) );
        }

        return ToColor( GetKindColor( value.mType ) );
    }

    auto FrameGraphPanel::GetMilliseconds( const FrameGraphBox &box ) const -> f64 {
        f64 milliseconds{};

        for ( const auto pass: box.mPasses ) {
            milliseconds += mNumbers[pass].mGpu;
        }

        return milliseconds;
    }

    // =================================================
    // The graph

    auto FrameGraphPanel::ToScreen( const float2 &position ) const -> ImVec2 {
        const auto scale{ ImGui::GetFontSize() * mZoom };
        return { mOrigin.x + mOffset.x + position.x * scale, mOrigin.y + mOffset.y + position.y * scale };
    }

    auto FrameGraphPanel::Fit( const ImVec2 &size ) -> void {
        static constexpr f32 kMargin{ 2.0f };// In font sizes.

        if ( mLayout.mBoxes.empty() ) {
            return;
        }

        float2 least{ mLayout.mBoxes.front().mPosition };
        float2 most{ least };

        for ( const auto &box: mLayout.mBoxes ) {
            least = glm::min( least, box.mPosition );
            most = glm::max( most, box.mPosition + box.mSize );
        }

        const auto extent{ most - least };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto needed{ ( extent + kMargin * 2.0f ) * fontSize };
        mZoom = glm::clamp( glm::min( size.x / needed.x, size.y / needed.y ), mShowsAll ? kLeastZoom : kReadableZoom, 1.0f );

        // Where not all of it fits, the frame's beginning shows.
        const auto scale{ fontSize * mZoom };
        const auto getOffset{ [&]( const f32 available, const f32 length, const f32 first ) {
            return glm::max( ( available - length * scale ) * 0.5f, kMargin * scale ) - first * scale;
        } };
        mOffset = { getOffset( size.x, extent.x, least.x ), getOffset( size.y, extent.y, least.y ) };
    }

    auto FrameGraphPanel::LookAt( const u32 pass, const ImVec2 &size ) -> void {
        const auto *box{ mLayout.FindBox( pass ) };

        if ( !box ) {
            return;
        }

        // What is in sight already stays where it is.
        const auto minimum{ ToScreen( box->mPosition ) };
        const auto maximum{ ToScreen( box->mPosition + box->mSize ) };

        if ( mZoom >= kRowsZoom && minimum.x > mOrigin.x && minimum.y > mOrigin.y && maximum.x < mOrigin.x + size.x && maximum.y < mOrigin.y + size.y ) {
            return;
        }

        mFits = false;
        mZoom = glm::max( mZoom, kReadableZoom );
        const auto middle{ ( box->mPosition + box->mSize * 0.5f ) * ImGui::GetFontSize() * mZoom };
        mOffset = { size.x * 0.5f - middle.x, size.y * 0.5f - middle.y };
    }

    auto FrameGraphPanel::MoveView( const ImVec2 &minimum, const ImVec2 &size ) -> void {
        const auto &io{ ImGui::GetIO() };

        if ( ImGui::IsItemHovered() && io.MouseWheel != 0.0f ) {
            const auto zoom{ glm::clamp( mZoom * glm::pow( kWheelStep, io.MouseWheel ), kLeastZoom, kMostZoom ) };
            ZoomAround( { io.MousePos.x - minimum.x, io.MousePos.y - minimum.y }, zoom, mOffset, mZoom );
            mFits = false;
        }

        const bool isDragged{ ( mGrabbedBox.empty() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) || ImGui::IsMouseDragging( ImGuiMouseButton_Middle ) };

        if ( ImGui::IsItemActive() && isDragged ) {
            mOffset = { mOffset.x + io.MouseDelta.x, mOffset.y + io.MouseDelta.y };
            mFits = false;
        }

        if ( mFits ) {
            Fit( size );
        }

        if ( mLookAt ) {
            LookAt( *mLookAt, size );
            mLookAt.reset();
        }
    }

    auto FrameGraphPanel::FindBoxAt( const ImVec2 &point ) const -> const FrameGraphBox * {
        const FrameGraphBox *found{};

        // The last one is drawn on top.
        for ( const auto &box: mLayout.mBoxes ) {
            const auto start{ ToScreen( box.mPosition ) };
            const auto end{ ToScreen( box.mPosition + box.mSize ) };

            if ( point.x >= start.x && point.x < end.x && point.y >= start.y && point.y < end.y ) {
                found = MKT_ADDRESSOF( box );
            }
        }

        return found;
    }

    // The box under the mouse goes along with it.
    auto FrameGraphPanel::MoveBox() -> void {
        const auto &io{ ImGui::GetIO() };

        if ( ImGui::IsItemActivated() ) {
            const auto *box{ ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ? FindBoxAt( io.MousePos ) : nullptr };
            mGrabbedBox = box ? GetBoxKey( *box ) : eastl::string{};
        }

        if ( mGrabbedBox.empty() || !ImGui::IsItemActive() || !ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            return;
        }

        const auto grabbed{ eastl::find_if( mLayout.mBoxes.begin(), mLayout.mBoxes.end(), [this]( const FrameGraphBox &box ) { return GetBoxKey( box ) == mGrabbedBox; } ) };

        if ( grabbed != mLayout.mBoxes.end() ) {
            const auto way{ float2{ io.MouseDelta.x, io.MouseDelta.y } / ( ImGui::GetFontSize() * mZoom ) };
            grabbed->mPosition += way;
            mMovedBoxes[mShownName][mGrabbedBox] += way;
            mFits = false;
        }
    }

    auto FrameGraphPanel::DrawGraph() -> void {
        MKT_BEGIN_PROFILER();
        Arrange();

        const auto fontSize{ ImGui::GetFontSize() };
        const auto orderHeight{ fontSize * 4.2f };
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, 1.0f ), glm::max( ImGui::GetContentRegionAvail().y - orderHeight, fontSize ) };
        const ImVec2 maximum{ minimum.x + size.x, minimum.y + size.y };
        mOrigin = minimum;

        // The buttons for the zoom lie on it.
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "Canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight );
        MoveBox();
        MoveView( minimum, size );
        const bool isHovered{ ImGui::IsItemHovered() };
        const bool isClicked{ IsItemClickedInPlace() };
        const auto &io{ ImGui::GetIO() };

        const auto *hovered{ isHovered ? FindBoxAt( io.MousePos ) : nullptr };
        auto &draw{ *ImGui::GetWindowDrawList() };
        draw.PushClipRect( minimum, maximum, true );
        DrawLines( draw );

        for ( const auto &box: mLayout.mBoxes ) {
            DrawBox( draw, box );
        }

        draw.PopClipRect();

        if ( mLayout.mBoxes.empty() ) {
            const auto &text{ MKT_LOC( "frame_graph_nothing_to_show" ) };
            const auto textSize{ ImGui::CalcTextSize( text.c_str() ) };
            draw.AddText( { minimum.x + ( size.x - textSize.x ) * 0.5f, minimum.y + ( size.y - textSize.y ) * 0.5f }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), text.c_str() );
        }

        const auto next{ ImGui::GetCursorScreenPos() };
        DrawZoom( minimum, maximum );
        ImGui::SetCursorScreenPos( next );
        DrawOrder();

        // Last: a click may change the boxes.
        if ( !hovered ) {
            if ( isClicked ) {
                mPass.reset();
                mResource.reset();
                mSelectedGroup.clear();
                mIsArranged = mIsArranged && !mShowsOnlySources;
            }

            return;
        }

        const auto group{ mGraph.mPasses[hovered->mPasses.front()].mGroup };
        ImGui::SetMouseCursor( ImGuiMouseCursor_Hand );

        if ( !group.empty() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            ToggleGroup( group );
        }
        else if ( isClicked && hovered->mIsGroup ) {
            SelectGroup( group );
        }
        else if ( isClicked ) {
            const auto below{ ( io.MousePos.y - ToScreen( hovered->mPosition ).y ) / ( fontSize * mZoom ) - FrameGraphLayout::kHeadHeight };
            const auto row{ below - hovered->mPictureHeight };
            const auto picture{ below >= 0.0f && row < 0.0f && mZoom >= kRowsZoom ? FindPicture( *hovered ) : eastl::nullopt };
            const auto place{ static_cast<usize>( glm::max( row, 0.0f ) / FrameGraphLayout::kRowHeight ) };

            if ( picture ) {
                SelectResource( *picture );
            }
            else if ( row >= 0.0f && mZoom >= kRowsZoom && place < hovered->mResources.size() ) {
                SelectResource( hovered->mResources[place] );
            }
            else {
                SelectPass( hovered->mPasses.front() );
            }
        }
    }

    auto FrameGraphPanel::DrawLines( ImDrawList &draw ) const -> void {
        static constexpr f32 kQuietAlpha{ 0.35f };
        static constexpr f32 kUnrelatedAlpha{ 0.12f };
        static constexpr f32 kWidth{ 1.5f };
        static constexpr f32 kSelectedWidth{ 2.5f };
        static constexpr u32 kDashes{ 24 };

        const auto clipMinimum{ draw.GetClipRectMin() };
        const auto clipMaximum{ draw.GetClipRectMax() };
        const auto fontSize{ ImGui::GetFontSize() };
        const bool hasSelection{ mPass || !mSelectedGroup.empty() };

        // The ones of the selection on top.
        for ( const bool isSelectedTurn: { false, true } ) {
            for ( const auto &line: mLayout.mLines ) {
                const auto &from{ mLayout.mBoxes[line.mFrom] };
                const auto &to{ mLayout.mBoxes[line.mTo] };
                const bool isOfResource{ !mResource || mGraph.mResources[*mResource].mHandle == mGraph.mResources[line.mResource].mHandle };
                const bool isSelected{ isOfResource && ( IsSelected( from ) || IsSelected( to ) ) };

                if ( isSelected != isSelectedTurn ) {
                    continue;
                }

                const auto start{ ToScreen( from.mPosition + float2{ from.mSize.x, FrameGraphLayout::GetRow( from, line.mResource ) } ) };
                const auto end{ ToScreen( to.mPosition + float2{ 0.0f, FrameGraphLayout::kHeadHeight * 0.5f } ) };
                const auto bend{ glm::max( glm::abs( end.x - start.x ) * 0.4f, fontSize * mZoom * 2.0f ) };
                const ImVec2 leave{ start.x + bend, start.y };
                const ImVec2 arrive{ end.x - bend, end.y };

                if ( glm::max( start.x, end.x ) + bend < clipMinimum.x || glm::min( start.x, end.x ) - bend > clipMaximum.x ||
                     glm::max( start.y, end.y ) < clipMinimum.y || glm::min( start.y, end.y ) > clipMaximum.y ) {
                    continue;
                }

                const auto color{ isSelected ? ImGui::GetColorU32( ImGuiCol_CheckMark ) : ImGui::GetColorU32( ImGuiCol_Text, hasSelection ? kUnrelatedAlpha : kQuietAlpha ) };
                const auto width{ glm::max( ( isSelected ? kSelectedWidth : kWidth ) * glm::min( mZoom, 1.0f ), 1.0f ) };

                if ( !line.mIsFromLastFrame ) {
                    draw.AddBezierCubic( start, leave, arrive, end, color, width );
                    continue;
                }

                const auto getPoint{ [&]( const f32 share ) {
                    const auto rest{ 1.0f - share };
                    const auto mix{ [&]( const f32 a, const f32 b, const f32 c, const f32 d ) {
                        return rest * rest * rest * a + 3.0f * rest * rest * share * b + 3.0f * rest * share * share * c + share * share * share * d;
                    } };
                    return ImVec2{ mix( start.x, leave.x, arrive.x, end.x ), mix( start.y, leave.y, arrive.y, end.y ) };
                } };

                for ( u32 dash{}; dash < kDashes; ++dash ) {
                    draw.AddLine( getPoint( static_cast<f32>( dash ) / kDashes ), getPoint( ( static_cast<f32>( dash ) + 0.5f ) / kDashes ), color, width );
                }
            }
        }
    }

    auto FrameGraphPanel::DrawBox( ImDrawList &draw, const FrameGraphBox &box ) -> void {
        static constexpr f32 kHeadAlpha{ 0.32f };
        static constexpr f32 kSkippedAlpha{ 0.4f };
        static constexpr f32 kSmallestText{ 6.0f };
        static constexpr f32 kFarText{ 2.0f }; /**< times the size of the text up close */

        const auto start{ ToScreen( box.mPosition ) };
        const auto end{ ToScreen( box.mPosition + box.mSize ) };

        if ( const auto clipMinimum{ draw.GetClipRectMin() }, clipMaximum{ draw.GetClipRectMax() };
             end.x < clipMinimum.x || start.x > clipMaximum.x || end.y < clipMinimum.y || start.y > clipMaximum.y ) {
            return;
        }

        const auto scale{ ImGui::GetFontSize() * mZoom };
        const auto rounding{ glm::min( ImGui::GetStyle().FrameRounding, scale * 0.4f ) };
        const auto inset{ scale * 0.5f };
        const auto milliseconds{ GetMilliseconds( box ) };
        const bool ran{ eastl::any_of( box.mPasses.begin(), box.mPasses.end(), [this]( const u32 pass ) { return mGraph.mPasses[pass].mState == FGPassState::eRan; } ) };
        const imgui::ImGuiScopedStyleVar alpha{ ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ( ran ? 1.0f : kSkippedAlpha ) };

        // A group takes the color of its costliest pass.
        const auto costliest{ *eastl::max_element( box.mPasses.begin(), box.mPasses.end(), [this]( const u32 left, const u32 right ) { return mNumbers[left].mGpu < mNumbers[right].mGpu; } ) };
        auto headColor{ GetColor( costliest ) };
        const auto solidColor{ ImGui::GetColorU32( headColor ) };
        headColor.w = kHeadAlpha;

        const auto background{ ImGui::GetColorU32( ImGuiCol_PopupBg ) };
        const auto border{ ImGui::GetColorU32( IsSelected( box ) ? ImGuiCol_CheckMark : ImGuiCol_Border ) };

        // Another one behind it: there is more in here.
        if ( box.mIsGroup ) {
            const auto shift{ scale * 0.25f };
            draw.AddRectFilled( { start.x + shift, start.y + shift }, { end.x + shift, end.y + shift }, background, rounding );
            draw.AddRect( { start.x + shift, start.y + shift }, { end.x + shift, end.y + shift }, ImGui::GetColorU32( ImGuiCol_Border ), rounding );
        }

        draw.AddRectFilled( start, end, background, rounding );

        if ( mZoom < kRowsZoom ) {
            draw.AddRectFilled( start, end, ImGui::GetColorU32( headColor ), rounding );
            draw.AddRect( start, end, border, rounding, 0, IsSelected( box ) ? 2.0f : 1.0f );

            // As large as the box allows, so that it can be read from further away.
            const auto textWidth{ ImGui::CalcTextSize( box.mName.c_str() ).x / ImGui::GetFontSize() };
            const auto size{ glm::min( ( end.x - start.x - inset * 2.0f ) / glm::max( textWidth, 1.0f ), scale * kFarText ) };

            if ( size >= kSmallestText ) {
                draw.AddText( ImGui::GetFont(), size, { ( start.x + end.x - textWidth * size ) * 0.5f, ( start.y + end.y - size ) * 0.5f }, ImGui::GetColorU32( ImGuiCol_Text ), box.mName.c_str() );
            }

            return;
        }

        const auto headHeight{ FrameGraphLayout::kHeadHeight * scale };
        const auto text{ ImGui::GetColorU32( ImGuiCol_Text ) };
        const auto quiet{ ImGui::GetColorU32( ImGuiCol_TextDisabled ) };
        const auto smallSize{ scale * 0.85f };
        const auto getWidth{ [&]( const eastl::string &value, const f32 size ) { return ImGui::GetFont()->CalcTextSizeA( size, FLT_MAX, 0.0f, value.c_str() ).x; } };
        const bool hasRows{ !box.mResources.empty() };

        draw.AddRectFilled( start, { end.x, start.y + headHeight }, ImGui::GetColorU32( headColor ), rounding, hasRows ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll );
        const auto time{ milliseconds > 0.0 ? string::Format( "{:.2f} ms", milliseconds ) : eastl::string{} };
        const auto timeWidth{ getWidth( time, smallSize ) };
        const auto textTop{ start.y + ( headHeight - scale ) * 0.5f };
        const auto name{ box.mIsGroup ? string::Format( "{} ({})", box.mName, box.mPasses.size() ) : box.mName };
        DrawClipped( draw, scale, { start.x + inset, textTop }, end.x - start.x - inset * 3.0f - timeWidth, text, name );
        draw.AddText( ImGui::GetFont(), smallSize, { end.x - inset - timeWidth, textTop + ( scale - smallSize ) * 0.5f }, text, time.c_str() );

        // How much of the frame it takes.
        if ( mMilliseconds > 0.0 ) {
            const auto share{ static_cast<f32>( milliseconds / mMilliseconds ) };
            const auto thickness{ glm::max( scale * 0.12f, 1.0f ) };
            draw.AddRectFilled( { start.x, start.y + headHeight - thickness }, { start.x + ( end.x - start.x ) * share, start.y + headHeight }, solidColor );
        }

        const auto rowsTop{ start.y + headHeight + box.mPictureHeight * scale };

        if ( box.mPictureHeight > 0.0f ) {
            DrawBoxPicture( draw, box, { start.x, start.y + headHeight }, { end.x, rowsTop } );
        }

        for ( usize row{}; row < box.mResources.size(); ++row ) {
            const auto index{ box.mResources[row] };
            const auto &resource{ mGraph.mResources[index] };
            const auto top{ rowsTop + static_cast<f32>( row ) * FrameGraphLayout::kRowHeight * scale };
            const auto rowHeight{ FrameGraphLayout::kRowHeight * scale };

            if ( mResource && *mResource == index ) {
                draw.AddRectFilled( { start.x, top }, { end.x, top + rowHeight }, ImGui::GetColorU32( ImGuiCol_Header ) );
            }

            const auto size{ resource.mType == FGResourceType::eTexture ? string::Format( "{} x {}", resource.mSize.x, resource.mSize.y ) : FormatMemory( resource.mBytes ) };
            const auto sizeWidth{ getWidth( size, smallSize ) };
            const auto rowTop{ top + ( rowHeight - smallSize ) * 0.5f };
            DrawClipped( draw, smallSize, { start.x + inset, rowTop }, end.x - start.x - inset * 3.0f - sizeWidth, text, resource.mName );
            draw.AddText( ImGui::GetFont(), smallSize, { end.x - inset - sizeWidth, rowTop }, quiet, size.c_str() );
            draw.AddCircleFilled( { end.x, top + rowHeight * 0.5f }, scale * 0.16f, solidColor );
        }

        if ( box.mLeftOut > 0 ) {
            const auto more{ string::Format( fmt::runtime( MKT_LOC( "frame_graph_more" ).c_str() ), box.mLeftOut ) };
            const auto top{ rowsTop + static_cast<f32>( box.mResources.size() ) * FrameGraphLayout::kRowHeight * scale };
            draw.AddText( ImGui::GetFont(), smallSize, { start.x + inset, top + ( FrameGraphLayout::kRowHeight * scale - smallSize ) * 0.5f }, quiet, more.c_str() );
        }

        draw.AddRect( start, end, border, rounding, 0, IsSelected( box ) ? 2.0f : 1.0f );
    }

    auto FrameGraphPanel::FindPicture( const FrameGraphBox &box ) const -> eastl::optional<u32> {
        const auto isImage{ [this]( const u32 index ) { return mGraph.mResources[index].mType == FGResourceType::eTexture; } };

        if ( mResource && isImage( *mResource ) && eastl::find( box.mResources.begin(), box.mResources.end(), *mResource ) != box.mResources.end() ) {
            return mResource;
        }

        const auto found{ eastl::find_if( box.mResources.begin(), box.mResources.end(), isImage ) };
        return found == box.mResources.end() ? eastl::nullopt : eastl::optional{ *found };
    }

    auto FrameGraphPanel::DrawBoxPicture( ImDrawList &draw, const FrameGraphBox &box, const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        const auto index{ FindPicture( box ) };
        draw.AddRectFilled( minimum, maximum, ImGui::GetColorU32( ImGuiCol_FrameBg ) );

        // What isn't in sight takes no pictures from what is.
        const auto clipStart{ draw.GetClipRectMin() };
        const auto clipEnd{ draw.GetClipRectMax() };
        const bool isInSight{ minimum.x < clipEnd.x && minimum.y < clipEnd.y && maximum.x > clipStart.x && maximum.y > clipStart.y };

        if ( !index || !isInSight || !mPictures || mGraph.mResources[*index].mWriter == kNone ) {
            return;
        }

        const auto &resource{ mGraph.mResources[*index] };
        const auto picture{ mPictures->GetSmall( mGraph.mPasses[resource.mWriter].mName, resource ) };

        if ( !picture ) {
            return;
        }

        const float2 room{ maximum.x - minimum.x, maximum.y - minimum.y };
        const auto size{ picture->mAspect > room.x / room.y ? float2{ room.x, room.x / picture->mAspect } : float2{ room.y * picture->mAspect, room.y } };
        const ImVec2 start{ minimum.x + ( room.x - size.x ) * 0.5f, minimum.y + ( room.y - size.y ) * 0.5f };
        draw.AddImage( imgui::ImGuiService::Get()->GetTextureID( picture->mImage ), start, { start.x + size.x, start.y + size.y }, { picture->mStart.x, picture->mStart.y },
            { picture->mEnd.x, picture->mEnd.y } );
    }

    auto FrameGraphPanel::DrawZoom( const ImVec2 &minimum, const ImVec2 &maximum ) -> void {
        const auto request{ DrawZoomButtons( maximum, mZoom ) };

        if ( auto &moved{ mMovedBoxes[mShownName] }; !moved.empty() ) {
            const auto height{ ImGui::GetFrameHeight() };
            const auto position{ GetZoomPosition( maximum ) };
            ImGui::SetCursorScreenPos( { position.x - height - ImGui::GetStyle().ItemSpacing.x, position.y } );

            if ( imgui::widget::IconButton( "##Arrange", ICON_MD_ACCOUNT_TREE, { height, height } ) ) {
                moved.clear();
                mIsArranged = false;
            }

            imgui::widget::TooltipText( MKT_LOC( "frame_graph_arrange" ) );
        }

        if ( request.mShowsAll ) {
            mFits = true;
            mShowsAll = true;
        }
        else if ( request.mFactor != 1.0f ) {
            // Around the middle of what is in sight.
            const ImVec2 middle{ ( maximum.x - minimum.x ) * 0.5f, ( maximum.y - minimum.y ) * 0.5f };
            ZoomAround( middle, glm::clamp( mZoom * request.mFactor, kLeastZoom, kMostZoom ), mOffset, mZoom );
            mFits = false;
        }
    }

    // A row for each queue, and a cell for each pass, in the order they ran in.
    auto FrameGraphPanel::DrawOrder() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const auto padding{ fontSize * 0.6f };

        if ( imgui::widget::BeginStrip( "Order", {}, { padding, padding }, ImGuiChildFlags_None ) ) {
            const eastl::array names{ MKT_LOC( "frame_graph_queue_graphics" ), MKT_LOC( "frame_graph_queue_compute" ) };
            const auto nameWidth{ glm::max( ImGui::CalcTextSize( names[0].c_str() ).x, ImGui::CalcTextSize( names[1].c_str() ).x ) + fontSize };
            const auto start{ ImGui::GetCursorScreenPos() };
            const ImVec2 size{ ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y };
            const auto rowHeight{ size.y / static_cast<f32>( names.size() ) };
            auto *draw{ ImGui::GetWindowDrawList() };

            for ( usize row{}; row < names.size(); ++row ) {
                draw->AddText( { start.x, start.y + rowHeight * static_cast<f32>( row ) + ( rowHeight - fontSize ) * 0.5f }, ImGui::GetColorU32( ImGuiCol_TextDisabled ), names[row].c_str() );
            }

            eastl::vector<u32> passes{};

            for ( u32 index{}; index < mGraph.mPasses.size(); ++index ) {
                if ( mGraph.mPasses[index].mState == FGPassState::eRan ) {
                    passes.push_back( index );
                }
            }

            const auto cell{ ( size.x - nameWidth ) / static_cast<f32>( glm::max<usize>( passes.size(), 1 ) ) };
            ImGui::InvisibleButton( "Passes", { glm::max( size.x, 1.0f ), glm::max( size.y, 1.0f ) } );
            const auto mouse{ static_cast<i32>( glm::floor( ( ImGui::GetIO().MousePos.x - start.x - nameWidth ) / cell ) ) };
            const bool isHovered{ ImGui::IsItemHovered() && mouse >= 0 && mouse < static_cast<i32>( passes.size() ) };

            for ( usize place{}; place < passes.size(); ++place ) {
                const auto &pass{ mGraph.mPasses[passes[place]] };
                const auto row{ pass.mQueue == rhi::QueueType::eCompute ? 1.0f : 0.0f };
                const ImVec2 minimum{ start.x + nameWidth + cell * static_cast<f32>( place ), start.y + rowHeight * row + 2.0f };
                const ImVec2 maximum{ minimum.x + glm::max( cell - 1.0f, 1.0f ), minimum.y + rowHeight - 4.0f };
                const bool isSelected{ ( mPass && *mPass == passes[place] ) || ( !mSelectedGroup.empty() && pass.mGroup == mSelectedGroup ) };
                draw->AddRectFilled( minimum, maximum, isSelected ? ImGui::GetColorU32( ImGuiCol_Text ) : ImGui::GetColorU32( GetColor( passes[place] ) ), 1.0f );
            }

            if ( isHovered ) {
                const auto index{ passes[static_cast<usize>( mouse )] };
                imgui::widget::TooltipText( string::Format( "{}  {:.2f} ms", mGraph.mPasses[index].mName, mNumbers[index].mGpu ), 0.0f );

                if ( ImGui::IsItemClicked() ) {
                    SelectPass( index );
                }
            }
        }

        ImGui::EndChild();
    }

    // =================================================
    // Images and memory

    auto FrameGraphPanel::DrawMemory() -> void {
        MKT_BEGIN_PROFILER();
        const auto fontSize{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize, fontSize } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * 0.5f, fontSize * 0.4f } };

        if ( ImGui::BeginChild( "Memory", {}, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            if ( ImGui::BeginTable( "Totals", 3, ImGuiTableFlags_SizingStretchSame ) ) {
                const auto total{ []( const cstr nameKey, const cstr helpKey, const u64 bytes ) {
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled( "%s", MKT_LOC( nameKey ).c_str() );
                    imgui::widget::TooltipText( MKT_LOC( helpKey ) );
                    imgui::widget::StrongText( FormatMemory( bytes ).c_str() );
                } };
                total( "frame_graph_requested", "frame_graph_requested_help", mGraph.mRequestedBytes );
                total( "frame_graph_committed", "frame_graph_committed_help", mGraph.mCommittedBytes );
                total( "frame_graph_kept", "frame_graph_kept_help", mGraph.mKeptBytes );
                ImGui::EndTable();
            }

            ImGui::Spacing();
            DrawMemoryPicture();
            ImGui::Spacing();
            DrawResourceTable();
        }

        ImGui::EndChild();
    }

    // Passes from left to right, the shared memory from top to bottom.
    auto FrameGraphPanel::DrawMemoryPicture() -> void {
        static constexpr f32 kLeastHeight{ 18.0f };// In font sizes.
        static constexpr f32 kHeightShare{ 0.5f }; /**< of the room that is left, the table gets the rest */
        static constexpr f32 kBlockGap{ 4.0f };
        static constexpr f32 kAlpha{ 0.75f };
        static constexpr eastl::array kColors{ part_color::kBlue, part_color::kTeal, part_color::kAmber, part_color::kPink, part_color::kViolet, part_color::kGreen, part_color::kOrange };

        const auto all{ eastl::accumulate( mGraph.mBlockSizes.begin(), mGraph.mBlockSizes.end(), u64{} ) };

        if ( all == 0 || mGraph.mPasses.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "frame_graph_no_shared_memory" ).c_str() );
            return;
        }

        const auto fontSize{ ImGui::GetFontSize() };
        const auto start{ ImGui::GetCursorScreenPos() };
        const auto room{ ImGui::GetContentRegionAvail() };
        const ImVec2 size{ glm::max( room.x, 1.0f ), glm::max( room.y * kHeightShare, fontSize * kLeastHeight ) };
        const ImVec2 end{ start.x + size.x, start.y + size.y };
        auto *draw{ ImGui::GetWindowDrawList() };

        // The buttons for the zoom lie on it, and the wheel is for it instead of the page.
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "Picture", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle );
        ImGui::SetItemKeyOwner( ImGuiKey_MouseWheelY );
        const bool isHovered{ ImGui::IsItemHovered() };
        const bool isClicked{ IsItemClickedInPlace() };
        const auto &io{ ImGui::GetIO() };
        const auto mouse{ io.MousePos };

        if ( isHovered && io.MouseWheel != 0.0f ) {
            const auto zoom{ glm::clamp( mMemoryZoom * glm::pow( kWheelStep, io.MouseWheel ), 1.0f, kMostMemoryZoom ) };
            ZoomAround( { mouse.x - start.x, mouse.y - start.y }, zoom, mMemoryOffset, mMemoryZoom );
        }

        if ( ImGui::IsItemActive() && ( ImGui::IsMouseDragging( ImGuiMouseButton_Left ) || ImGui::IsMouseDragging( ImGuiMouseButton_Middle ) ) ) {
            mMemoryOffset = { mMemoryOffset.x + io.MouseDelta.x, mMemoryOffset.y + io.MouseDelta.y };
        }

        mMemoryOffset = { glm::clamp( mMemoryOffset.x, size.x * ( 1.0f - mMemoryZoom ), 0.0f ), glm::clamp( mMemoryOffset.y, size.y * ( 1.0f - mMemoryZoom ), 0.0f ) };

        // The whole picture, most of which may be out of sight.
        const ImVec2 corner{ start.x + mMemoryOffset.x, start.y + mMemoryOffset.y };
        const ImVec2 whole{ size.x * mMemoryZoom, size.y * mMemoryZoom };
        const auto gap{ kBlockGap * mMemoryZoom };
        const auto perByte{ ( whole.y - gap * static_cast<f32>( mGraph.mBlockSizes.size() - 1 ) ) / static_cast<f32>( all ) };
        const auto perPass{ whole.x / static_cast<f32>( mGraph.mPasses.size() ) };
        eastl::vector<f32> tops{};
        f32 top{ corner.y };
        draw->PushClipRect( start, end, true );

        for ( const auto block: mGraph.mBlockSizes ) {
            const auto height{ static_cast<f32>( block ) * perByte };
            draw->AddRectFilled( { corner.x, top }, { corner.x + whole.x, top + height }, ImGui::GetColorU32( ImGuiCol_FrameBg ), 2.0f );
            tops.push_back( top );
            top += height + gap;
        }

        eastl::optional<u32> hovered{};

        for ( const auto index: GetFrameGraphStorages( mGraph ) ) {
            const auto &resource{ mGraph.mResources[index] };

            if ( resource.mBlock >= tops.size() ) {
                continue;
            }

            const ImVec2 minimum{ corner.x + static_cast<f32>( resource.mFirstPass ) * perPass, tops[resource.mBlock] + static_cast<f32>( resource.mOffset ) * perByte };
            const ImVec2 maximum{ corner.x + static_cast<f32>( resource.mLastPass + 1 ) * perPass, minimum.y + glm::max( static_cast<f32>( resource.mBytes ) * perByte, 1.0f ) };

            if ( maximum.x < start.x || minimum.x > end.x || maximum.y < start.y || minimum.y > end.y ) {
                continue;
            }

            const bool isSelected{ mResource && mGraph.mResources[*mResource].mHandle == resource.mHandle };
            draw->AddRectFilled( minimum, maximum, ImGui::GetColorU32( ToColor( kColors[index % kColors.size()], kAlpha ) ) );
            draw->AddRect( minimum, maximum, ImGui::GetColorU32( isSelected ? ImGuiCol_Text : ImGuiCol_WindowBg ), 0.0f, 0, isSelected ? 2.0f : 1.0f );

            // The name stays in sight as long as something of the image is.
            const auto inset{ fontSize * 0.3f };
            const ImVec2 seenMinimum{ glm::max( minimum.x, start.x ), glm::max( minimum.y, start.y ) };
            const ImVec2 seenMaximum{ glm::min( maximum.x, end.x ), glm::min( maximum.y, end.y ) };

            if ( seenMaximum.y - seenMinimum.y > fontSize * 1.1f && seenMaximum.x - seenMinimum.x > fontSize * 3.0f ) {
                DrawClipped( *draw, fontSize * 0.85f, { seenMinimum.x + inset, seenMinimum.y + inset * 0.5f }, seenMaximum.x - seenMinimum.x - inset * 2.0f, ImGui::GetColorU32( ImGuiCol_Text ), resource.mName );
            }

            if ( isHovered && mouse.x >= minimum.x && mouse.x < maximum.x && mouse.y >= minimum.y && mouse.y < maximum.y ) {
                hovered = index;
            }
        }

        draw->PopClipRect();

        if ( hovered ) {
            const auto &resource{ mGraph.mResources[*hovered] };
            const auto &first{ mGraph.mPasses[resource.mFirstPass].mName };
            const auto &last{ mGraph.mPasses[resource.mLastPass].mName };
            imgui::widget::TooltipText( string::Format( "{}  {}\n{} - {}", resource.mName, FormatMemory( resource.mBytes ), first, last ), 0.0f );

            if ( isClicked ) {
                SelectResource( *hovered );
            }
        }

        const auto next{ ImGui::GetCursorScreenPos() };

        if ( const auto request{ DrawZoomButtons( end, mMemoryZoom ) }; request.mShowsAll ) {
            mMemoryZoom = 1.0f;
        }
        else if ( request.mFactor != 1.0f ) {
            ZoomAround( { size.x * 0.5f, size.y * 0.5f }, glm::clamp( mMemoryZoom * request.mFactor, 1.0f, kMostMemoryZoom ), mMemoryOffset, mMemoryZoom );
        }

        ImGui::SetCursorScreenPos( next );
    }

    auto FrameGraphPanel::DrawResourceTable() -> void {
        enum Column : u32 {
            eName,
            eSize,
            eFormat,
            eMemory,
            eLives,
            eShares,
            eCount,
        };

        static constexpr ImGuiTableFlags kFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH };
        static constexpr eastl::array kNames{ "frame_graph_name", "frame_graph_size", "frame_graph_format", "frame_graph_memory", "frame_graph_lives", "frame_graph_shares" };
        static constexpr eastl::array kWidths{ 0.26f, 0.12f, 0.16f, 0.1f, 0.14f, 0.22f };

        if ( !ImGui::BeginTable( "Resources", eCount, kFlags ) ) {
            return;
        }

        for ( u32 column{}; column < eCount; ++column ) {
            const auto flags{ column == eMemory ? ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending
                              : column == eShares || column == eSize ? ImGuiTableColumnFlags_NoSort : ImGuiTableColumnFlags_None };
            ImGui::TableSetupColumn( MKT_LOC( kNames[column] ).c_str(), ImGuiTableColumnFlags_WidthStretch | flags, kWidths[column] );
        }

        ImGui::TableHeadersRow();
        auto storages{ GetFrameGraphStorages( mGraph ) };
        eastl::erase_if( storages, [this]( const u32 index ) { return !mSearch.PassFilter( mGraph.mResources[index].mName.c_str() ); } );

        if ( const auto *sort{ ImGui::TableGetSortSpecs() }; sort && sort->SpecsCount > 0 ) {
            const auto column{ sort->Specs->ColumnIndex };
            const bool isDescending{ sort->Specs->SortDirection == ImGuiSortDirection_Descending };
            eastl::stable_sort( storages.begin(), storages.end(), [&]( const u32 first, const u32 second ) {
                const auto &left{ mGraph.mResources[isDescending ? second : first] };
                const auto &right{ mGraph.mResources[isDescending ? first : second] };

                switch ( column ) {
                    case eName:
                        return left.mName < right.mName;
                    case eFormat:
                        return left.mFormat < right.mFormat;
                    case eLives:
                        return left.mFirstPass < right.mFirstPass;
                    default:
                        return left.mBytes < right.mBytes;
                }
            } );
        }

        eastl::optional<u32> clicked{};
        ImGuiListClipper clipper{};
        clipper.Begin( static_cast<int>( storages.size() ) );

        while ( clipper.Step() ) {
            for ( int row{ clipper.DisplayStart }; row < clipper.DisplayEnd; ++row ) {
                const auto index{ storages[static_cast<usize>( row )] };
                const auto &resource{ mGraph.mResources[index] };
                const bool isTexture{ resource.mType == FGResourceType::eTexture };
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID( static_cast<int>( index ) );

                if ( ImGui::Selectable( resource.mName.c_str(), mResource && mGraph.mResources[*mResource].mHandle == resource.mHandle, ImGuiSelectableFlags_SpanAllColumns ) ) {
                    clicked = index;
                }

                ImGui::PopID();
                const auto cell{ []( const eastl::string &text ) {
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted( text.c_str() );
                } };
                cell( isTexture ? string::Format( "{} x {}", resource.mSize.x, resource.mSize.y ) : eastl::string{} );
                cell( isTexture ? eastl::string{ rhi::GetFormatInfo( resource.mFormat ).mName } : MKT_LOC( "frame_graph_buffer" ) );
                cell( FormatMemory( resource.mBytes ) );
                cell( resource.mIsTransient ? string::Format( "{} - {}", resource.mFirstPass + 1, resource.mLastPass + 1 ) : MKT_LOC( resource.mIsImported ? "frame_graph_lives_outside" : "frame_graph_lives_always" ) );

                // Those with memory in common.
                eastl::string shares{};

                for ( const auto other: storages ) {
                    const auto &candidate{ mGraph.mResources[other] };

                    if ( other != index && resource.mBlock != kNone && candidate.mBlock == resource.mBlock &&
                         candidate.mOffset < resource.mOffset + resource.mBytes && resource.mOffset < candidate.mOffset + candidate.mBytes ) {
                        shares += shares.empty() ? candidate.mName : ", " + candidate.mName;
                    }
                }

                ImGui::TableNextColumn();
                imgui::widget::FittedText( shares.c_str() );
            }
        }

        ImGui::EndTable();

        if ( clicked ) {
            SelectResource( *clicked );
        }
    }

    // =================================================
    // Problems

    auto FrameGraphPanel::DrawProblems() -> void {
        const auto fontSize{ ImGui::GetFontSize() };
        const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ fontSize, fontSize } };
        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ fontSize * 0.5f, fontSize * 0.4f } };
        const auto problems{ FindFrameGraphProblems( mGraph, mNumbers ) };

        if ( ImGui::BeginChild( "Problems", {}, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            if ( problems.empty() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "frame_graph_no_problems" ).c_str() );
            }

            for ( usize index{}; index < problems.size(); ++index ) {
                const auto &problem{ problems[index] };
                ImGui::PushID( static_cast<int>( index ) );
                const auto &show{ MKT_LOC( "frame_graph_show_in_graph" ) };
                const auto buttonWidth{ ImGui::CalcTextSize( show.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
                const auto rightEdge{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
                const auto gainWidth{ ImGui::CalcTextSize( problem.mGain.c_str() ).x };
                const auto textEnd{ rightEdge - buttonWidth - gainWidth - fontSize * 2.0f };

                ImGui::AlignTextToFramePadding();
                ImGui::BeginGroup();
                ImGui::PushTextWrapPos( textEnd );
                ImGui::TextWrapped( "%s", problem.mTitle.c_str() );
                ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
                ImGui::TextWrapped( "%s", problem.mText.c_str() );
                ImGui::PopStyleColor();
                ImGui::PopTextWrapPos();
                ImGui::EndGroup();

                if ( !problem.mGain.empty() ) {
                    ImGui::SameLine( rightEdge - buttonWidth - gainWidth - fontSize );
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted( problem.mGain.c_str() );
                }

                if ( problem.mPass ) {
                    ImGui::SameLine( rightEdge - buttonWidth );

                    if ( ImGui::Button( show.c_str() ) ) {
                        SelectPass( *problem.mPass );
                        mTab = Tab::eGraph;
                    }
                }

                ImGui::Separator();
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
    }
}// namespace mikoto::editor
