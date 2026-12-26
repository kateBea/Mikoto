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
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Renderer/Smoke/SmokeWorld.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/SmokeComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    using namespace core;

    static constexpr usize kSmallestBuffer{ 16 };
    static constexpr usize kBufferStep{ 4'194'304 };// bytes

    SmokeWorld::SmokeWorld( WorldRenderState & ) {
        mVoxels = eastl::make_shared<FGSharedBufferStorage>();
        mVoxels->mDescription = rhi::BufferCreateDescription{}
            .SetName( "Smoke_Voxels" )
            .SetByteSize( kSmallestBuffer )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
    }

    auto SmokeWorld::GetVoxels() const -> const eastl::shared_ptr<FGSharedBufferStorage> & {
        return mVoxels;
    }

    auto SmokeWorld::GetVisible() const -> const eastl::vector<Visible> & {
        return mVisible;
    }

    auto SmokeWorld::Find( const u64 actor ) const -> const SmokeVolume * {
        const auto *found{ eastl::find_if( mSlots.begin(), mSlots.end(), [actor]( const Slot &slot ) { return slot.mActor == actor; } ) };
        return actor != 0 && found != mSlots.end() ? found->mVolume.get() : nullptr;
    }

    auto SmokeWorld::FindSlot( const u64 actor ) -> Slot * {
        const auto find{ [this]( const u64 value ) {
            auto *found{ eastl::find_if( mSlots.begin(), mSlots.end(), [value]( const Slot &slot ) { return slot.mActor == value; } ) };
            return found != mSlots.end() ? found : nullptr;
        } };

        if ( auto *slot{ find( actor ) } ) {
            return slot;
        }

        auto *slot{ find( 0 ) };

        if ( slot ) {
            slot->mActor = actor;

            // The graph of one that is gone serves the next.
            if ( slot->mVolume ) {
                slot->mVolume->Clear();
            }
            else {
                slot->mVolume = eastl::make_unique<SmokeVolume>( mVoxels );
            }
        }

        return slot;
    }

    auto SmokeWorld::Prepare( const scene::World &world, const u64 frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame == mFrame ) {
            return;
        }

        mFrame = frame;
        Update( world );
        Arrange();

        for ( const auto &slot: mSlots ) {
            if ( slot.mBytes != 0 ) {
                slot.mVolume->Prepare( frame, mCapacity );
            }
        }
    }

    auto SmokeWorld::Execute( const u64 frame ) -> void {
        for ( const auto &slot: mSlots ) {
            if ( slot.mBytes != 0 && frame == mFrame ) {
                slot.mVolume->Execute( frame );
            }
        }
    }

    // Everything moved with the world's origin at once: nothing that is solid was that fast.
    auto SmokeWorld::Invalidate() -> void {
        mObstacles.Clear();
    }

    auto SmokeWorld::Update( const scene::World &world ) -> void {
        const auto &time{ world.GetTime() };
        // A world that wasn't updated since stands still.
        const auto delta{ time.mFrame != mWorldFrame ? time.mDelta : 0.0f };
        mWorldFrame = time.mFrame;

        const auto sun{ world.FindSunLight() };
        const auto &registry{ world.GetRegistry() };

        const auto simulated{ registry.view<scene::SmokeComponent>() };
        const bool hasSimulations{ eastl::any_of( simulated.begin(), simulated.end(), [&simulated]( const entt::entity entity ) {
            return simulated.get<scene::SmokeComponent>( entity ).mMode == scene::SmokeMode::eSimulated;
        } ) };

        if ( hasSimulations ) {
            mObstacles.Update( world, delta );
        }
        else {
            mObstacles.Clear();
        }

        bool hasTooMany{};

        for ( auto &slot: mSlots ) {
            slot.mIsUsed = false;
        }

        const auto smokes{ registry.view<scene::TagComponent, scene::TransformComponent, scene::SmokeComponent>() };

        // Those that are gone make room first.
        for ( const auto [entity, tag, transform, smoke]: smokes.each() ) {
            auto *slot{ eastl::find_if( mSlots.begin(), mSlots.end(), [&tag]( const Slot &other ) { return other.mActor == tag.GetGuid(); } ) };

            if ( tag.IsActive() && slot != mSlots.end() ) {
                slot->mIsUsed = true;
            }
        }

        for ( auto &slot: mSlots ) {
            if ( !slot.mIsUsed ) {
                slot.mActor = 0;
                slot.mBytes = 0;
            }
        }

        for ( const auto [entity, tag, transform, smoke]: smokes.each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            auto *slot{ FindSlot( tag.GetGuid() ) };

            if ( !slot ) {
                hasTooMany = true;
                continue;
            }

            const auto &pose{ transform.GetWorldTransform() };
            slot->mVolume->Update( smoke, {
                .mTransform = pose,
                .mWind = world.GetWindField().Sample( float3{ pose[3] } ),
                .mToSun = sun ? eastl::optional<float3>{ sun->mDirection } : eastl::nullopt,
                .mDelta = delta,
                .mObstacles = mObstacles.GetObstacles(),
            } );
        }

        if ( hasTooMany && !mHasTooMany ) {
            MKT_CORE_LOGGER_WARN( "More than {} actors have smoke. The rest stays empty.", kMaxSmokeVolumes );
        }

        mHasTooMany = hasTooMany;
    }

    auto SmokeWorld::FindGap( const u32 bytes ) const -> u32 {
        eastl::vector<const Slot *> placed{};

        for ( const auto &slot: mSlots ) {
            if ( slot.mBytes != 0 ) {
                placed.push_back( &slot );
            }
        }

        eastl::sort( placed.begin(), placed.end(), []( const Slot *a, const Slot *b ) { return a->mOffset < b->mOffset; } );
        u32 end{};

        for ( const auto *slot: placed ) {
            if ( slot->mOffset - end >= bytes ) {
                break;
            }

            end = slot->mOffset + slot->mBytes;
        }

        return end;
    }

    auto SmokeWorld::Arrange() -> void {
        eastl::array<bool, kMaxSmokeVolumes> isMoved{};
        usize needed{ kSmallestBuffer };
        mVisible.clear();

        for ( usize index{}; index < mSlots.size(); ++index ) {
            auto &slot{ mSlots[index] };
            const auto bytes{ slot.mActor != 0 ? slot.mVolume->GetBytes() : 0 };

            if ( bytes != slot.mBytes ) {
                slot.mBytes = 0;
                slot.mOffset = bytes != 0 ? FindGap( bytes ) : 0;
                slot.mBytes = bytes;
                isMoved[index] = true;
            }

            needed = eastl::max( needed, usize{ slot.mOffset } + slot.mBytes );
        }

        // A larger buffer is a new one: everyone writes their part again.
        const bool isNewBuffer{ needed > mCapacity };

        if ( isNewBuffer ) {
            mCapacity = ( needed + kBufferStep - 1 ) / kBufferStep * kBufferStep;
        }

        for ( usize index{}; index < mSlots.size(); ++index ) {
            const auto &slot{ mSlots[index] };

            if ( slot.mBytes != 0 ) {
                slot.mVolume->Place( slot.mOffset, isMoved[index] || isNewBuffer );
                mVisible.push_back( { .mActor = slot.mActor, .mVolume = slot.mVolume.get() } );
            }
        }
    }

}// namespace mikoto::renderer
