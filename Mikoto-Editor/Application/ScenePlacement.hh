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

#ifndef MIKOTO_EDITOR_APPLICATION_SCENE_PLACEMENT_HH
#define MIKOTO_EDITOR_APPLICATION_SCENE_PLACEMENT_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::editor {

    struct EditorState;

    /** What lies under a point of the picture, seen along a ray. */
    struct ViewRay {
        core::float3 mOrigin{};
        core::float3 mDirection{}; /**< any length */
        bool mIsParallel{};        /**< of an orthographic camera, which may look along the ground */
    };

    /**
     * Where something lands that is dropped along @p ray: on the surface it meets, else on the ground ( the world's XZ
     * plane ), else a few meters before the camera.
     * @param ignore Actors to look through, by id.
     */
    MKT_NODISCARD auto FindPlace( scene::World &world, const ViewRay &ray, eastl::span<const core::u64> ignore = {} ) -> core::double3;

    /** An actor that plays the sound, with a component to set up; null when the file can't be read. */
    MKT_NODISCARD auto CreateSoundActor( scene::World &world, const filesystem::Path &clip ) -> scene::Actor *;

    /** A screen that shows the video, 2 m high; null when it can't be made. */
    MKT_NODISCARD auto CreateScreenActor( scene::World &world, const filesystem::Path &clip, const filesystem::Path &material ) -> scene::Actor *;

    /**
     * Puts files into the scene where they were dropped.
     *
     * Things stand on their place. A model whose origin lies at its foot keeps it there; any other is moved so that the
     * middle of its bottom does. That needs its size, so it happens once all of it has loaded. What was dropped together
     * stands side by side.
     */
    class ScenePlacer final {
    public:
        /** @param state Outlives it. */
        explicit ScenePlacer( EditorState &state );

        /** Adds models, sounds, videos, pictures and prefabs to the active scene, each as one step to undo. */
        auto Place( eastl::span<const filesystem::Path> files, const core::double3 &place ) -> void;

        /**
         * Shows what a file would be in the scene, at a place that may change with every frame. It goes again in the
         * first frame without this call, unless Place has kept it. A sound has nothing to show.
         * @return Whether it is to be seen: a model has to load first.
         */
        auto Preview( const filesystem::Path &file, const core::double3 &place ) -> bool;

        /** Moves what has finished loading to where it belongs. Once a frame. */
        auto Update() -> void;

    private:
        // [Internal types]
        /** An actor that waits for its size. */
        struct Arrival {
            core::u64 mID{};
            bool mIsAtPlace{};
        };

        /** What was dropped together, from left to right. */
        struct Row {
            core::double3 mPlace{};
            core::f64 mEdge{}; /**< where the next one begins, once there is one */
            bool mHasFirst{};
            eastl::vector<Arrival> mArrivals{};
        };

        /** What is dragged over the scene. EditorState::mDraggedActor names its actor. */
        struct Dragged {
            filesystem::Path mFile{};
            scene::World *mWorld{};
            core::u64 mID{}; /**< zero when it can't be shown */
            core::double3 mPlace{};
            eastl::optional<core::double3> mOffset{}; /**< from there to its origin, once its size is known */
            bool mIsAtPlace{};
            bool mIsWanted{};
        };

    private:
        // [Internal usage]
        MKT_NODISCARD auto Add( const filesystem::Path &file, const core::double3 &place ) -> core::u64;

        /** The actor alone, without a step to undo; zero when there can't be one. */
        MKT_NODISCARD auto Create( const filesystem::Path &file, const core::double3 &place ) -> core::u64;

        /** Makes a created actor a part of the scene that can be undone. */
        auto Keep( const filesystem::Path &file, core::u64 id ) -> void;

        /** Keeps the dragged actor, if it is this file's. */
        MKT_NODISCARD auto KeepDragged( const filesystem::Path &file, const core::double3 &place ) -> bool;

        auto UpdateDragged() -> void;
        auto RemoveDragged() -> void;

        /** Whether the first of the row stands where it stays; the row goes on with the next one then. */
        MKT_NODISCARD auto Settle( Row &row ) -> bool;

    private:
        EditorState &mState;
        const scene::World *mWorld{}; /**< the one the rows are in */
        eastl::vector<Row> mRows{};
        eastl::optional<Dragged> mDragged{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SCENE_PLACEMENT_HH
