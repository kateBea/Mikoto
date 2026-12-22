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

#include <charconv>
#include <cmath>
#include <limits>

#include <EASTL/array.h>

#include <imgui.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Core/String.hh>
#include <Text/LocalizationService.hh>

#include <Application/ModalTransform.hh>

namespace mikoto::editor {

    // Clip-space w below this is behind the eye: axis lines are cut there before projecting.
    static constexpr core::f32 kNearClipW{ 1e-3f };

    // Half the length of a drawn axis line, metres: long enough to cross any view.
    static constexpr core::f32 kAxisLineLength{ 10000.0f };
    static constexpr core::f32 kAxisLineThickness{ 2.0f };

    // A line and a plane or axis this close to parallel give no usable crossing.
    static constexpr core::f32 kParallelTolerance{ 1e-6f };

    // The mouse within this many pixels of the pivot when scaling starts: the factor follows the
    // horizontal motion instead, at kScalePerPixel per pixel.
    static constexpr core::f32 kMinScaleRadius{ 4.0f };
    static constexpr core::f32 kScalePerPixel{ 0.01f };

    // Typed values are short numbers.
    static constexpr core::usize kMaxTypedLength{ 16 };

    static constexpr core::f32 kDashLength{ 6.0f };
    static constexpr core::f32 kPivotRadius{ 3.5f };
    static constexpr core::f32 kStatusPadding{ 6.0f };
    static constexpr core::f32 kStatusMargin{ 12.0f };

    // X, Y and Z as the gizmo colours them, and the faint guide to the mouse.
    static constexpr eastl::array<ImU32, 3> kAxisColors{ IM_COL32( 230, 72, 72, 255 ), IM_COL32( 110, 200, 70, 255 ), IM_COL32( 70, 130, 240, 255 ) };
    static constexpr ImU32 kGuideColor{ IM_COL32( 230, 230, 230, 160 ) };
    static constexpr ImU32 kStatusBackground{ IM_COL32( 16, 18, 22, 210 ) };
    static constexpr ImU32 kStatusText{ IM_COL32( 240, 240, 240, 255 ) };

    static constexpr eastl::array<core::cstr, 3> kAxisNames{ "X", "Y", "Z" };
    static constexpr eastl::array<ImGuiKey, 3> kAxisKeys{ ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z };

    // Clip-space position of a world point.
    static auto ToClip( const ModalTransformView &view, const core::float3 &point ) -> core::float4 {
        return view.mProjection * view.mView * core::float4{ point, 1.0f };
    }

    // Screen pixels of a clip-space point in front of the eye; NDC y points up, screen y down.
    static auto ClipToScreen( const ModalTransformView &view, const core::float4 &clip ) -> core::float2 {
        const core::float2 ndc{ clip.x / clip.w, clip.y / clip.w };
        return { view.mViewport.x + ( ndc.x * 0.5f + 0.5f ) * view.mViewport.z, view.mViewport.y + ( 0.5f - ndc.y * 0.5f ) * view.mViewport.w };
    }

    static auto ToScreen( const ModalTransformView &view, const core::float3 &point, core::float2 &screen ) -> bool {
        const auto clip{ ToClip( view, point ) };

        if ( clip.w < kNearClipW ) {
            return false;
        }

        screen = ClipToScreen( view, clip );
        return true;
    }

    auto ProjectToScreen( const ModalTransformView &view, const core::float3 &point, core::float2 &screen ) -> bool {
        return ToScreen( view, point, screen );
    }

    // The world line under a screen point, through the near and far planes ( as the viewport's
    // picking ray is made ).
    static auto GetMouseLine( const ModalTransformView &view, const core::float2 &mouse, core::float3 &origin, core::float3 &direction ) -> bool {
        const auto &rect{ view.mViewport };

        if ( rect.z <= 0.0f || rect.w <= 0.0f ) {
            return false;
        }

        const core::float2 cursor{ mouse.x, rect.y + rect.w - ( mouse.y - rect.y ) };
        const auto nearPoint{ glm::unProjectZO( core::float3{ cursor, 0.0f }, view.mView, view.mProjection, rect ) };
        const auto farPoint{ glm::unProjectZO( core::float3{ cursor, 1.0f }, view.mView, view.mProjection, rect ) };
        origin = nearPoint;
        direction = farPoint - nearPoint;
        const auto lengthSquared{ glm::dot( direction, direction ) };
        return lengthSquared > 0.0f && std::isfinite( lengthSquared );
    }

    // The camera's viewing direction in the world: view space looks down -Z.
    static auto GetForward( const ModalTransformView &view ) -> core::float3 {
        return glm::normalize( -core::float3{ view.mView[0][2], view.mView[1][2], view.mView[2][2] } );
    }

    // Parameter s of the point on the axis ( origin + s * axis ) closest to a line:
    //   s = ( b e - c d ) / ( a c - b^2 ),  a = u.u, b = u.v, c = v.v, d = u.w, e = v.w,  w = axis origin - line origin.
    static auto ClosestOnAxis( const core::float3 &axisOrigin, const core::float3 &axis, const core::float3 &lineOrigin, const core::float3 &line,
        core::f32 &s ) -> bool {
        const auto w{ axisOrigin - lineOrigin };
        const auto a{ glm::dot( axis, axis ) };
        const auto b{ glm::dot( axis, line ) };
        const auto c{ glm::dot( line, line ) };
        const auto d{ glm::dot( axis, w ) };
        const auto e{ glm::dot( line, w ) };
        const auto denominator{ a * c - b * b };

        if ( denominator <= kParallelTolerance * a * c ) {
            return false;
        }

        s = ( b * e - c * d ) / denominator;
        return true;
    }

    // Where a line crosses the plane through @p point with normal @p normal.
    static auto HitPlane( const core::float3 &point, const core::float3 &normal, const core::float3 &origin, const core::float3 &direction,
        core::float3 &hit ) -> bool {
        const auto denominator{ glm::dot( normal, direction ) };

        if ( glm::abs( denominator ) <= kParallelTolerance * glm::length( direction ) ) {
            return false;
        }

        hit = origin + direction * ( glm::dot( normal, point - origin ) / denominator );
        return true;
    }

    // An angle wrapped into ( -pi, pi ].
    static auto WrapAngle( core::f32 radians ) -> core::f32 {
        return std::remainder( radians, glm::two_pi<core::f32>() );
    }

    auto ModalTransform::GetPressedKind() -> eastl::optional<ModalTransformKind> {
        if ( ImGui::IsKeyPressed( ImGuiKey_G, false ) ) {
            return ModalTransformKind::eMove;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_R, false ) ) {
            return ModalTransformKind::eRotate;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_S, false ) ) {
            return ModalTransformKind::eScale;
        }

        return eastl::nullopt;
    }

    // The lowest of the box's corners along up, from the frame's origin ( turned and scaled as
    // the frame is ), then the origin that puts it on the point:  origin = point - up * min_i( R c_i . up ).
    auto RestOnSurface( const core::float4x4 &frame, const core::float3 &boundsMinimum, const core::float3 &boundsMaximum,
        const core::float3 &point, const core::float3 &up ) -> core::float4x4 {
        const core::float3x3 linear{ frame };
        auto lowest{ std::numeric_limits<core::f32>::max() };

        for ( core::u32 corner{}; corner < 8; ++corner ) {
            const core::float3 local{ ( corner & 1u ) ? boundsMaximum.x : boundsMinimum.x, ( corner & 2u ) ? boundsMaximum.y : boundsMinimum.y,
                ( corner & 4u ) ? boundsMaximum.z : boundsMinimum.z };
            lowest = glm::min( lowest, glm::dot( linear * local, up ) );
        }

        auto result{ frame };
        result[3] = core::float4{ point - up * lowest, 1.0f };
        return result;
    }

    auto ModalTransform::Begin( ModalTransformKind kind, const core::float4x4 &frame, const core::float2 &mouse, const core::float3 &boundsMinimum,
        const core::float3 &boundsMaximum ) -> void {
        mBoundsMinimum = boundsMinimum;
        mBoundsMaximum = boundsMaximum;
        mStart = mFrame = frame;
        mActive = true;
        Restart( kind, mouse );
    }

    auto ModalTransform::Restart( ModalTransformKind kind, const core::float2 &mouse ) -> void {
        mKind = kind;
        mFrame = mStart;
        mStartMouse = mouse;
        mMoved = {};
        mValue = kind == ModalTransformKind::eScale ? 1.0f : 0.0f;
        mScreenAngle = 0.0f;
        mTracking = false;
        mOnSurface = false;
        mTyped.clear();
        mConstraint = Constraint::eNone;
        mLocal = false;
    }

    auto ModalTransform::Reset() -> void {
        mActive = false;
        mTyped.clear();
    }

    auto ModalTransform::Update( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap,
        const SurfaceProbe &probe ) -> State {
        if ( !mActive ) {
            return State::eCancelled;
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Escape, false ) || ImGui::IsMouseClicked( ImGuiMouseButton_Right ) ) {
            mFrame = mStart;
            mActive = false;
            return State::eCancelled;
        }

        if ( const auto kind{ GetPressedKind() } ) {
            Restart( *kind, mouse );
        }

        ReadKeys();

        // Shift without an axis key slides over surfaces; with one it picks a plane instead.
        const bool sliding{ mKind == ModalTransformKind::eMove && mConstraint == Constraint::eNone && mTyped.empty() &&
                            ImGui::GetIO().KeyShift && probe };
        mOnSurface = sliding && EvaluateSurface( view, mouse, probe );

        if ( !mOnSurface ) {
            Evaluate( view, mouse, snapping, snap );
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Enter, false ) || ImGui::IsKeyPressed( ImGuiKey_KeypadEnter, false ) ||
             ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
            mActive = false;
            return State::eConfirmed;
        }

        return State::eRunning;
    }

    // X, Y, Z: that axis, then the actor's own, then none ( scaling is always along the actor's
    // own ). With Shift: the plane across it, then none. Digits, a point and a minus type a value.
    auto ModalTransform::ReadKeys() -> void {
        const bool shift{ ImGui::GetIO().KeyShift };

        for ( core::u32 axis{}; axis < kAxisKeys.size(); ++axis ) {
            if ( !ImGui::IsKeyPressed( kAxisKeys[axis], false ) ) {
                continue;
            }

            const bool same{ mAxis == axis };

            if ( shift ) {
                const bool again{ same && mConstraint == Constraint::ePlane };
                mConstraint = again ? Constraint::eNone : Constraint::ePlane;
                mAxis = axis;
                mLocal = false;
            }
            else if ( same && mConstraint == Constraint::eAxis ) {
                const bool toLocal{ !mLocal && mKind != ModalTransformKind::eScale };
                mConstraint = toLocal ? Constraint::eAxis : Constraint::eNone;
                mLocal = toLocal;
            }
            else {
                mConstraint = Constraint::eAxis;
                mAxis = axis;
                mLocal = false;
            }
        }

        for ( const auto character: ImGui::GetIO().InputQueueCharacters ) {
            if ( character == '-' ) {
                mTyped = !mTyped.empty() && mTyped.front() == '-' ? mTyped.substr( 1 ) : "-" + mTyped;
            }
            else if ( ( ( character >= '0' && character <= '9' ) || character == '.' ) && mTyped.size() < kMaxTypedLength ) {
                mTyped.push_back( static_cast<char>( character ) );
            }
        }

        if ( ImGui::IsKeyPressed( ImGuiKey_Backspace ) && !mTyped.empty() ) {
            mTyped.pop_back();
        }
    }

    auto ModalTransform::GetTypedValue() const -> eastl::optional<core::f32> {
        core::f32 value{};
        const auto *first{ mTyped.data() };
        const auto *last{ first + mTyped.size() };
        const auto [end, error]{ std::from_chars( first, last, value ) };

        if ( mTyped.empty() || error != std::errc{} || end != last ) {
            return eastl::nullopt;
        }

        return value;
    }

    auto ModalTransform::GetAxis( core::u32 index ) const -> core::float3 {
        core::float3 axis{};
        axis[index] = 1.0f;

        if ( mLocal ) {
            const core::float3 own{ mStart[index] };
            const auto length{ glm::length( own ) };
            return length > 0.0f ? own / length : axis;
        }

        return axis;
    }

    auto ModalTransform::Evaluate( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void {
        switch ( mKind ) {
            case ModalTransformKind::eMove:
                EvaluateMove( view, mouse, snapping, snap );
                break;
            case ModalTransformKind::eRotate:
                EvaluateRotate( view, mouse, snapping, snap );
                break;
            case ModalTransformKind::eScale:
                EvaluateScale( view, mouse, snapping, snap );
                break;
        }
    }

    // Free moves slide across the view through the pivot; an axis follows the point on it nearest
    // the mouse; a plane follows where the mouse meets it. A typed value moves along the axis
    // ( along X with no axis, as Blender does, or the plane's first axis ).
    auto ModalTransform::EvaluateMove( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void {
        const core::float3 pivot{ mStart[3] };
        core::float3 moved{ mMoved };

        if ( const auto typed{ GetTypedValue() } ) {
            const auto axis{ mConstraint == Constraint::eAxis ? mAxis : mConstraint == Constraint::ePlane ? ( mAxis + 1 ) % 3 : 0u };
            moved = GetAxis( axis ) * *typed;
            snapping = false;
        }
        else {
            core::float3 startOrigin{}, startLine{}, origin{}, line{};

            if ( !GetMouseLine( view, mStartMouse, startOrigin, startLine ) || !GetMouseLine( view, mouse, origin, line ) ) {
                return;
            }

            if ( mConstraint == Constraint::eAxis ) {
                const auto axis{ GetAxis( mAxis ) };
                core::f32 from{}, to{};

                if ( ClosestOnAxis( pivot, axis, startOrigin, startLine, from ) && ClosestOnAxis( pivot, axis, origin, line, to ) ) {
                    // Along the actor's own axis the world grid doesn't line up: step from the start.
                    const bool stepAlong{ snapping && ( mLocal || !snap.mWorldGrid ) };
                    moved = axis * ( stepAlong ? SnapToStep( to - from, snap.mMove ) : to - from );
                    snapping = snapping && !stepAlong;
                }
            }
            else {
                const auto normal{ mConstraint == Constraint::ePlane ? GetAxis( mAxis ) : GetForward( view ) };
                core::float3 from{}, to{};

                if ( HitPlane( pivot, normal, startOrigin, startLine, from ) && HitPlane( pivot, normal, origin, line, to ) ) {
                    moved = to - from;
                }
            }
        }

        const auto position{ snapping ? SnapMove( pivot, pivot + moved, snap ) : pivot + moved };
        mMoved = position - pivot;
        mFrame = mStart;
        mFrame[3] = core::float4{ position, 1.0f };
    }

    auto ModalTransform::EvaluateSurface( const ModalTransformView &view, const core::float2 &mouse, const SurfaceProbe &probe ) -> bool {
        core::float3 origin{}, line{};
        const auto hit{ GetMouseLine( view, mouse, origin, line ) ? probe( origin, line ) : eastl::nullopt };

        if ( !hit ) {
            return false;
        }

        mFrame = RestOnSurface( mStart, mBoundsMinimum, mBoundsMaximum, hit->mPosition, hit->mNormal );
        mMoved = core::float3{ mFrame[3] } - core::float3{ mStart[3] };
        return true;
    }

    // The angle the mouse sweeps about the pivot on screen, about the view axis or the chosen
    // one. Screen y points down, so a sweep that reads clockwise there has a positive atan2; a
    // positive turn about an axis pointing at the viewer looks anticlockwise, hence
    //   angle = -sweep * sign( axis . towardViewer ).
    auto ModalTransform::EvaluateRotate( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void {
        const core::float3 pivot{ mStart[3] };
        const auto towardViewer{ -GetForward( view ) };
        const auto axis{ mConstraint == Constraint::eNone ? towardViewer : GetAxis( mAxis ) };
        core::float2 center{ view.mViewport.x + view.mViewport.z * 0.5f, view.mViewport.y + view.mViewport.w * 0.5f };
        ToScreen( view, pivot, center );

        const auto offset{ mouse - center };
        const auto angle{ std::atan2( offset.y, offset.x ) };

        if ( !mTracking ) {
            const auto startOffset{ mStartMouse - center };
            mPreviousAngle = std::atan2( startOffset.y, startOffset.x );
            mTracking = true;
        }

        mScreenAngle += WrapAngle( angle - mPreviousAngle );
        mPreviousAngle = angle;

        const auto facing{ glm::dot( axis, towardViewer ) >= 0.0f ? 1.0f : -1.0f };
        auto degrees{ glm::degrees( -mScreenAngle * facing ) };

        if ( const auto typed{ GetTypedValue() } ) {
            degrees = *typed;
        }
        else if ( snapping ) {
            degrees = SnapToStep( degrees, snap.mRotate );
        }

        mValue = degrees;
        mFrame = glm::rotate( core::float4x4{ 1.0f }, glm::radians( degrees ), axis ) * mStart;
        mFrame[3] = mStart[3];
    }

    // The factor is the mouse's distance from the pivot over its distance when scaling began, so
    // pulling away grows and pushing in shrinks. Scaling is along the actor's own axes, about the
    // pivot: an axis scales that one, a plane the two across it.
    auto ModalTransform::EvaluateScale( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void {
        core::float2 center{ view.mViewport.x + view.mViewport.z * 0.5f, view.mViewport.y + view.mViewport.w * 0.5f };
        ToScreen( view, core::float3{ mStart[3] }, center );

        const auto startRadius{ glm::length( mStartMouse - center ) };
        auto factor{ startRadius > kMinScaleRadius ? glm::length( mouse - center ) / startRadius : 1.0f + ( mouse.x - mStartMouse.x ) * kScalePerPixel };

        if ( const auto typed{ GetTypedValue() } ) {
            factor = *typed;
        }
        else if ( snapping ) {
            factor = SnapToStep( factor, snap.mScale );
        }

        core::float3 scale{ factor };

        if ( mConstraint == Constraint::eAxis ) {
            scale = core::float3{ 1.0f };
            scale[mAxis] = factor;
        }
        else if ( mConstraint == Constraint::ePlane ) {
            scale[mAxis] = 1.0f;
        }

        mValue = factor;
        mFrame = glm::scale( mStart, scale );
    }

    auto ModalTransform::GetStatusText() const -> eastl::string {
        static constexpr eastl::array<core::cstr, 3> kKindKeys{ "modal_transform_move", "modal_transform_rotate", "modal_transform_scale" };
        eastl::string text{ MKT_LOC( kKindKeys[static_cast<core::usize>( mKind )] ) };

        if ( mOnSurface ) {
            text += "   ";
            text += MKT_LOC( "modal_transform_surface" );
        }
        else if ( mConstraint != Constraint::eNone ) {
            text += string::Format( "   {}{} {}", mConstraint == Constraint::ePlane ? "Shift " : "", kAxisNames[mAxis],
                MKT_LOC( mLocal ? "modal_transform_local" : "modal_transform_global" ).c_str() );
        }

        if ( !mTyped.empty() ) {
            text += string::Format( "   [{}|]", mTyped.c_str() );
        }
        else if ( mKind == ModalTransformKind::eMove ) {
            text += string::Format( "   {:.3f}, {:.3f}, {:.3f} m", mMoved.x, mMoved.y, mMoved.z );
        }
        else if ( mKind == ModalTransformKind::eRotate ) {
            text += string::Format( "   {:.1f}\xc2\xb0", mValue );
        }
        else {
            text += string::Format( "   x{:.3f}", mValue );
        }

        text += "      ";
        text += MKT_LOC( "modal_transform_help" );
        return text;
    }

    auto ModalTransform::Draw( ImDrawList &drawList, const ModalTransformView &view, const core::float2 &mouse ) const -> void {
        if ( !mActive ) {
            return;
        }

        const auto &rect{ view.mViewport };
        drawList.PushClipRect( { rect.x, rect.y }, { rect.x + rect.z, rect.y + rect.w }, true );
        const core::float3 pivot{ mStart[3] };

        // The constraint's lines, cut where they pass behind the eye.
        const auto drawAxis = [&]( core::u32 index ) {
            const auto axis{ GetAxis( index ) };
            auto from{ ToClip( view, pivot - axis * kAxisLineLength ) };
            auto to{ ToClip( view, pivot + axis * kAxisLineLength ) };

            if ( from.w < kNearClipW && to.w < kNearClipW ) {
                return;
            }

            if ( from.w < kNearClipW ) {
                from = glm::mix( from, to, ( kNearClipW - from.w ) / ( to.w - from.w ) );
            }
            else if ( to.w < kNearClipW ) {
                to = glm::mix( to, from, ( kNearClipW - to.w ) / ( from.w - to.w ) );
            }

            const auto a{ ClipToScreen( view, from ) };
            const auto b{ ClipToScreen( view, to ) };
            drawList.AddLine( { a.x, a.y }, { b.x, b.y }, kAxisColors[index], kAxisLineThickness );
        };

        if ( mConstraint == Constraint::eAxis ) {
            drawAxis( mAxis );
        }
        else if ( mConstraint == Constraint::ePlane ) {
            drawAxis( ( mAxis + 1 ) % 3 );
            drawAxis( ( mAxis + 2 ) % 3 );
        }

        core::float2 center{};

        if ( ToScreen( view, pivot, center ) ) {
            drawList.AddCircleFilled( { center.x, center.y }, kPivotRadius, kGuideColor );

            // Turning and scaling work by the mouse's place about the pivot: a dashed guide shows it.
            if ( mKind != ModalTransformKind::eMove ) {
                const auto span{ mouse - center };
                const auto length{ glm::length( span ) };

                for ( core::f32 start{}; start < length; start += 2.0f * kDashLength ) {
                    const auto a{ center + span * ( start / length ) };
                    const auto b{ center + span * ( glm::min( start + kDashLength, length ) / length ) };
                    drawList.AddLine( { a.x, a.y }, { b.x, b.y }, kGuideColor );
                }
            }
        }

        const auto status{ GetStatusText() };
        const auto size{ ImGui::CalcTextSize( status.c_str() ) };
        const ImVec2 position{ rect.x + kStatusMargin, rect.y + rect.w - kStatusMargin - size.y - 2.0f * kStatusPadding };
        drawList.AddRectFilled( position, { position.x + size.x + 2.0f * kStatusPadding, position.y + size.y + 2.0f * kStatusPadding }, kStatusBackground,
            kStatusPadding );
        drawList.AddText( { position.x + kStatusPadding, position.y + kStatusPadding }, kStatusText, status.c_str() );
        drawList.PopClipRect();
    }
}// namespace mikoto::editor
