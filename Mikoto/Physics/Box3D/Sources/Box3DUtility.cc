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

#include <Physics/Box3D/Box3DUtility.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

namespace mikoto::physics {

    auto SetBox3DMass( const b3BodyId body, const core::f32 mass, const core::float3 &centerOffset ) -> void {
        if ( b3Body_GetType( body ) != b3_dynamicBody ) {
            return;
        }

        b3Body_ApplyMassFromShapes( body );
        auto data{ b3Body_GetMassData( body ) };

        if ( data.mass <= 0.0f || mass <= 0.0f ) {
            return;
        }

        const auto scale{ mass / data.mass };
        data.mass = mass;
        data.center = data.center + ToBox3D( centerOffset );
        data.inertia = {
            .cx = scale * data.inertia.cx,
            .cy = scale * data.inertia.cy,
            .cz = scale * data.inertia.cz,
        };
        b3Body_SetMassData( body, data );
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
