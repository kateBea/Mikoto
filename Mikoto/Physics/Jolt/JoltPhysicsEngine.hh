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

#ifndef MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_ENGINE_HH
#define MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_ENGINE_HH

#include <EASTL/unique_ptr.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>

#include <Core/Core.hh>

#include <Physics/PhysicsEngine.hh>

namespace mikoto::physics::jolt {

    class JoltDebugRendererAdapter;

    /** Jolt's process-wide state: factory, registered types, job system and the debug renderer
     * adapter ( Jolt allows one debug renderer instance ). Scene worlds shut down first.
     * https://github.com/jrouwe/JoltPhysics/blob/v5.7.0/HelloWorld/HelloWorld.cpp
     */
    class JoltPhysicsEngine final : public IPhysicsEngine {
    public:
        JoltPhysicsEngine();

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        MKT_NODISCARD auto GetBackend() const -> PhysicsBackend override;
        MKT_NODISCARD auto GetName() const -> eastl::string_view override;
        MKT_NODISCARD auto GetCapabilities() const -> PhysicsCapabilityFlags override;
        MKT_NODISCARD auto CreateWorld( const PhysicsWorldDescription &description ) -> eastl::unique_ptr<IPhysicsWorld> override;
        MKT_NODISCARD auto CookShape( const ColliderShapeDescription &description, eastl::string &error ) const -> ShapeHandle override;

        /** Borrows the shared job system until Shutdown; null before initialization. */
        MKT_NODISCARD auto GetJobSystem() const -> JPH::JobSystemThreadPool *;

        /** Null when Jolt is built without its debug renderer. */
        MKT_NODISCARD auto GetDebugRenderer() const -> JoltDebugRendererAdapter *;

        ~JoltPhysicsEngine() override;

    private:
        eastl::unique_ptr<JPH::Factory> mFactory{};
        eastl::unique_ptr<JPH::JobSystemThreadPool> mJobSystem{};
        eastl::unique_ptr<JoltDebugRendererAdapter> mDebugRenderer{};
    };
}// namespace mikoto::physics::jolt

#endif// MIKOTO_PHYSICS_JOLT_JOLT_PHYSICS_ENGINE_HH
