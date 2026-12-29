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


#ifndef MIKOTO_EDITOR_APPLICATION_SKY_PROPERTIES_HH
#define MIKOTO_EDITOR_APPLICATION_SKY_PROPERTIES_HH

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/Material.hh>

namespace mikoto::scene {
    class Actor;
    class SkyLightComponent;
}

namespace mikoto::editor {

    struct EditorState;

    /** Everything about a scene's sky but the air ( LightingPanel ). The Inspector and the Lighting panel show the same. */
    auto DrawSkyLight( EditorState &state, scene::SkyLightComponent &sky ) -> void;

    // Its parts, for a panel that puts something between them.

    /** Atmosphere, picture or none, and the picture. */
    auto DrawSkySource( EditorState &state, scene::SkyLightComponent &sky ) -> void;

    /** Says so when the main camera doesn't show the sky, with a button that changes it. */
    auto DrawSkyCameraHint( EditorState &state ) -> void;

    /** The light that comes from the sky. */
    auto DrawSkyBrightness( scene::SkyLightComponent &sky ) -> void;

    /** Turns an actor's directional light. @param toSun From the world to the sun, of unit length. */
    auto PointSun( scene::Actor &actor, const core::float3 &toSun ) -> void;

    /** Gives the scene a Sky Light, as one undo step. */
    auto AddSkyLight( EditorState &state ) -> void;

    /**
     * Shows a picture as the scene's sky and lights the scene with it, as one undo step. Makes a Sky Light when there is none.
     * @param picture A SkyboxMaterial.
     */
    auto SetSkyPicture( EditorState &state, const material::MaterialHandle &picture ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_SKY_PROPERTIES_HH
