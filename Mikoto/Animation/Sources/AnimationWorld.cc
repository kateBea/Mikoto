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

#include <Logging/Assert.hh>

#include <Threading/TaskService.hh>

#include <Animation/AnimationWorld.hh>

namespace mikoto::animation {

    // Animators each worker claims at a time; fewer than two batches run inline, since
    // scheduling would cost more than sampling.
    static constexpr core::usize kAnimatorsPerBatch{ 4 };
    static constexpr core::usize kMinParallelBatches{ 2 };

    auto AnimationWorld::Create( asset::ModelHandle model ) -> AnimatorID {
        MKT_BEGIN_PROFILER();

        if ( model.IsEmpty() || !model->HasArmature() ) {
            return kInvalidAnimatorID;
        }

        const AnimatorID id{ mNextID++ };
        mAnimators.try_emplace( id, eastl::make_unique<Animator>( eastl::move( model ) ) );

        return id;
    }

    auto AnimationWorld::Destroy( const AnimatorID id ) -> void {
        mAnimators.erase( id );
    }

    auto AnimationWorld::Clear() -> void {
        mAnimators.clear();
        mUpdateList.clear();
    }

    auto AnimationWorld::Find( const AnimatorID id ) -> Animator * {
        const auto found{ mAnimators.find( id ) };

        return found == mAnimators.end() ? nullptr : found->second.get();
    }

    auto AnimationWorld::Find( const AnimatorID id ) const -> const Animator * {
        const auto found{ mAnimators.find( id ) };

        return found == mAnimators.end() ? nullptr : found->second.get();
    }

    auto AnimationWorld::GetAnimatorCount() const -> core::usize {
        return mAnimators.size();
    }

    auto AnimationWorld::Update( const core::f32 deltaTime ) -> void {
        MKT_BEGIN_PROFILER();
        mUpdateList.clear();

        for ( auto &[id, animator]: mAnimators ) {
            if ( !animator->IsSuspended() ) {
                animator->FollowAssets();
                mUpdateList.push_back( animator.get() );
            }
        }

        auto *tasks{ threading::TaskService::GetPtr() };
        const core::usize workers{ tasks && tasks->IsInitialized() ? tasks->GetWorkersCount() : 1 };
        const core::usize taskCount{ eastl::min( workers, mUpdateList.size() / kAnimatorsPerBatch ) };

        if ( taskCount < kMinParallelBatches ) {
            for ( auto *animator: mUpdateList ) {
                animator->Update( deltaTime );
            }

            return;
        }

        mUpdateDelta = deltaTime;
        mNextUpdate.store( 0, std::memory_order_relaxed );

        if ( taskCount != mUpdateTaskCount ) {
            mUpdateTasks.clear();

            for ( core::usize task{}; task < taskCount; ++task ) {
                mUpdateTasks.emplace( [this] { UpdateBatches(); } );
            }

            mUpdateTaskCount = taskCount;
        }

        // As in Ozz's samples/multithread, contexts and output poses are private per
        // animator. Joining publishes complete poses to physics and rendering.
        tasks->ExecuteTaskGraph( mUpdateTasks, true );
    }

    auto AnimationWorld::UpdateBatches() -> void {
        for ( ;; ) {
            const auto first{ mNextUpdate.fetch_add( kAnimatorsPerBatch, std::memory_order_relaxed ) };

            if ( first >= mUpdateList.size() ) {
                return;
            }

            const auto end{ eastl::min( first + kAnimatorsPerBatch, mUpdateList.size() ) };

            for ( core::usize index{ first }; index < end; ++index ) {
                mUpdateList[index]->Update( mUpdateDelta );
            }
        }
    }

}// namespace mikoto::animation
