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

#ifndef MIKOTO_PHYSICS_PHYSICS_BACKENDS_HH
#define MIKOTO_PHYSICS_PHYSICS_BACKENDS_HH

// The backends' factories. Each is defined inside its backend, so the physics service creates
// engines without including any SDK ( phase 31i-h ).

#include <EASTL/unique_ptr.h>

#include <Physics/PhysicsEngine.hh>
#include <Physics/PhysicsWorld.hh>

namespace mikoto::physics {

    MKT_NODISCARD auto CreateJoltEngine() -> eastl::unique_ptr<IPhysicsEngine>;

#if defined( MIKOTO_ENABLE_PHYSX )
    MKT_NODISCARD auto CreatePhysXEngine() -> eastl::unique_ptr<IPhysicsEngine>;
#endif

#if defined( MIKOTO_ENABLE_BOX3D )
    MKT_NODISCARD auto CreateBox3DEngine() -> eastl::unique_ptr<IPhysicsEngine>;
#endif

#if defined( MIKOTO_ENABLE_BOX2D )
    MKT_NODISCARD auto CreateBox2DEngine() -> eastl::unique_ptr<IPhysicsEngine>;
#endif
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_PHYSICS_BACKENDS_HH
