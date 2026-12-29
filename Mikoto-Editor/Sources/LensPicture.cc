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
#include <imgui_internal.h>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/string.h>

#include <Application/LensPicture.hh>

#include <Core/String.hh>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Math/Math.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In font sizes.
    static constexpr f32 kPictureHeight{ 10.5f };
    static constexpr f32 kRingHeight{ 3.4f };
    static constexpr f32 kTextInset{ 1.2f };

    // The picture's height on the film of a camera with 24 x 36 mm.
    static constexpr f32 kFilmHeight{ 24.0f };

    /** The room of the picture, and what is drawn into it. */
    struct PictureArea {
        ImDrawList *mDraw{};
        ImVec2 mMinimum{};
        ImVec2 mMaximum{};
    };

    MKT_NODISCARD static auto GetFocalLength( const f32 fieldOfView ) -> f32 {
        return kFilmHeight * 0.5f / glm::tan( glm::radians( fieldOfView ) * 0.5f );
    }

    MKT_NODISCARD static auto GetFieldOfView( const f32 focalLength ) -> f32 {
        return glm::clamp( glm::degrees( glm::atan( kFilmHeight * 0.5f / focalLength ) * 2.0f ), kFieldOfViewRange.x, kFieldOfViewRange.y );
    }

    /** A gray between the picture's background and its text. */
    MKT_NODISCARD static auto GetGray( const f32 share ) -> ImU32 {
        return ImGui::GetColorU32( ImLerp( ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ), ImGui::GetStyleColorVec4( ImGuiCol_Text ), share ) );
    }

    MKT_NODISCARD static auto BeginPicture( const f32 height ) -> PictureArea {
        const auto minimum{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ glm::max( ImGui::GetContentRegionAvail().x, 1.0f ), ImGui::GetFontSize() * height };
        const PictureArea area{
            .mDraw = ImGui::GetWindowDrawList(),
            .mMinimum = minimum,
            .mMaximum = { minimum.x + size.x, minimum.y + size.y },
        };
        ImGui::Dummy( size );
        area.mDraw->AddRectFilled( area.mMinimum, area.mMaximum, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );
        area.mDraw->PushClipRect( area.mMinimum, area.mMaximum, true );
        return area;
    }

    static auto EndPicture( const PictureArea &area ) -> void {
        area.mDraw->PopClipRect();
    }

    /** The size of the view at the lower left, and the lens that shows as much at the right. */
    static auto DrawPictureTexts( const PictureArea &area, const LensView &view ) -> void {
        const auto inset{ ImGui::GetFontSize() * kTextInset };
        const auto top{ area.mMaximum.y - inset - ImGui::GetTextLineHeight() };
        const auto size{ view.mIsPerspective ? string::Format( "{:.0f}°", view.mFieldOfView ) : string::Format( fmt::runtime( MKT_LOC( "camera_view_high" ).c_str() ), view.mHeight ) };
        area.mDraw->AddText( { area.mMinimum.x + inset, top }, ImGui::GetColorU32( ImGuiCol_Text ), size.c_str() );

        if ( view.mIsPerspective ) {
            const auto lens{ string::Format( fmt::runtime( MKT_LOC( "camera_like_lens" ).c_str() ), GetFocalLength( view.mFieldOfView ) ) };
            area.mDraw->AddText( { area.mMaximum.x - inset - ImGui::CalcTextSize( lens.c_str() ).x, top }, GetGray( 0.75f ), lens.c_str() );
        }
    }

    // =================================================
    // Viewfinder

    // Somebody stands between buildings, in meters. The camera stands at the origin, as high as an eye, and looks along z.
    static constexpr f32 kEyeHeight{ 1.6f };
    static constexpr f32 kPersonDistance{ 5.2f };

    // Without perspective one looks down at it a little and from the side: what is farther away is drawn higher and to the right.
    static constexpr f32 kSlant{ 0.25f };
    static constexpr f32 kSlantFrom{ 6.0f };
    static constexpr f32 kFlatNearest{ 2.0f };
    static constexpr f32 kFlatFarthest{ 14.0f };

    /** A building, from its front to its back. */
    struct Block {
        f32 mLeft{};
        f32 mRight{};
        f32 mHeight{};
        f32 mFront{};
        f32 mBack{};
    };

    // The farthest first, since they are drawn over each other.
    static constexpr eastl::array kBlocks{
        Block{ 19.0f, 26.0f, 18.0f, 28.0f, 34.0f },
        Block{ -26.0f, -20.0f, 14.0f, 26.0f, 32.0f },
        Block{ -15.0f, -10.0f, 6.5f, 16.0f, 20.0f },
        Block{ 10.0f, 14.5f, 5.5f, 14.0f, 18.0f },
        Block{ -6.2f, -4.2f, 3.4f, 10.0f, 12.0f },
        Block{ 4.4f, 6.0f, 2.6f, 8.5f, 10.0f },
        Block{ 2.0f, 2.9f, 0.9f, 6.5f, 7.4f },
        Block{ -2.9f, -2.0f, 0.9f, 5.6f, 6.5f },
    };

    // The right half of a person from the neck to between the legs; the left one is its mirror image.
    static constexpr eastl::array kPerson{
        float2{ 0.06f, 1.46f }, float2{ 0.23f, 1.40f }, float2{ 0.27f, 1.10f }, float2{ 0.25f, 0.80f }, float2{ 0.19f, 0.80f },
        float2{ 0.18f, 1.12f }, float2{ 0.16f, 0.85f }, float2{ 0.15f, 0.00f }, float2{ 0.04f, 0.00f }, float2{ 0.02f, 0.72f },
    };
    static constexpr float2 kHead{ 0.0f, 1.62f };
    static constexpr float2 kHeadSize{ 0.115f, 0.14f };

    static auto DrawViewfinder( const LensView &view ) -> void {
        static constexpr f32 kReach{ 10'000.0f }; /**< how far outside of the picture a point may lie, in pixels */
        static constexpr f32 kSky{ 0.05f };
        static constexpr f32 kLine{ 0.18f };
        static constexpr f32 kSide{ 0.13f };
        static constexpr f32 kFront{ 0.25f };
        static constexpr f32 kEdge{ 0.03f };
        static constexpr f32 kLineSpacing{ 2.0f }; /**< of the ground's lines, in meters */
        static constexpr f32 kGroundWidth{ 90.0f };
        static constexpr i32 kGroundLines{ 15 }; /**< on each side */
        static constexpr eastl::array kDepths{ 1.2f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 13.0f, 17.0f, 23.0f, 32.0f, 50.0f, 90.0f };

        const auto area{ BeginPicture( kPictureHeight ) };
        auto &draw{ *area.mDraw };
        const auto height{ area.mMaximum.y - area.mMinimum.y };
        const ImVec2 middle{ ( area.mMinimum.x + area.mMaximum.x ) * 0.5f, ( area.mMinimum.y + area.mMaximum.y ) * 0.5f };
        const auto scale{ view.mIsPerspective ? height * 0.5f / glm::tan( glm::radians( view.mFieldOfView ) * 0.5f ) : height / glm::max( view.mHeight, 0.01f ) };

        const auto project{ [&]( const f32 x, const f32 y, const f32 z ) {
            const auto slant{ view.mIsPerspective ? 0.0f : ( z - kSlantFrom ) * kSlant };
            const auto factor{ view.mIsPerspective ? scale / z : scale };
            return ImVec2{ glm::clamp( middle.x + ( x + slant ) * factor, -kReach, kReach ), glm::clamp( middle.y + ( kEyeHeight - y - slant ) * factor, -kReach, kReach ) };
        } };

        // The ground, up to the horizon.
        if ( view.mIsPerspective ) {
            draw.AddRectFilled( area.mMinimum, { area.mMaximum.x, middle.y }, GetGray( kSky ) );
        }

        const auto line{ GetGray( kLine ) };
        const auto nearest{ view.mIsPerspective ? kDepths.front() : kFlatNearest };
        const auto farthest{ view.mIsPerspective ? kDepths.back() : kFlatFarthest };

        for ( const auto depth: kDepths ) {
            if ( depth >= nearest && depth <= farthest ) {
                draw.AddLine( project( -kGroundWidth, 0.0f, depth ), project( kGroundWidth, 0.0f, depth ), line );
            }
        }

        for ( i32 index{ -kGroundLines }; index <= kGroundLines; ++index ) {
            const auto x{ static_cast<f32>( index ) * kLineSpacing };
            draw.AddLine( project( x, 0.0f, nearest ), project( x, 0.0f, farthest ), line );
        }

        const auto fill{ [&]( const eastl::array<ImVec2, 4> &corners, const f32 gray ) {
            draw.AddQuadFilled( corners[0], corners[1], corners[2], corners[3], GetGray( gray ) );
            draw.AddQuad( corners[0], corners[1], corners[2], corners[3], GetGray( kEdge ) );
        } };

        for ( const auto &[left, right, top, front, back]: kBlocks ) {
            if ( !view.mIsPerspective && front > kFlatFarthest ) {
                continue;
            }

            // The side that faces the middle, and the roof if it can be seen.
            const auto side{ view.mIsPerspective && left > 0.0f ? left : right };
            fill( { project( side, top, front ), project( side, top, back ), project( side, 0.0f, back ), project( side, 0.0f, front ) }, kSide );

            if ( !view.mIsPerspective || top < kEyeHeight ) {
                fill( { project( left, top, back ), project( right, top, back ), project( right, top, front ), project( left, top, front ) }, kSide );
            }

            fill( { project( left, top, front ), project( right, top, front ), project( right, 0.0f, front ), project( left, 0.0f, front ) }, kFront );
        }

        // Clockwise, as the edges' smoothing needs it.
        eastl::array<ImVec2, kPerson.size() * 2> outline{};

        for ( usize index{}; index < kPerson.size(); ++index ) {
            outline[index] = project( kPerson[index].x, kPerson[index].y, kPersonDistance );
            outline[outline.size() - 1 - index] = project( -kPerson[index].x, kPerson[index].y, kPersonDistance );
        }

        const auto accent{ imgui::GetColorU32( imgui::ThemeColor::eAccent ) };
        const auto meter{ view.mIsPerspective ? scale / kPersonDistance : scale };
        draw.AddConcavePolyFilled( outline.data(), static_cast<i32>( outline.size() ), accent );
        draw.AddEllipseFilled( project( kHead.x, kHead.y, kPersonDistance ), { kHeadSize.x * meter, kHeadSize.y * meter }, accent );

        // The corners of a viewfinder.
        const auto margin{ ImGui::GetFontSize() * 0.6f };
        const auto length{ ImGui::GetFontSize() * 0.9f };
        const auto text{ ImGui::GetColorU32( ImGuiCol_Text ) };

        for ( const auto &[x, y, directionX, directionY]: {
                  ImVec4{ area.mMinimum.x + margin, area.mMinimum.y + margin, 1.0f, 1.0f },
                  ImVec4{ area.mMaximum.x - margin, area.mMinimum.y + margin, -1.0f, 1.0f },
                  ImVec4{ area.mMinimum.x + margin, area.mMaximum.y - margin, 1.0f, -1.0f },
                  ImVec4{ area.mMaximum.x - margin, area.mMaximum.y - margin, -1.0f, -1.0f },
              } ) {
            const eastl::array corner{ ImVec2{ x + length * directionX, y }, ImVec2{ x, y }, ImVec2{ x, y + length * directionY } };
            draw.AddPolyline( corner.data(), static_cast<i32>( corner.size() ), text, 1.5f );
        }

        DrawPictureTexts( area, view );
        EndPicture( area );
    }

    // =================================================
    // From above

    /** A filled piece of a circle that fades out toward its rim. */
    static auto DrawFadingPie( ImDrawList &draw, const ImVec2 &center, const f32 radius, const f32 halfAngle, const ImU32 inner ) -> void {
        static constexpr i32 kSegments{ 48 };
        const auto outer{ inner & ~IM_COL32_A_MASK };
        const auto whitePixel{ ImGui::GetDrawListSharedData()->TexUvWhitePixel };
        const auto first{ static_cast<ImDrawIdx>( draw._VtxCurrentIdx ) };
        draw.PrimReserve( kSegments * 3, kSegments + 2 );
        draw.PrimWriteVtx( center, whitePixel, inner );

        for ( i32 index{}; index <= kSegments; ++index ) {
            const auto angle{ glm::mix( -halfAngle, halfAngle, static_cast<f32>( index ) / kSegments ) };
            draw.PrimWriteVtx( { center.x + glm::cos( angle ) * radius, center.y + glm::sin( angle ) * radius }, whitePixel, outer );
        }

        for ( i32 index{}; index < kSegments; ++index ) {
            draw.PrimWriteIdx( first );
            draw.PrimWriteIdx( static_cast<ImDrawIdx>( first + 1 + index ) );
            draw.PrimWriteIdx( static_cast<ImDrawIdx>( first + 2 + index ) );
        }
    }

    static auto DrawFromAbove( const LensView &view ) -> void {
        static constexpr f32 kFill{ 0.35f };
        static constexpr f32 kWeakest{ 0.08f };
        static constexpr f32 kRing{ 0.10f };
        static constexpr i32 kRings{ 4 };
        static constexpr i32 kPieces{ 24 }; /**< of a line that fades out */
        static constexpr f32 kBand{ 0.3f }; /**< half of the view without perspective, as a share of the picture's height */
        static constexpr f32 kArc{ 4.6f };  /**< in font sizes */

        const auto area{ BeginPicture( kPictureHeight ) };
        auto &draw{ *area.mDraw };
        const auto fontSize{ ImGui::GetFontSize() };
        const ImVec2 eye{ area.mMinimum.x + fontSize * 1.6f, ( area.mMinimum.y + area.mMaximum.y ) * 0.5f };
        const auto radius{ glm::max( area.mMaximum.x - eye.x, 1.0f ) };
        const auto ring{ GetGray( kRing ) };

        for ( i32 index{ 1 }; index <= kRings; ++index ) {
            draw.AddCircle( eye, radius * static_cast<f32>( index ) / kRings, ring );
        }

        const auto drawFading{ [&]( const ImVec2 &from, const ImVec2 &to ) {
            for ( i32 index{}; index < kPieces; ++index ) {
                const auto begin{ static_cast<f32>( index ) / kPieces };
                const auto end{ static_cast<f32>( index + 1 ) / kPieces };
                draw.AddLine( ImLerp( from, to, begin ), ImLerp( from, to, end ), imgui::GetColorU32( imgui::ThemeColor::eAccent, glm::mix( 1.0f, kWeakest, begin ) ), 1.5f );
            }
        } };

        const auto inner{ imgui::GetColorU32( imgui::ThemeColor::eAccent, kFill ) };
        const auto text{ ImGui::GetColorU32( ImGuiCol_Text ) };

        if ( view.mIsPerspective ) {
            const auto half{ glm::radians( view.mFieldOfView ) * 0.5f };
            const ImVec2 reach{ glm::cos( half ) * radius, glm::sin( half ) * radius };
            DrawFadingPie( draw, eye, radius, half, inner );
            drawFading( eye, { eye.x + reach.x, eye.y - reach.y } );
            drawFading( eye, { eye.x + reach.x, eye.y + reach.y } );
            draw.PathArcTo( eye, fontSize * kArc, -half, half );
            draw.PathStroke( text, 1.5f );
        }
        else {
            const auto half{ ( area.mMaximum.y - area.mMinimum.y ) * kBand };
            const auto outer{ inner & ~IM_COL32_A_MASK };
            draw.AddRectFilledMultiColor( { eye.x, eye.y - half }, { area.mMaximum.x, eye.y + half }, inner, outer, outer, inner );
            drawFading( { eye.x, eye.y - half }, { area.mMaximum.x, eye.y - half } );
            drawFading( { eye.x, eye.y + half }, { area.mMaximum.x, eye.y + half } );
        }

        draw.AddCircleFilled( eye, fontSize * 0.25f, text );
        DrawPictureTexts( area, view );
        EndPicture( area );
    }

    // =================================================
    // The ring of a lens

    // In millimeters.
    static constexpr eastl::array kNamedLengths{ 8.0f, 10.0f, 14.0f, 18.0f, 24.0f, 35.0f, 50.0f, 70.0f, 85.0f, 105.0f, 135.0f, 200.0f, 300.0f, 400.0f, 600.0f, 800.0f };
    static constexpr eastl::array kOtherLengths{ 9.0f, 12.0f, 16.0f, 20.0f, 21.0f, 28.0f, 32.0f, 40.0f, 45.0f, 55.0f, 60.0f, 78.0f, 95.0f, 120.0f, 150.0f, 165.0f, 180.0f, 225.0f, 250.0f, 275.0f, 350.0f, 450.0f, 500.0f, 550.0f, 700.0f };

    /** How the ring stands: it is seen from the side, so what is painted on it moves closer together toward its ends. */
    struct LensRing {
        f32 mMiddle{};
        f32 mRadius{ 1.0f };
        f32 mTurn{ 1.0f };   /**< how far it turns until the length is 2.72 times as large: even turns multiply the length */
        f32 mTurned{}; /**< the natural logarithm of the length at the needle */

        MKT_NODISCARD auto GetAngle( const f32 length ) const -> f32 {
            return ( glm::log( length ) - mTurned ) * mTurn;
        }

        MKT_NODISCARD auto GetPlace( const f32 angle ) const -> f32 {
            return mMiddle + glm::sin( angle ) * mRadius;
        }
    };

    // It glides to a length that was set elsewhere, and follows the mouse at once.
    static auto TurnRing( const ImGuiID id, const f32 target, const bool isHeld ) -> f32 {
        static constexpr f32 kPace{ 14.0f }; /**< per second */

        auto *turned{ ImGui::GetStateStorage()->GetFloatRef( id, target ) };
        *turned = isHeld ? target : glm::mix( *turned, target, 1.0f - glm::exp( -kPace * ImGui::GetIO().DeltaTime ) );
        return *turned;
    }

    // Dragging turns it, and a click on a length brings that one to the needle.
    // @returns The length it was turned to, 0 while nobody does.
    static auto UseRing( const LensRing &ring, const f32 focalLength ) -> f32 {
        static constexpr f32 kReach{ 1.2f }; /**< how far from a mark a click still counts, in font sizes */

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
            const auto turn{ ImGui::GetIO().MouseDelta.x / ( ring.mRadius * ring.mTurn ) };
            return turn != 0.0f ? focalLength * glm::exp( -turn ) : 0.0f;
        }

        if ( !ImGui::IsItemDeactivated() || ImGui::IsMouseDragPastThreshold( ImGuiMouseButton_Left ) ) {
            return 0.0f;
        }

        f32 nearest{};
        auto distance{ ImGui::GetFontSize() * kReach };

        for ( const auto length: kNamedLengths ) {
            const auto angle{ ring.GetAngle( length ) };
            const auto away{ glm::abs( ring.GetPlace( angle ) - ImGui::GetIO().MousePos.x ) };

            if ( glm::abs( angle ) < glm::half_pi<f32>() && away < distance ) {
                nearest = length;
                distance = away;
            }
        }

        return nearest;
    }

    static auto DrawRing( const PictureArea &area, const LensRing &ring ) -> void {
        // In font sizes.
        static constexpr f32 kTop{ 0.5f };
        static constexpr f32 kLong{ 0.75f };
        static constexpr f32 kShort{ 0.4f };
        static constexpr f32 kNames{ 1.4f };
        static constexpr f32 kGap{ 0.5f }; /**< between two of them */
        static constexpr f32 kGrip{ 0.55f };
        static constexpr float2 kNeedle{ 0.32f, 1.1f };

        static constexpr f32 kTick{ 0.45f };
        static constexpr f32 kName{ 0.65f };
        static constexpr f32 kRidge{ 0.22f };
        static constexpr f32 kRidgeStep{ 0.07f }; /**< of the grip, in radians */
        static constexpr f32 kShade{ 0.45f };     /**< at the ends, where the ring turns away */

        auto &draw{ *area.mDraw };
        const auto fontSize{ ImGui::GetFontSize() };
        const auto top{ area.mMinimum.y + fontSize * kTop };

        const auto drawMark{ [&]( const f32 length, const f32 height ) {
            const auto angle{ ring.GetAngle( length ) };

            if ( glm::abs( angle ) < glm::half_pi<f32>() ) {
                const auto x{ ring.GetPlace( angle ) };
                draw.AddLine( { x, top }, { x, top + fontSize * height }, GetGray( kTick * glm::cos( angle ) ) );
            }
        } };

        for ( const auto length: kOtherLengths ) {
            drawMark( length, kShort );
        }

        for ( const auto length: kNamedLengths ) {
            drawMark( length, kLong );
        }

        // From the needle outward. A name that would touch the one before it is left out, and with it all behind it.
        const auto drawNames{ [&]( const i32 first, const i32 step ) {
            f32 previous{ -FLT_MAX };

            for ( auto index{ first }; index >= 0 && index < static_cast<i32>( kNamedLengths.size() ); index += step ) {
                const auto length{ kNamedLengths[static_cast<usize>( index )] };
                const auto angle{ ring.GetAngle( length ) };
                const auto name{ string::Format( "{:.0f}", length ) };
                const auto half{ ImGui::CalcTextSize( name.c_str() ).x * 0.5f };
                const auto x{ ring.GetPlace( angle ) };
                const auto away{ ( x - ring.mMiddle ) * static_cast<f32>( step ) };

                if ( glm::abs( angle ) >= glm::half_pi<f32>() || away - half < previous + fontSize * kGap ) {
                    return;
                }

                previous = away + half;
                draw.AddText( { x - half, area.mMinimum.y + fontSize * kNames }, glm::abs( away ) < fontSize ? ImGui::GetColorU32( ImGuiCol_Text ) : GetGray( kName * glm::cos( angle ) ), name.c_str() );
            }
        } };
        const auto *next{ eastl::lower_bound( kNamedLengths.begin(), kNamedLengths.end(), glm::exp( ring.mTurned ) ) };
        const auto first{ static_cast<i32>( next - kNamedLengths.begin() ) };
        drawNames( first, 1 );
        drawNames( first - 1, -1 );

        // The grip along its lower edge.
        const auto lowest{ -glm::half_pi<f32>() + kRidgeStep - glm::mod( ring.mTurned * ring.mTurn, kRidgeStep ) };

        for ( auto angle{ lowest }; angle < glm::half_pi<f32>(); angle += kRidgeStep ) {
            const auto x{ ring.GetPlace( angle ) };
            draw.AddLine( { x, area.mMaximum.y - fontSize * kGrip }, { x, area.mMaximum.y }, GetGray( kRidge * glm::cos( angle ) ) );
        }

        const auto shade{ ImGui::GetColorU32( ImVec4{ 0.0f, 0.0f, 0.0f, kShade } ) };
        draw.AddRectFilledMultiColor( area.mMinimum, { ring.mMiddle, area.mMaximum.y }, shade, 0, 0, shade );
        draw.AddRectFilledMultiColor( { ring.mMiddle, area.mMinimum.y }, area.mMaximum, 0, shade, shade, 0 );

        const ImVec2 tip{ ring.mMiddle, area.mMinimum.y + fontSize * ( kTop * 0.5f + kNeedle.y ) };
        draw.AddTriangleFilled( { tip.x - fontSize * kNeedle.x, tip.y - fontSize * kNeedle.y }, { tip.x + fontSize * kNeedle.x, tip.y - fontSize * kNeedle.y }, tip, imgui::GetColorU32( imgui::ThemeColor::eAccent ) );
    }

    static auto DrawLensRing( const LensView &view ) -> eastl::optional<f32> {
        static constexpr f32 kSpread{ 12.8f }; /**< from a length to one 2.72 times as large, in font sizes */

        const auto area{ BeginPicture( kRingHeight ) };
        const auto radius{ glm::max( ( area.mMaximum.x - area.mMinimum.x ) * 0.5f, 1.0f ) };
        auto focalLength{ GetFocalLength( view.mFieldOfView ) };
        LensRing ring{
            .mMiddle = ( area.mMinimum.x + area.mMaximum.x ) * 0.5f,
            .mRadius = radius,
            .mTurn = ImGui::GetFontSize() * kSpread / radius,
            .mTurned = glm::log( focalLength ),
        };
        imgui::widget::PlacedButton( "##LensRing", area.mMinimum, area.mMaximum );

        if ( ImGui::IsItemHovered() || ImGui::IsItemActive() ) {
            ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
        }

        eastl::optional<f32> turned{};

        if ( const auto length{ UseRing( ring, focalLength ) }; length > 0.0f ) {
            turned = GetFieldOfView( length );
            focalLength = GetFocalLength( *turned );
        }

        ring.mTurned = TurnRing( ImGui::GetID( "##LensRingTurned" ), glm::log( focalLength ), ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) );
        DrawRing( area, ring );
        EndPicture( area );
        return turned;
    }

    auto DrawLensPicture( const LensPicture picture, const LensView &view ) -> eastl::optional<f32> {
        if ( picture == LensPicture::eViewfinder ) {
            DrawViewfinder( view );
        }
        else if ( picture == LensPicture::eFromAbove ) {
            DrawFromAbove( view );
        }
        else if ( picture == LensPicture::eFocalLengths && view.mIsPerspective ) {
            return DrawLensRing( view );
        }

        return {};
    }
}// namespace mikoto::editor
