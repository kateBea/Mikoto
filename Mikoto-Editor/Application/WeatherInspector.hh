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


#ifndef MIKOTO_EDITOR_WEATHER_INSPECTOR_HH
#define MIKOTO_EDITOR_WEATHER_INSPECTOR_HH

#include <Core/Core.hh>

namespace mikoto::material {
    class SurfaceMaterial;
}

namespace mikoto::scene {
    class Actor;
    class World;
}

namespace mikoto::editor {

    /** The Inspector's weather section, and what materials say about rain and snow. */
    class WeatherInspector final {
    public:
        /** True in the frame a value of the component changed. */
        static auto DrawWeather( const scene::World &world, scene::Actor &actor ) -> bool;

        /** Whether rain and snow change a material, and how much water it soaks up. True when a value changed. */
        static auto DrawWeatherResponse( material::SurfaceMaterial &material ) -> bool;
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_WEATHER_INSPECTOR_HH
