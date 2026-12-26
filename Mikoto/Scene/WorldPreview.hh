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


#ifndef MIKOTO_SCENE_WORLD_PREVIEW_HH
#define MIKOTO_SCENE_WORLD_PREVIEW_HH

#include <Core/Core.hh>

namespace mikoto::scene {

    class World;

    /** Values an editor shows in a world without meaning them, such as those of a sequence at a time. */
    class IWorldPreview {
    public:
        /** Gives the world back the values it is made with. Pauses can lie inside each other. */
        virtual auto Suspend() -> void = 0;
        /** Shows the others again. */
        virtual auto Resume() -> void = 0;
        /** Gives everything back for good: the world starts to play, is put away or goes. */
        virtual auto End() -> void = 0;

        virtual ~IWorldPreview() = default;
    };

    /** Holds a world's preview off while the world is read, saved or changed. */
    class WorldPreviewPause final {
    public:
        explicit WorldPreviewPause( const World &world );

        WorldPreviewPause( const WorldPreviewPause & ) = delete;
        auto operator=( const WorldPreviewPause & ) -> WorldPreviewPause & = delete;

        ~WorldPreviewPause();

    private:
        IWorldPreview *mPreview{};
    };

    /** Marks an actor that isn't saved with the scene, such as one a sequence made. */
    struct TemporaryComponent {};

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WORLD_PREVIEW_HH
