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

#ifndef MIKOTO_SCENE_CAMERA_HH
#define MIKOTO_SCENE_CAMERA_HH

#include <algorithm>
#include <cmath>

#include <EASTL/string.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Logging/Assert.hh>

#include <Math/Math.hh>
#include <Math/Random.hh>
#include <Scene/Exposure.hh>
#include <Scene/PostProcessVolume.hh>

namespace mikoto::scene {
    /** / Fly rotates at the eye; orbit rotates the eye around a retained look-at point. */
    enum class CameraNavigationMode : core::u8 {
        eFly,
        eOrbit
    };

    /** Whether distant things look smaller. */
    enum class ProjectionType {
        eOrthographic,
        ePerspective,
    };

    /** The gathers sample wider blurs too sparsely. */
    inline constexpr core::f32 kMaxDepthOfFieldBlurPercent{ 4.0f };

    /** The widest disk a camera measures its focus in, and the slowest it follows. */
    inline constexpr core::f32 kMaxFocusRadius{ 0.5f };
    inline constexpr core::f32 kMaxFocusSeconds{ 10.0f };

    /** What a camera focuses on. */
    enum class CameraFocusMode : core::u8 {
        eDistance, /**< a distance set by hand, a script or a sequence */
        eActor,    /**< an actor, or one of its joints */
        eScreen,   /**< whatever is at a point of the picture */
        eCount,
    };

    /** How a camera finds its focus distance. */
    struct CameraFocus {
        CameraFocusMode mMode{ CameraFocusMode::eDistance };

        // eActor.
        core::u64 mActor{};
        eastl::string mJoint{};    /**< empty for the actor itself */
        core::float3 mOffset{};    /**< from the actor or joint, along its axes, in meters */

        // eScreen.
        core::float2 mScreenPoint{ 0.5f };   /**< 0 to 1 across the picture, from the top left */
        core::f32 mScreenRadius{ 0.02f };    /**< of the disk measured, as a share of the picture's height */

        // Following: eActor and eScreen.
        core::f32 mSmoothing{ 0.25f }; /**< seconds a change of focus takes; 0 jumps */
        core::f32 mDelay{};            /**< seconds something else must stay in the way before focus follows */
    };

    /** What a camera's lens blurs. */
    struct DepthOfFieldSettings {
        bool mEnabled{ false };

        // The lens.
        core::f32 mAperture{ 2.8f };
        core::f32 mFocalLength{ 50.0f };  /**< Millimeters. */
        core::f32 mFocusDistance{ 10.0f }; /**< Meters; where mFocus finds nothing, too. */
        CameraFocus mFocus{};

        core::f32 mMaxBlurPercent{ 2.5f }; /**< Maximum blur radius, of the image's width. */

        core::f32 mMaxAperture{ 1.4f };   /**< Minimum f-stop (widest opening). */
        core::f32 mSensorWidth{ 36.0f };  /**< Millimeters; height follows viewport aspect. */
        bool mUsePhysicalLens{};        /**< Opt-in preserves existing scene framing. */

        // Diaphragm.
        core::u32 mBladeCount{ 7 };
        core::f32 mBladeCurvature{ 0.8f }; /**< 0: polygon, 1: circular aperture. */
        core::f32 mBladeRotation{};      /**< Degrees. */
    };

    /** A picture of few, large pixels, as old consoles had it: whatever the camera sees, drawn in blocks of the screen's pixels. */
    struct PixelArtSettings {
        static constexpr core::u32 kLeastHeight{ 32 };
        static constexpr core::u32 kMostHeight{ 2160 };

        bool mEnabled{};

        /** How many of them the picture is high, more or less: each is a whole number of the screen's pixels. */
        core::u32 mPictureHeight{ 270 };

        auto operator==( const PixelArtSettings & ) const -> bool = default;
    };

    /** What a camera shows behind the scene. */
    enum class CameraClearFlags {
        eClearColor,
        eBlurredSkybox,
        eSkybox,
        eCount,
    };

    /** How a camera presents the scene; renderers read it from the view camera. */
    struct CameraLook {
        /** Environment blur for CameraClearFlags::eBlurredSkybox, from 0 ( sharp ) to 1. */
        core::f32 mSkyboxBlur{ 0.3f };

        CameraClearFlags mClearFlags{ CameraClearFlags::eClearColor };
        core::float4 mClearColor{ 0.5f, 0.5f, 0.5f, 1.0f };

        MKT_NODISCARD auto operator==( const CameraLook & ) const -> bool = default;
    };

    /** Where a view is seen from and how: lens, exposure and depth of field. */
    class Camera {
    public:
        Camera( const Camera& other ) = default;
        Camera( Camera&& other ) = default;

        auto operator=( const Camera& other ) -> Camera& = default;
        auto operator=( Camera&& other ) -> Camera& = default;

        auto SetLook( const CameraLook &look ) -> void;

        auto SetExposureSettings( const ExposureSettings &settings ) -> void;
        /** Explicit cut/reset; ordinary view motion preserves adaptation history. */
        /** The next picture is measured afresh instead of easing over: after a cut. */
        auto ResetExposure() -> void;

        auto SetFieldOfView( core::f32 value ) -> void;

        auto SetFarPlane( core::f32 value ) -> void;
        auto SetNearPlane( core::f32 value ) -> void;
        /** Orthographic near planes may be zero; perspective near planes must be positive. */
        auto SetClipPlanes( core::f32 nearPlane, core::f32 farPlane ) -> void;
        auto SetViewportSize( core::f32 width, core::f32 height ) -> void;

        auto SetPosition( const core::float3& position ) -> void;
        auto SetTransform( const core::float4x4& transform ) -> void;

        auto SetRotation( const core::float3& angles ) -> void;

        auto SetViewMatrix( const core::float4x4& matrix ) -> void;

        auto SetProjectionType( ProjectionType type ) -> void;

        auto SetOrthographicHeight( core::f32 height ) -> void;

        auto SetRenderPose( const core::float4x4& pose ) -> void;

        auto SetPixelArt( const PixelArtSettings &settings ) -> void;

        /** For pixel art without perspective: shows as much more or less that a pixel of a sprite is one of the picture's pixels at
         * the height the camera was set up with. Once, after the size of the picture is known. */
        auto FitPixelArt() -> void;

        MKT_NODISCARD auto GetPixelArt() const -> const PixelArtSettings &;

        /** The side of one of its large pixels, in pixels of the screen; 1 without pixel art. */
        MKT_NODISCARD auto GetPixelSize() const -> core::u32;

        /** The nearest place where a large pixel of the picture begins; the place itself with perspective or without pixel art. */
        MKT_NODISCARD auto SnapToPixels( const core::float3 &position ) const -> core::float3;

        MKT_NODISCARD auto GetLook() const -> const CameraLook &;

        MKT_NODISCARD auto GetExposureRevision() const -> core::u64;
        MKT_NODISCARD auto GetExposureSettings() const -> const ExposureSettings &;

        MKT_NODISCARD auto GetProjection() const -> const core::float4x4&;
        MKT_NODISCARD auto GetViewMatrix() const -> const core::float4x4&;

        MKT_NODISCARD auto GetTransform() -> core::float4x4&;
        MKT_NODISCARD auto GetTransform() const -> const core::float4x4&;

        MKT_NODISCARD auto GetTargetForward() const -> const core::float3&;

        MKT_NODISCARD auto GetFOV() const -> float;
        MKT_NODISCARD auto GetFarPlane() const -> float;
        MKT_NODISCARD auto GetNearPlane() const -> float;
        MKT_NODISCARD auto GetAspectRatio() const -> float;

        MKT_NODISCARD auto GetViewPort() const -> std::pair<core::f32, core::f32>;

        MKT_NODISCARD auto GetViewProjection() const -> core::float4x4;

        MKT_NODISCARD auto GetPosition() const -> const core::float3&;
        MKT_NODISCARD auto GetRotation() const -> const core::float3&;

        MKT_NODISCARD auto IsOrthographic() const -> bool;
        MKT_NODISCARD auto GetProjectionType() const -> ProjectionType;

        MKT_NODISCARD auto GetOrthographicHeight() const -> core::f32;
        MKT_NODISCARD auto GetDepthOfFieldSettings() const -> const DepthOfFieldSettings&;

        /** The focal length ( mm ) whose view this camera's field of view matches on its sensor. */
        MKT_NODISCARD auto GetMatchingFocalLength() const -> core::f32;

        /** Extracts a rigid camera pose from an entity world matrix, excluding scale and shear.
         * @param world Entity world transform. @return Orthonormal pose retaining translation and forward.
         */
        static auto ExtractRenderPose( const core::float4x4& world ) -> core::float4x4;

        virtual ~Camera() = default;

    protected:
        explicit Camera( const core::float4x4& projection = core::float4x4( 1.0f ),
            const core::float4x4& transform = core::float4x4( 1.0f ),
            ProjectionType projectionType = ProjectionType::ePerspective );

        auto UpdateProjection() -> void;

    protected:
        ExposureSettings mExposure{ MakePreviewExposure() };
        core::u64 mExposureRevision{};

        core::f32 mViewportWidth{ 1920 };
        core::f32 mViewportHeight{ 1080 };

        DepthOfFieldSettings mDepthOfField{};
        CameraLook mLook{};

        core::f32 mFov{ 45.0f };
        core::f32 mNearPlane{ 0.1f };
        core::f32 mFarPlane{ 1000.0f };
        core::f32 mOrthographicHeight{ 20.0f };
        core::f32 mAspectRatio{ mViewportWidth / mViewportHeight };

        core::float4x4 mView{};
        core::float4x4 mTransform{};
        core::float4x4 mProjection{};

        core::float3 mPosition{ -15.0f, 5.0f, 30.0f };
        core::float3 mRightVector{ 1.0f, 0.0f, 0.0f };
        core::float3 mUp{ .0f, 1.0f, 0.0f};
        core::float3 mForward{ 15.0f, -5.0f, -30.0f };
        core::float3 mTranslation{};
        core::float3 mRotation{};

        core::f32 mYaw{ 0.0f };
        core::f32 mRoll{ 0.0f };
        core::f32 mPitch{ 0.0f };

        ProjectionType mProjectionType{ ProjectionType::ePerspective };
        PixelArtSettings mPixelArt{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_CAMERA_HH
