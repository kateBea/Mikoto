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

#ifndef MIKOTO_EDITOR_MODAL_TRANSFORM_HH
#define MIKOTO_EDITOR_MODAL_TRANSFORM_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/SurfacePick.hh>
#include <Application/TransformSnap.hh>

struct ImDrawList;

namespace mikoto::editor {

    /** What the mouse changes while a transform runs. */
    enum class ModalTransformKind : core::u8 {
        eMove,
        eRotate,
        eScale
    };

    /** The view a modal transform follows the mouse in: its matrices and its rectangle on screen. */
    struct ModalTransformView {
        core::float4x4 mView{ 1.0f };
        core::float4x4 mProjection{ 1.0f };
        core::float4 mViewport{}; /**< x, y, width, height in screen pixels */
    };

    /** A world point's place on screen in @p view's pixels; false when it is behind the eye. */
    MKT_NODISCARD auto ProjectToScreen( const ModalTransformView &view, const core::float3 &point, core::float2 &screen ) -> bool;

    /** The surface a ray from @p origin along @p direction meets first, the moving actor excluded. */
    using SurfaceProbe = eastl::function<eastl::optional<SurfaceHit>( const core::float3 &origin, const core::float3 &direction )>;

    /**
     * @p frame moved so the box from @p boundsMinimum to @p boundsMaximum ( in its own space, about
     * its origin ) rests on @p point, its lowest corner along @p up touching it. Its turn is kept.
     */
    MKT_NODISCARD auto RestOnSurface( const core::float4x4 &frame, const core::float3 &boundsMinimum, const core::float3 &boundsMaximum,
        const core::float3 &point, const core::float3 &up ) -> core::float4x4;

    /**
     * Blender's G, R and S: the selection moves, turns or scales with the mouse until a click or
     * Enter keeps it, or Escape or a right click puts it back. X, Y and Z hold it to an axis ( a
     * second press takes the actor's own axis ), Shift with one of them to the plane across it;
     * typed numbers give an exact value along the axis ( metres, degrees, a factor ), and Ctrl
     * snaps to the TransformSnap steps. G, R and S switch between the three from the start.
     * Holding Shift while moving freely slides the actor over the surfaces under the mouse, resting
     * on them ( Unity's surface snapping ).
     *
     * It works on the gizmo frame: the actor's world matrix moved to its pivot, so the result
     * converts back the way a gizmo edit does.
     */
    class ModalTransform {
    public:
        /** How a transform ended, or that it still runs. */
        enum class State : core::u8 {
            eRunning,
            eConfirmed,
            eCancelled
        };

        /** Starts transforming @p frame ( pivot at its origin ) from the mouse at @p mouse. The
         * actor's box about the pivot, in the frame's space, is what rests on surfaces. */
        auto Begin( ModalTransformKind kind, const core::float4x4 &frame, const core::float2 &mouse, const core::float3 &boundsMinimum,
            const core::float3 &boundsMaximum ) -> void;
        auto Reset() -> void;

        /** Reads this frame's keys and mouse and works out the new frame. */
        auto Update( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap,
            const SurfaceProbe &probe ) -> State;

        /** The constraint's axis lines through the pivot, a guide to the mouse and the value. */
        auto Draw( ImDrawList &drawList, const ModalTransformView &view, const core::float2 &mouse ) const -> void;

        MKT_NODISCARD auto IsActive() const -> bool { return mActive; }
        MKT_NODISCARD auto GetKind() const -> ModalTransformKind { return mKind; }
        MKT_NODISCARD auto GetFrame() const -> const core::float4x4 & { return mFrame; }
        MKT_NODISCARD auto GetStartFrame() const -> const core::float4x4 & { return mStart; }

        /** The transform the G, R or S key pressed this frame starts, if any. */
        MKT_NODISCARD static auto GetPressedKind() -> eastl::optional<ModalTransformKind>;

    private:
        // [Internal types]
        enum class Constraint : core::u8 {
            eNone,
            eAxis,
            ePlane// across mAxis
        };

    private:
        // [Internal usage]
        auto ReadKeys() -> void;
        auto Restart( ModalTransformKind kind, const core::float2 &mouse ) -> void;
        auto Evaluate( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void;
        auto EvaluateMove( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void;
        /** The frame resting where the mouse meets a surface; false where it meets none. */
        auto EvaluateSurface( const ModalTransformView &view, const core::float2 &mouse, const SurfaceProbe &probe ) -> bool;
        auto EvaluateRotate( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void;
        auto EvaluateScale( const ModalTransformView &view, const core::float2 &mouse, bool snapping, const TransformSnap &snap ) -> void;

        /** World axis @p index, or the start frame's own axis while the constraint is local. */
        MKT_NODISCARD auto GetAxis( core::u32 index ) const -> core::float3;
        MKT_NODISCARD auto GetTypedValue() const -> eastl::optional<core::f32>;
        MKT_NODISCARD auto GetStatusText() const -> eastl::string;

    private:
        // Where the selection and the mouse were when it began.
        core::float4x4 mStart{ 1.0f };
        core::float4x4 mFrame{ 1.0f };
        core::float2 mStartMouse{};
        core::float3 mBoundsMinimum{};
        core::float3 mBoundsMaximum{};

        // The last move, and the reading it came from.
        core::float3 mMoved{};      // the last move, for the status line
        core::f32 mValue{};         // the last angle in degrees or scale factor
        core::f32 mScreenAngle{};   // accumulated turn of the mouse about the pivot, radians
        core::f32 mPreviousAngle{};

        // Digits typed so far, and the constraint.
        eastl::string mTyped{};
        Constraint mConstraint{ Constraint::eNone };
        core::u32 mAxis{};

        // State of the running transform.
        ModalTransformKind mKind{ ModalTransformKind::eMove };
        bool mLocal{};
        bool mActive{};
        bool mTracking{};// mPreviousAngle holds a reading
        bool mOnSurface{};// the last move rested on a surface
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_MODAL_TRANSFORM_HH
