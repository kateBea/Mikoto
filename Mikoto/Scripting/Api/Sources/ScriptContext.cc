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

#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>

#include <Scripting/Api/ScriptContext.hh>

namespace mikoto::scripting {

    struct PendingDestroy {
        core::u64 mActor{};
        core::f64 mDue{};// scaled seconds ( ScriptClock::mElapsed )
    };

    struct ScriptWorldEntry {
        core::u64 mId{};
        ScriptClock mClock{};
        eastl::vector<PendingDestroy> mPendingDestroys{};
    };

    // Engine-thread state: scripts never run elsewhere ( ScriptContext's contract ).
    static ankerl::unordered_dense::map<const scene::World *, ScriptWorldEntry> sWorlds{};
    static ankerl::unordered_dense::map<core::u64, scene::World *> sWorldsById{};
    static scene::World *sCurrent{};
    static core::u64 sNextWorldId{ 1 };

    ScriptContext::Scope::Scope( scene::World &world )
        : mPrevious{ sCurrent } {
        sCurrent = &world;
    }

    ScriptContext::Scope::~Scope() {
        sCurrent = mPrevious;
    }

    auto ScriptContext::Register( scene::World &world ) -> core::u64 {
        auto [entry, added]{ sWorlds.try_emplace( &world ) };

        if ( added ) {
            entry->second.mId = sNextWorldId++;
            sWorldsById[entry->second.mId] = &world;
        }

        return entry->second.mId;
    }

    auto ScriptContext::Unregister( const scene::World &world ) -> void {
        const auto found{ sWorlds.find( &world ) };

        if ( found == sWorlds.end() ) {
            return;
        }

        sWorldsById.erase( found->second.mId );
        sWorlds.erase( found );

        if ( sCurrent == &world ) {
            sCurrent = nullptr;
        }
    }

    auto ScriptContext::Advance( scene::World &world, core::f32 fixedDelta ) -> void {
        auto &entry{ sWorlds[&world] };
        auto &clock{ entry.mClock };
        const auto &time{ world.GetTime() };
        clock.mDelta = time.mDelta;
        clock.mUnscaledDelta = time.mUnscaledDelta;
        clock.mFixedDelta = fixedDelta;
        clock.mUnscaledElapsed += time.mUnscaledDelta;
        clock.mElapsed += time.mDelta;
        ++clock.mFrames;

        // World::RemoveActor queues the removal for the end of the frame, as Destroy promises.
        eastl::erase_if( entry.mPendingDestroys, [&]( const PendingDestroy &pending ) {
            if ( pending.mDue > clock.mElapsed ) {
                return false;
            }

            world.RemoveActor( pending.mActor );
            return true;
        } );
    }

    ScriptContext::FixedScope::FixedScope( scene::World &world ) : mClock{ &sWorlds[&world].mClock } {
        mClock->mInFixedUpdate = true;
    }

    ScriptContext::FixedScope::~FixedScope() {
        mClock->mInFixedUpdate = false;
    }

    auto ScriptContext::DestroyLater( core::u64 actor, core::f32 delay ) -> void {
        auto &entry{ sWorlds[&RequireCurrent()] };
        entry.mPendingDestroys.push_back( { .mActor = actor, .mDue = entry.mClock.mElapsed + delay } );
    }

    auto ScriptContext::FindWorld( core::u64 id ) -> scene::World * {
        const auto found{ sWorldsById.find( id ) };
        return found != sWorldsById.end() ? found->second : nullptr;
    }

    auto ScriptContext::GetWorldId( const scene::World &world ) -> core::u64 {
        const auto found{ sWorlds.find( &world ) };
        return found != sWorlds.end() ? found->second.mId : 0;
    }

    auto ScriptContext::GetCurrent() -> scene::World * {
        return sCurrent;
    }

    auto ScriptContext::RequireCurrent() -> scene::World & {
        if ( sCurrent == nullptr ) {
            ThrowScriptError( "the scripting API was called outside a script update" );
        }

        return *sCurrent;
    }

    auto ScriptContext::GetClock() -> ScriptClock & {
        return sWorlds[&RequireCurrent()].mClock;
    }

    auto ScriptContext::GetActorId( const scene::Actor &actor ) -> core::u64 {
        return actor.GetComponent<scene::TagComponent>().GetGuid();
    }

}// namespace mikoto::scripting
