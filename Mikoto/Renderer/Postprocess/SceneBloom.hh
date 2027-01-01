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

#ifndef MIKOTO_RENDERER_POSTPROCESS_SCENE_BLOOM_HH
#define MIKOTO_RENDERER_POSTPROCESS_SCENE_BLOOM_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Renderer/Postprocess/Bloom.hh>

#include <Scene/PostProcessVolume.hh>

namespace mikoto::scene {
    class Camera;
    class World;
}// namespace mikoto::scene

namespace mikoto::renderer {

    /**
     * The bloom of the scene's post-process materials, blended by the volumes the camera is in.
     * @param fallback The project's, which fills what volumes leave open.
     * @param volumes Kept by the caller, so that it isn't allocated in every frame.
     * @return Nothing when no material has one: the project's applies.
     */
    MKT_NODISCARD auto GetViewBloom( const scene::World *scene, const scene::Camera *camera, const BloomSettings &fallback,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes ) -> eastl::optional<BloomSettings>;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_POSTPROCESS_SCENE_BLOOM_HH
