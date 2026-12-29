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


#ifndef MIKOTO_SCENE_SKY_UPGRADE_HH
#define MIKOTO_SCENE_SKY_UPGRADE_HH

#include <EASTL/string_view.h>

#include <Core/YamlParser.hh>

namespace mikoto::scene {

    /** Where a Sky Light's record keeps a picture that scenes before version 3 wrote inside the skybox component. */
    inline constexpr eastl::string_view kInlineSkyPictureKey{ "InlinePicture" };

    /**
     * Moves the sky of an older scene file into a Sky Light. There, a skybox component held the picture, and a setting of
     * the scene chose between picture, atmosphere and neither where no Sky Light did.
     *
     * @param document A scene or prefab, changed in place. A newer one stays as it is.
     * @param hasSettings Whether the scene's own setting counts: not in a prefab, nor in a scene added to another.
     */
    auto UpgradeSky( yaml::Node document, bool hasSettings ) -> void;

}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SKY_UPGRADE_HH
