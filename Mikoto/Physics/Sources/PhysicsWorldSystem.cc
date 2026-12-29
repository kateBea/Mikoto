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

#include <bit>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Physics/PhysicSystem.hh>
#include <Physics/PhysicsSceneBridge.hh>
#include <Physics/PhysicsWorldSystem.hh>

#include <Scene/Utility.hh>
#include <Scene/World.hh>

namespace mikoto::physics {

    static constexpr eastl::string_view kPhysicsSystemName{ "Physics.World" };

    /** Settings that need another world: everything but the gravity body, which the bridge
     * applies in place.
     */
    MKT_NODISCARD static auto NeedsRebuild( const PhysicsSceneSettings &built, const PhysicsSceneSettings &current ) -> bool {
        return built.mDimension != current.mDimension || built.mBackend != current.mBackend ||
               built.mRequired != current.mRequired || built.mPreferred != current.mPreferred ||
               built.mMostBodies != current.mMostBodies;
    }

    /** Room for the scene's bodies and half as many again. Every collider counts, although some share a body. */
    MKT_NODISCARD static auto GetAutomaticRoom( scene::World &world ) -> core::u32 {
        core::usize colliders{};

        scene::ForEachColliderComponent( [&]<typename Collider>() {
            colliders += world.GetRegistry().view<Collider>().size();
        } );

        const auto wanted{ std::bit_ceil( colliders + colliders / 2 ) };

        return static_cast<core::u32>( eastl::clamp( wanted, core::usize{ PhysicsWorldLimits::kDefaultMaxActors }, core::usize{ PhysicsWorldLimits::kMostMaxActors } ) );
    }

    PhysicsWorldSystem::PhysicsWorldSystem() = default;

    // Out of line: PhysicsSceneBridge is complete here.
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

    auto PhysicsWorldSystem::Build( scene::World &world ) -> void {
        MKT_BEGIN_PROFILER();

        mSettings = world.GetPhysicsSettings();
        mMostBodies = mSettings.mMostBodies.value_or( GetAutomaticRoom( world ) );
        const auto description{ mSettings.ToDescription().SetLimits( PhysicsWorldLimits::For( mMostBodies ) ) };
        auto *service{ PhysicSystem::GetPtr() };
        auto *engine{ service ? service->RequestEngine( description ) : nullptr };
        auto simulation{ engine ? engine->CreateWorld( description ) : nullptr };

        if ( !simulation ) {
            MKT_CORE_LOGGER_ERROR( "Physics: scene '{}' runs without physics.", world.GetName().data() );
            return;
        }

        mPhysics = eastl::make_unique<PhysicsSceneBridge>( world, *engine, eastl::move( simulation ) );
        world.SetPhysics( mPhysics.get() );
    }

    auto PhysicsWorldSystem::Release( scene::World &world ) -> void {
        Join();
        world.SetPhysics( nullptr );
        mPhysics.reset();
        mAccumulator = 0.0;
        mPresentPending = false;
    }

    auto PhysicsWorldSystem::NeedsMoreRoom( const scene::WorldFrame &frame ) const -> bool {
        // Every body would start anew, so a game that has some keeps its world.
        const bool mayRebuild{ frame.mState == scene::WorldState::eIdle || mIsEmpty };

        return mayRebuild && !mSettings.mMostBodies && GetAutomaticRoom( frame.mWorld ) > mMostBodies;
    }

    auto PhysicsWorldSystem::Attach( scene::World &world ) -> void {
        Build( world );
    }

    auto PhysicsWorldSystem::Detach( scene::World &world ) -> void {
        Release( world );
    }

    auto PhysicsWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // A scene that switched engine or capabilities gets a new world, and so does one that was loaded
        // since and needs more room; gravity applies in place.
        const auto &settings{ frame.mWorld.GetPhysicsSettings() };

        if ( NeedsRebuild( mSettings, settings ) || NeedsMoreRoom( frame ) ) {
            Release( frame.mWorld );
            Build( frame.mWorld );
        }
        else if ( mPhysics && mSettings.mGravityBody != settings.mGravityBody ) {
            mSettings.mGravityBody = settings.mGravityBody;
            mPhysics->SetGravityBody( settings.mGravityBody );
        }

        if ( !mPhysics ) {
            return;
        }

        // Edit mode keeps bodies matching the scene for queries and debug drawing.
        mPhysics->Synchronize();
        mIsEmpty = mIsEmpty && mPhysics->GetBodyCount() == 0;

        if ( frame.mState == scene::WorldState::eIdle ) {
            return;
        }

        const auto fixedStep{ PhysicSystem::Get()->GetFixedStep() };
        mAccumulator += frame.mTime.mDelta;
        const auto steps{ eastl::min( static_cast<core::u32>( mAccumulator / fixedStep ), kMaxStepsPerUpdate ) };

        // Catch-up steps run here; each needs the previous one read back first. Scripts'
        // FixedUpdate runs before every step, the last one included.
        for ( core::u32 step{ 1 }; step < steps; ++step ) {
            frame.mWorld.RunFixedUpdate( frame, fixedStep );
            mPhysics->Step( fixedStep );
        }

        // Drop the time a hitch could not catch up on, keep the remainder for the next update.
        mAccumulator = eastl::min( mAccumulator - steps * fixedStep, static_cast<core::f64>( fixedStep ) );

        // Bodies are shown between their last two steps, by how far the remainder reaches into the next.
        mPresentAlpha = static_cast<core::f32>( mAccumulator / fixedStep );
        mPresentPending = true;

        // The last step's solver runs on the backend's jobs; Complete joins it.
        if ( steps != 0 ) {
            frame.mWorld.RunFixedUpdate( frame, fixedStep );
            mPhysics->StartStep( fixedStep );
        }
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
        if ( mPhysics ) {
            mPhysics->FinishStep();
        }
    }

    auto PhysicsWorldSystem::OnClear( scene::World &world ) -> void {
        ( void )world;

        // Destroying entities removes bodies: never while the solver holds them.
        Join();
        mIsEmpty = true;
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

        // A recording is of one run.
        if ( next == scene::WorldState::eIdle && mPhysics ) {
            mPhysics->StopRecording();
        }

        // Fresh contact callbacks before scripts start.
        if ( next == scene::WorldState::ePlaying && mPhysics ) {
            mPhysics->RestartContactNotifications();
        }
    }
}// namespace mikoto::physics
