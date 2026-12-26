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


#ifndef MIKOTO_SCENE_CAMERA_DIRECTOR_HH
#define MIKOTO_SCENE_CAMERA_DIRECTOR_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/optional.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scene {

    class Actor;
    class World;

    /** A camera, and how far its view covers those before it in a list. */
    struct CameraLayer {
        const Actor *mCamera{};
        core::f32 mWeight{ 1.0f };
    };

    /** What a sequence shows: a camera, or the way from one to the next. Id 0 is the game's own camera. */
    struct CameraCut {
        core::u64 mFrom{};
        core::u64 mTo{};
        core::f32 mWeight{ 1.0f };
    };

    /**
     * Chooses the camera a world is seen through. A sequence's cut comes first; else it is the active
     * main camera with the highest priority. When the game's choice changes, the view moves over in the
     * new camera's blend time, so a script switches cameras by raising a priority ( Cinemachine's
     * brain works the same way ).
     */
    class CameraDirector final {
    public:
        /** Two of the game's cameras and two of a sequence's. */
        static constexpr core::usize kMaxLayers{ 4 };
        using Layers = eastl::fixed_vector<CameraLayer, kMaxLayers, false>;

        /** What the sequences show this frame; none gives the view back to the game. */
        auto SetCut( const eastl::optional<CameraCut> &cut ) -> void;

        /** Follows the game's choice; once a frame while the world runs. */
        auto Update( const World &world, core::f32 seconds ) -> void;

        auto Reset() -> void;

        /** The camera that is shown, or is coming in; null without one. */
        MKT_NODISCARD auto GetCamera( const World &world ) const -> const Actor *;

        /** The cameras that make the view, the first with a weight of 1. */
        MKT_NODISCARD auto GetLayers( const World &world ) const -> Layers;

    private:
        // [Internal usage]
        MKT_NODISCARD static auto FindGameCamera( const World &world ) -> const Actor *;
        MKT_NODISCARD static auto FindCamera( const World &world, core::u64 id ) -> const Actor *;

    private:
        eastl::optional<CameraCut> mCut{};

        core::u64 mCurrent{};
        core::u64 mPrevious{};
        core::f32 mElapsed{};
        core::f32 mBlendTime{};
    };

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_CAMERA_DIRECTOR_HH
