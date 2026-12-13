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

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Physics/PhysicSystem.hh>
#include <Physics/PhysicsJolt.hh>
#include <Physics/PhysicsWorld.hh>
#include <Physics/PhysicsWorldSystem.hh>

#include <Scene/World.hh>

namespace mikoto::physics {

    static constexpr eastl::string_view kPhysicsSystemName{ "Physics.World" };

    PhysicsWorldSystem::PhysicsWorldSystem() = default;

    // Out of line: PhysicsWorld is complete here.
    PhysicsWorldSystem::~PhysicsWorldSystem() = default;

    auto PhysicsWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::ePhysics;
    }

    auto PhysicsWorldSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kPhysicsSystemName, [] { return eastl::make_unique<PhysicsWorldSystem>(); } );
    }

    auto PhysicsWorldSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kPhysicsSystemName );
    }

    auto PhysicsWorldSystem::Attach( scene::World &world ) -> void {
        mPhysics = PhysicsWorld::Create( PhysicsWorldCreateInfo{
            .mScene = &world,
            .mGravity = PhysicsWorld::GetGravityFor( GravityBody::eEarth ),
        } );

        mPhysics->Initialize();
        world.SetPhysicsWorld( mPhysics.get() );
    }

    auto PhysicsWorldSystem::Detach( scene::World &world ) -> void {
        Join();
        world.SetPhysicsWorld( nullptr );

        if ( mPhysics ) {
            mPhysics->Shutdown();
            mPhysics.reset();
        }
    }

    auto PhysicsWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !mPhysics ) {
            return;
        }

        // Edit mode keeps bodies matching the scene for queries and debug drawing.
        mPhysics->Synchronize();

        if ( frame.mState == scene::WorldState::eIdle ) {
            return;
        }

        const auto fixedStep{ PhysicSystem::Get()->GetFixedStep() };
        mAccumulator += frame.mTime.mDelta;

        const auto steps{ eastl::min( static_cast<core::u32>( mAccumulator / fixedStep ), kMaxStepsPerUpdate ) };

        // Catch-up steps run here; each needs the previous one read back first.
        for ( core::u32 step{ 1 }; step < steps; ++step ) {
            mPhysics->Step( fixedStep );
        }

        // Drop the time a hitch could not catch up on, keep the remainder for the next update.
        mAccumulator = eastl::min( mAccumulator - steps * fixedStep, static_cast<core::f64>( fixedStep ) );

        // Bodies are shown between their last two steps, by how far the remainder reaches into the next.
        mPresentAlpha = static_cast<core::f32>( mAccumulator / fixedStep );
        mPresentPending = true;

        if ( steps == 0 ) {
            return;
        }

        // The last step's solver runs on Jolt's job system; Complete joins it.
        mPhysics->BeginStep( fixedStep );

        auto *jobs{ PhysicSystem::Get()->GetJoltEngine().GetJobSystem() };
        auto *physics{ mPhysics.get() };

        mStepBarrier = jobs->CreateBarrier();
        mStepBarrier->AddJob( jobs->CreateJob( "Mikoto.PhysicsStep", JPH::Color::sGreen, [physics] {
            physics->Simulate();
        } ) );
    }

    auto PhysicsWorldSystem::Complete( scene::WorldFrame &frame ) -> void {
        ( void )frame;
        MKT_BEGIN_PROFILER_NAMED();

        Join();

        if ( mPresentPending && mPhysics ) {
            mPhysics->Present( mPresentAlpha );
        }

        mPresentPending = false;
    }

    auto PhysicsWorldSystem::Join() -> void {
        if ( !mStepBarrier ) {
            return;
        }

        // The waiting thread helps executing jobs, so this costs no idle worker.
        auto *jobs{ PhysicSystem::Get()->GetJoltEngine().GetJobSystem() };
        jobs->WaitForJobs( mStepBarrier );
        jobs->DestroyBarrier( mStepBarrier );
        mStepBarrier = nullptr;

        mPhysics->EndStep();
    }

    auto PhysicsWorldSystem::OnClear( scene::World &world ) -> void {
        ( void )world;

        // Destroying entities removes bodies: never while the solver holds them.
        Join();
        mPresentPending = false;
    }

    auto PhysicsWorldSystem::OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void {
        ( void )world;

        Join();

        if ( previous == next ) {
            return;
        }

        mAccumulator = 0.0;
        mPresentPending = false;

        // Fresh contact callbacks before scripts start.
        if ( next == scene::WorldState::ePlaying && mPhysics ) {
            mPhysics->RestartContactNotifications();
        }
    }
}// namespace mikoto::physics
