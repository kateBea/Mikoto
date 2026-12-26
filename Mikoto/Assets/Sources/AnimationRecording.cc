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

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/matrix_decompose.hpp>

#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/animation_optimizer.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/runtime/skeleton.h>

#include <Animation/Skeleton.hh>
#include <Assets/AnimationRecording.hh>
#include <Core/Exception.hh>

namespace mikoto::asset {

    using namespace mikoto::core;

    // Poses closer together than this say nothing more.
    static constexpr f32 kShortestStep{ 1.0f / 60.0f };
    // A game's frames come a little early now and then.
    static constexpr f32 kStepSlack{ 0.001f };

    static auto GetSkeleton( const ModelHandle &model, const u32 rig ) -> const animation::Skeleton * {
        const auto *skeleton{ model && rig < model->GetRigs().size() ? model->GetSkeleton( rig ) : nullptr };
        return skeleton && skeleton->GetOzzSkeleton() ? skeleton : nullptr;
    }

    AnimationRecording::AnimationRecording( ModelHandle model, const u32 rig )
        : mModel{ eastl::move( model ) },
          mRig{ rig } {
    }

    auto AnimationRecording::Add( const f32 seconds, const eastl::span<const float4x4> joints ) -> void {
        const auto *skeleton{ GetSkeleton( mModel, mRig ) };

        if ( !skeleton || joints.size() != static_cast<usize>( skeleton->GetJointCount() ) || ( !mTimes.empty() && seconds < mTimes.back() + kShortestStep - kStepSlack ) ) {
            return;
        }

        const auto parents{ skeleton->GetOzzSkeleton()->joint_parents() };
        mTimes.push_back( seconds );

        for ( usize joint{}; joint < joints.size(); ++joint ) {
            const auto parent{ parents[joint] };
            const auto local{ parent >= 0 ? glm::inverse( joints[static_cast<usize>( parent )] ) * joints[joint] : joints[joint] };
            auto &pose{ mJoints.push_back() };
            float3 skew{};
            float4 perspective{};
            ( void )glm::decompose( local, pose.mScale, pose.mRotation, pose.mPosition, skew, perspective );
        }
    }

    auto AnimationRecording::Build( const eastl::string_view name ) const -> Ref<Animation> {
        namespace offline = ozz::animation::offline;
        const auto *skeleton{ GetSkeleton( mModel, mRig ) };

        if ( !skeleton || mTimes.size() < 2 ) {
            MKT_THROW_RUNTIME_ERROR( "There is nothing to make a clip from." );
        }

        const auto count{ static_cast<usize>( skeleton->GetJointCount() ) };
        const auto start{ mTimes.front() };
        offline::RawAnimation raw{};
        raw.name.assign( name.data(), name.size() );
        raw.duration = mTimes.back() - start;
        raw.tracks.resize( count );

        for ( usize pose{}; pose < mTimes.size(); ++pose ) {
            const auto time{ mTimes[pose] - start };

            for ( usize joint{}; joint < count; ++joint ) {
                const auto &recorded{ mJoints[pose * count + joint] };
                const auto &rotation{ recorded.mRotation };
                auto &track{ raw.tracks[joint] };
                track.translations.push_back( { time, { recorded.mPosition.x, recorded.mPosition.y, recorded.mPosition.z } } );
                track.rotations.push_back( { time, { rotation.x, rotation.y, rotation.z, rotation.w } } );
                track.scales.push_back( { time, { recorded.mScale.x, recorded.mScale.y, recorded.mScale.z } } );
            }
        }

        offline::RawAnimation thinned{};

        if ( !offline::AnimationOptimizer{}( raw, *skeleton->GetOzzSkeleton(), &thinned ) ) {
            MKT_THROW_RUNTIME_ERROR( "The recorded poses could not be made into a clip." );
        }

        auto runtime{ offline::AnimationBuilder{}( thinned ) };

        if ( !runtime ) {
            MKT_THROW_RUNTIME_ERROR( "The recorded poses could not be made into a clip." );
        }

        const AnimationImportDescription description{
            .mSource = mModel->GetPath(),
            .mSkeletonModel = mModel->GetPath(),
            .mName = eastl::string{ name },
            .mRigIndex = mRig,
        };
        return Ref<Animation>::New( eastl::move( runtime ), description, skeleton->GetSignature(), static_cast<u32>( count ) );
    }

    auto AnimationRecording::GetPoseCount() const -> usize {
        return mTimes.size();
    }

}// namespace mikoto::asset
