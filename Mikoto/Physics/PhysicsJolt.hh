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

#ifndef MIKOTO_PHYSICS_PHYSICS_JOLT_HH
#define MIKOTO_PHYSICS_PHYSICS_JOLT_HH

#include <EASTL/unique_ptr.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>

#include <Physics/PhysicsEngine.hh>

namespace mikoto::physics {

    /** Owns Jolt's process-wide factory and jobs; scene worlds must shut down first. */
    class PhysicsJolt final : public IPhysicsEngine {
    public:
        ~PhysicsJolt() override;

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        /** Borrows the shared job system until Shutdown; nullptr before initialization. */
        MKT_NODISCARD auto GetJobSystem() const -> JPH::JobSystemThreadPool*;

    private:
        eastl::unique_ptr<JPH::Factory> mFactory{};
        eastl::unique_ptr<JPH::JobSystemThreadPool> mJobSystem{};
    };
}

#endif// MIKOTO_PHYSICS_PHYSICS_JOLT_HH
