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

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <ozz/animation/runtime/local_to_model_job.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Animation/Animator.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr f32 kLongestTransition{ 30.0f };

    static auto GetView( Pose &pose ) -> PoseView {
        return { pose.data(), pose.size() };
    }

    static auto StoreMatrices( const ozz::vector<ozz::math::Float4x4> &models, eastl::vector<float4x4> &matrices ) -> void {
        matrices.resize( models.size() );

        for ( usize joint{}; joint < models.size(); ++joint ) {
            for ( i32 column{}; column < 4; ++column ) {
                ozz::math::StorePtrU( models[joint].cols[column], &matrices[joint][column][0] );
            }
        }
    }

    // Goes up when any animation asset changes.
    static auto GetAssetRevision() -> u64 {
        return AnimationGraph::GetRevision() + AnimationRig::GetRevision() + ClipSettingsFile::GetRevision();
    }

    Animator::Animator( asset::ModelHandle model )
        : mModel{ eastl::move( model ) },
          mAssetRevision{ GetAssetRevision() } {
        MKT_BEGIN_PROFILER();

        if ( mModel.IsEmpty() || !mModel->HasArmature() ) {
            return;
        }

        mPoses.resize( mModel->GetRigs().size() );

        for ( u32 armature{}; armature < mPoses.size(); ++armature ) {
            auto &pose{ mPoses[armature] };
            const auto &skeleton{ *mModel->GetSkeleton( armature )->GetOzzSkeleton() };
            pose.mLocals.assign( skeleton.joint_rest_poses().begin(), skeleton.joint_rest_poses().end() );
            pose.mSolved = pose.mLocals;
            pose.mModels.resize( static_cast<usize>( skeleton.num_joints() ) );
        }

        MakeRig();
        MakeClips();
        EvaluatePose();
    }

    // ---------------------------------------------------------------- What it is made of

    auto Animator::MakeRig() -> void {
        const auto &skeleton{ *mModel->GetSkeleton() };
        auto rig{ AnimationRig::Load( mRigPath ) };

        if ( !rig ) {
            rig = AnimationRig::GetDefault( mModel->GetPath(), skeleton );
        }

        if ( mRig && mRig->GetRig() == rig ) {
            return;
        }

        auto instance{ eastl::make_unique<RigInstance>( skeleton, eastl::move( rig ) ) };

        if ( mRig ) {
            instance->Continue( *mRig );
        }

        mRig = eastl::move( instance );
    }

    auto Animator::MakeClips() -> void {
        const auto *playing{ mPlayer ? mPlayer->GetClip() : nullptr };
        const auto name{ playing ? playing->mName : eastl::string{} };
        const auto progress{ mPlayer ? mPlayer->GetProgress() : 0.0f };

        // The model the graph was made with lends its clips.
        const auto graph{ AnimationGraph::Load( mGraphPath ) };
        asset::ModelHandle library{};

        if ( graph && !graph->mModel.IsEmpty() && !( graph->mModel == mModel->GetPath() ) ) {
            library = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( graph->mModel ).Get();
        }

        mFade.Stop();
        mLayers.clear();
        mPrevious.reset();
        mPlayer.reset();
        mClips = eastl::make_shared<CharacterClips>( mModel, eastl::move( library ), mRig->GetRig() );

        if ( playing ) {
            mPlayer = eastl::make_unique<ClipPlayer>( mAnimation ? mClips->Add( mAnimation ) : mClips->Find( name ), !mPlaysOnce );
            mPlayer->SetProgress( progress );
        }
    }

    auto Animator::MakeGraph() -> void {
        auto graph{ AnimationGraph::Load( mGraphPath ) };

        if ( !graph ) {
            mGraph.reset();
            mUsesGraph = false;
            return;
        }

        auto instance{ eastl::make_unique<AnimationGraphInstance>( eastl::move( graph ), mClips ) };

        if ( mGraph ) {
            instance->Continue( *mGraph );
        }
        else {
            mUsesGraph = true;
        }

        mGraph = eastl::move( instance );
    }

    auto Animator::FollowAssets() -> void {
        const auto revision{ GetAssetRevision() };

        if ( revision == mAssetRevision || mPoses.empty() ) {
            return;
        }

        mAssetRevision = revision;
        const auto *rig{ mRig.get() };
        MakeRig();
        const auto graph{ AnimationGraph::Load( mGraphPath ) };
        const auto sameGraph{ mGraph ? mGraph->GetGraph() == graph : !graph };

        // Most edits are of someone else's assets.
        if ( rig == mRig.get() && sameGraph && mClips->IsCurrent() ) {
            return;
        }

        MakeClips();
        MakeGraph();
        EvaluatePose();
    }

    auto Animator::SetRig( const filesystem::Path &path ) -> void {
        if ( path == mRigPath ) {
            return;
        }

        mRigPath = path;

        if ( !mPoses.empty() ) {
            MakeRig();
            MakeClips();
            MakeGraph();
            EvaluatePose();
        }
    }

    auto Animator::SetGraph( const filesystem::Path &path ) -> void {
        if ( path == mGraphPath ) {
            return;
        }

        mGraphPath = path;
        mGraph.reset();

        if ( mPoses.empty() ) {
            return;
        }

        MakeClips();
        MakeGraph();

        if ( mGraph ) {
            Advance( 0.0f );
        }

        EvaluatePose();
    }

    // ---------------------------------------------------------------- Playing

    auto Animator::LeavePose( const f32 seconds ) -> void {
        for ( u32 armature{}; armature < mPoses.size(); ++armature ) {
            mFade.Remember( armature, GetView( mPoses[armature].mLocals ) );
        }

        mPrevious.reset();
        mFade.Begin( seconds, true );
    }

    auto Animator::Play( const CharacterClip *clip, const f32 seconds, const bool loop ) -> void {
        const auto follows{ mIsPlaying && !mUsesGraph && mPlayer && !mFade.IsActive() };

        if ( seconds <= 0.0f ) {
            mFade.Stop();
            mPrevious.reset();
        }
        else if ( follows ) {
            mPrevious = eastl::move( mPlayer );
            mFade.Begin( seconds, false );
        }
        else {
            LeavePose( seconds );
        }

        mPlayer = eastl::make_unique<ClipPlayer>( clip, loop );
        mPlaysOnce = !loop;
        mUsesGraph = false;
        mIsPlaying = true;
        Evaluate( 0.0f );
    }

    auto Animator::CrossFadeAnimation( const eastl::string_view name, const f32 seconds ) -> bool {
        const auto *clip{ mPoses.empty() ? nullptr : mClips->Find( name ) };

        if ( !clip ) {
            return false;
        }

        mAnimation.Reset();
        mAnimationReference = {};
        Play( clip, glm::clamp( seconds, 0.0f, kLongestTransition ), true );
        return true;
    }

    auto Animator::PlayOnce( const eastl::string_view name, const f32 seconds ) -> bool {
        const auto *clip{ mPoses.empty() ? nullptr : mClips->Find( name ) };

        if ( !clip ) {
            return false;
        }

        mAnimation.Reset();
        mAnimationReference = {};
        Play( clip, glm::clamp( seconds, 0.0f, kLongestTransition ), false );
        return true;
    }

    auto Animator::GetFirstPose( const eastl::string_view name ) -> eastl::vector<float4x4> {
        const auto *clip{ mPoses.empty() ? nullptr : mClips->Find( name ) };

        if ( !clip ) {
            return {};
        }

        const auto &skeleton{ *mModel->GetSkeleton()->GetOzzSkeleton() };
        Pose pose{ skeleton.joint_rest_poses().begin(), skeleton.joint_rest_poses().end() };
        ClipPlayer player{ clip, false };
        player.Sample( 0, GetView( pose ) );

        const SkeletonPose joints{ skeleton, GetView( pose ) };
        eastl::vector<float4x4> matrices{};

        for ( i32 joint{}; joint < skeleton.num_joints(); ++joint ) {
            matrices.push_back( joints.GetModel( joint ).ToMatrix() );
        }

        return matrices;
    }

    auto Animator::PlayAnimation( const eastl::string_view name ) -> void {
        if ( !CrossFadeAnimation( name, mTransitionDuration ) ) {
            MKT_CORE_LOGGER_WARN( "Cannot play animation {}", name );
        }
    }

    auto Animator::SetCurrentAnimation( const eastl::string_view name ) -> void {
        const auto usesGraph{ mUsesGraph };

        if ( CrossFadeAnimation( name, 0.0f ) ) {
            StopCurrentAnimation();
            // Choosing a clip is no reason to leave the graph.
            mUsesGraph = usesGraph;
        }
    }

    auto Animator::SetAnimation( core::Ref<asset::Animation> animation, asset::AssetRef<asset::Animation> reference ) -> void {
        const auto *clip{ animation && !mPoses.empty() ? mClips->Add( animation ) : nullptr };

        if ( !clip ) {
            return;
        }

        mAnimation = eastl::move( animation );
        mAnimationReference = eastl::move( reference );
        Play( clip, 0.0f, true );
    }

    auto Animator::KeepAnimationReference( asset::AssetRef<asset::Animation> reference ) -> void {
        mAnimationReference = eastl::move( reference );
    }

    auto Animator::SetAnimationTime( const f32 seconds ) -> void {
        if ( !mPlayer || mPlayer->GetDuration() <= 0.0f ) {
            return;
        }

        const auto duration{ mPlayer->GetDuration() };
        mFade.Stop();
        mPrevious.reset();
        mUsesGraph = false;
        // The very end is the last frame, not the first.
        mPlayer->SetProgress( glm::clamp( seconds, 0.0f, duration * ( 1.0f - glm::epsilon<f32>() ) ) / duration );
        mOutput.Clear();
        mPlayer->AddCurves( 1.0f, mOutput );
        Evaluate( 0.0f );
    }

    auto Animator::SetClipLayers( const eastl::span<const ClipLayer> layers ) -> void {
        if ( !mClips ) {
            return;
        }

        mLayers.resize( layers.size() );

        for ( usize index{}; index < layers.size(); ++index ) {
            auto &layer{ mLayers[index] };
            const auto &wanted{ layers[index] };

            if ( !layer.mPlayer || layer.mSettings.mClip != wanted.mClip || layer.mSettings.mLoops != wanted.mLoops || !( layer.mSettings.mAsset == wanted.mAsset ) ) {
                layer.mPlayer = eastl::make_unique<ClipPlayer>( wanted.mAsset ? mClips->Add( wanted.mAsset ) : mClips->Find( wanted.mClip ), wanted.mLoops );
            }

            layer.mSettings = wanted;

            if ( const auto duration{ layer.mPlayer->GetDuration() }; duration > 0.0f ) {
                layer.mPlayer->SetProgress( glm::max( wanted.mSeconds, 0.0f ) / duration );
            }
        }
    }

    auto Animator::GetRootStep( const eastl::string_view name, const f32 seconds, const bool loops ) -> RootStep {
        const auto *clip{ mClips ? mClips->Find( name ) : nullptr };

        if ( !clip || !clip->mRootPath || clip->mDuration <= 0.0f ) {
            return {};
        }

        const auto last{ loops ? seconds : glm::min( seconds, clip->mDuration ) };
        const auto rounds{ static_cast<u32>( last / clip->mDuration ) };
        const auto round{ clip->mRootPath->GetStep( 0.0f, clip->mDuration ) };
        RootStep whole{};

        const auto add{ [&whole]( const RootStep &step ) {
            whole.mMove += glm::angleAxis( whole.mTurn, float3{ 0.0f, 1.0f, 0.0f } ) * step.mMove;
            whole.mTurn += step.mTurn;
        } };

        for ( u32 index{}; index < rounds; ++index ) {
            add( round );
        }

        if ( const auto rest{ last - static_cast<f32>( rounds ) * clip->mDuration }; rest > 0.0f ) {
            add( clip->mRootPath->GetStep( 0.0f, rest ) );
        }

        whole.mMove *= clip->mRootScale;
        return whole;
    }

    auto Animator::PlayGraph( const f32 seconds ) -> bool {
        if ( !mGraph ) {
            return false;
        }

        if ( !mUsesGraph && seconds > 0.0f ) {
            LeavePose( glm::min( seconds, kLongestTransition ) );
        }

        mUsesGraph = true;
        mIsPlaying = true;
        return true;
    }

    auto Animator::PlayCurrentAnimation() -> void {
        if ( mGraph ) {
            mGraph.reset();
            MakeGraph();
            mFade.Stop();
            ( void )PlayGraph( 0.0f );
        }
        else if ( mPlayer && mPlayer->GetClip() ) {
            Play( mPlayer->GetClip(), 0.0f, true );
        }
    }

    auto Animator::StopCurrentAnimation() -> void {
        mIsPlaying = false;
        mFade.Stop();
        mPrevious.reset();
        mOutput.Clear();
    }

    auto Animator::Advance( const f32 seconds ) -> void {
        mOutput.Clear();
        mFade.Advance( seconds );

        if ( mUsesGraph ) {
            mGraph->Update( seconds, mOutput );
            return;
        }

        const auto advance{ [&]( ClipPlayer &player, const f32 weight, const bool speaks ) {
            if ( const auto duration{ player.GetDuration() }; duration > 0.0f ) {
                player.Advance( seconds / duration, { .mSeconds = seconds, .mWeight = weight, .mSpeaks = speaks }, mOutput );
            }
        } };

        if ( !mFade.IsActive() ) {
            mPrevious.reset();
        }

        if ( mPrevious ) {
            advance( *mPrevious, 1.0f - mFade.GetWeight(), false );
        }

        if ( !mPlayer ) {
            return;
        }

        advance( *mPlayer, mFade.GetWeight(), true );

        // The end of a clip that plays once overlaps the graph, so the pose never stands still.
        if ( mPlaysOnce && mGraph && ( 1.0f - mPlayer->GetProgress() ) * mPlayer->GetDuration() <= mTransitionDuration ) {
            ( void )PlayGraph( mTransitionDuration );
        }
    }

    auto Animator::IsHeld() const -> bool {
        return !mLayers.empty() || eastl::any_of( mPoses.begin(), mPoses.end(), []( const ArmaturePose &pose ) {
            return pose.mConstraints.IsActive();
        } );
    }

    auto Animator::Update( const f32 deltaTime ) -> void {
        MKT_BEGIN_PROFILER();
        mPending += glm::max( deltaTime, 0.0f );

        // Far characters take turns, so their work spreads over the frames.
        if ( ( ++mFrame + mDetail.mTurn ) % mDetail.mInterval != 0 ) {
            // Curves hold their value in between: a face would flicker.
            mOutput.mRoot = {};
            mOutput.mEvents.clear();
            return;
        }

        const auto seconds{ mPending };
        mPending = 0.0f;

        if ( mIsPlaying && ( mPlayer || mUsesGraph ) ) {
            Advance( seconds );
            Evaluate( seconds );
        }
        else if ( const auto held{ IsHeld() }; held || mWasHeld || ( mRig && mRig->IsBusy() ) ) {
            // A still pose is only made again while something moves its joints.
            Evaluate( seconds );
        }
    }

    // ---------------------------------------------------------------- Making the pose

    auto Animator::EvaluatePose() -> void {
        Evaluate( 0.0f );
    }

    auto Animator::Evaluate( const f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        // A solver's weight may be a parameter of the graph or a curve of the clips.
        const RigInstance::WeightReader weights{ [this]( const eastl::string_view name ) {
            const auto *parameter{ mUsesGraph ? mGraph->FindParameter( name ) : nullptr };

            if ( parameter ) {
                return *parameter;
            }

            const auto curve{ mOutput.mCurves.find( eastl::string{ name } ) };
            return curve == mOutput.mCurves.end() ? 1.0f : curve->second;
        } };

        for ( u32 armature{}; armature < mPoses.size(); ++armature ) {
            EvaluateArmature( armature, seconds, weights );
            FinishArmature( armature );
        }

        // Layers of a clip that doesn't play start from nothing each time.
        if ( !mIsPlaying && ( !mLayers.empty() || mWasLayered ) ) {
            mOutput.mCurves.clear();
        }

        for ( const auto &layer: mLayers ) {
            layer.mPlayer->BlendCurves( glm::clamp( layer.mSettings.mWeight, 0.0f, 1.0f ), mOutput );
        }

        mWasHeld = IsHeld() || ( mRig && mRig->IsBusy() );
        mWasLayered = !mLayers.empty();
    }

    auto Animator::EvaluateArmature( const u32 armature, const f32 seconds, const RigInstance::WeightReader &weights ) -> void {
        auto &pose{ mPoses[armature] };
        const auto &skeleton{ *mModel->GetSkeleton( armature ) };
        const auto locals{ GetView( pose.mLocals ) };
        auto *rig{ armature == 0 && mDetail.mSolvesRig ? mRig.get() : nullptr };
        auto &pool{ PosePool::GetForThread() };

        if ( mUsesGraph ) {
            const PoseContext context{
                .mSkeleton = skeleton,
                .mArmature = armature,
                .mSeconds = seconds,
                .mRig = rig,
                .mWeights = weights,
                .mPool = pool,
            };
            mGraph->Evaluate( context, locals );
            mFade.Apply( armature, {}, locals );
        }
        else if ( mPlayer ) {
            const auto rest{ GetRestPose( *skeleton.GetOzzSkeleton() ) };
            CopyPose( rest, locals );
            mPlayer->Sample( armature, locals );

            if ( mPrevious ) {
                const PosePool::Lease from{ pool, locals.size() };
                CopyPose( rest, from.Get() );
                mPrevious->Sample( armature, from.Get() );
                mFade.Apply( armature, from.Get(), locals );
            }
            else {
                mFade.Apply( armature, {}, locals );
            }
        }

        else if ( !mLayers.empty() || mWasLayered ) {
            CopyPose( GetRestPose( *skeleton.GetOzzSkeleton() ), locals );
        }

        for ( const auto &layer: mLayers ) {
            // The clip leaves joints it doesn't move as they are.
            const PosePool::Lease over{ pool, locals.size() };
            CopyPose( locals, over.Get() );
            layer.mPlayer->Sample( armature, over.Get() );
            BlendPoses( locals, over.Get(), glm::clamp( layer.mSettings.mWeight, 0.0f, 1.0f ), locals );
        }

        pose.mSolved = pose.mLocals;

        if ( rig && !( mUsesGraph && mGraph->RunsRig() ) ) {
            rig->Solve( GetView( pose.mSolved ), 1.0f, seconds, weights );
        }
    }

    auto Animator::FinishArmature( const u32 armature ) -> void {
        auto &pose{ mPoses[armature] };
        const auto &skeleton{ *mModel->GetSkeleton( armature )->GetOzzSkeleton() };

        ozz::animation::LocalToModelJob job{};
        job.skeleton = &skeleton;
        job.input = ozz::make_span( pose.mSolved );
        job.output = ozz::make_span( pose.mModels );

        if ( !job.Run() ) {
            return;
        }

        if ( pose.mConstraints.IsActive() ) {
            // Scripts look for the ground under the feet as the clip has them. Their own corrections
            // from last frame would pin the walk to the spot.
            StoreMatrices( pose.mModels, pose.mUnconstrainedMatrices );
            pose.mConstraints.Apply( skeleton, GetView( pose.mSolved ), pose.mModels );
        }
        else {
            pose.mUnconstrainedMatrices.clear();
        }

        StoreMatrices( pose.mModels, pose.mFinalMatrices );
        ++pose.mRevision;
    }

    // ---------------------------------------------------------------- Ragdoll

    auto Animator::CopyAnimationPose( eastl::vector<float4x4> &matrices, const u32 armature ) const -> void {
        if ( armature < mPoses.size() ) {
            StoreMatrices( mPoses[armature].mModels, matrices );
        }
        else {
            matrices.clear();
        }
    }

    auto Animator::PublishPhysicsPose( const eastl::span<const float4x4> matrices, const eastl::span<const f32> weights, const u32 armature ) -> void {
        MKT_BEGIN_PROFILER();

        if ( armature >= mPoses.size() || matrices.size() != mPoses[armature].mFinalMatrices.size() || weights.size() != matrices.size() ) {
            return;
        }

        auto &pose{ mPoses[armature] };
        eastl::vector<float4x4> animated{};
        StoreMatrices( pose.mModels, animated );

        for ( usize joint{}; joint < matrices.size(); ++joint ) {
            // Blends with the animated pose, never with last frame's result.
            const auto &from{ animated[joint] };
            const auto &to{ matrices[joint] };
            const auto weight{ glm::clamp( weights[joint], 0.0f, 1.0f ) };
            const float3 scale{ glm::length( float3{ from[0] } ), glm::length( float3{ from[1] } ), glm::length( float3{ from[2] } ) };
            const auto getRotation{ []( const float4x4 &matrix ) {
                return glm::normalize( glm::quat_cast( float3x3{ glm::normalize( float3{ matrix[0] } ), glm::normalize( float3{ matrix[1] } ), glm::normalize( float3{ matrix[2] } ) } ) );
            } };

            const auto place{ glm::mix( float3{ from[3] }, float3{ to[3] }, weight ) };
            const auto rotation{ glm::slerp( getRotation( from ), getRotation( to ), weight ) };
            pose.mFinalMatrices[joint] = glm::translate( float4x4{ 1.0f }, place ) * glm::mat4_cast( rotation ) * glm::scale( float4x4{ 1.0f }, scale );
        }

        ++pose.mRevision;
    }

    // ---------------------------------------------------------------- Settings and queries

    auto Animator::SetSuspended( const bool suspended ) -> void {
        mIsSuspended = suspended;
    }

    auto Animator::SetDetail( const AnimationDetail &detail ) -> void {
        mDetail = detail;
        mDetail.mInterval = glm::max( mDetail.mInterval, 1u );
    }

    auto Animator::SetTransitionDuration( const f32 seconds ) -> void {
        mTransitionDuration = glm::clamp( seconds, 0.0f, kLongestTransition );
    }

    auto Animator::IsPlaying() const -> bool {
        return mIsPlaying;
    }

    auto Animator::IsSuspended() const -> bool {
        return mIsSuspended;
    }

    auto Animator::GetModel() const -> asset::ModelHandle {
        return mModel;
    }

    auto Animator::GetCurrentAnimation() const -> const SkinnedAnimation * {
        const auto *clip{ mPlayer ? mPlayer->GetClip() : nullptr };

        if ( !clip ) {
            return nullptr;
        }

        const auto track{ eastl::find_if( clip->mTracks.begin(), clip->mTracks.end(), []( const CharacterClip::Track &candidate ) {
            return candidate.mClip != nullptr;
        } ) };

        return track == clip->mTracks.end() ? nullptr : track->mClip;
    }

    auto Animator::GetAnimationList() const -> const asset::AnimationList & {
        return mModel->GetAnimations();
    }

    auto Animator::GetAnimationTime() const -> f32 {
        return mPlayer ? mPlayer->GetTime() : 0.0f;
    }

    auto Animator::GetAnimationAsset() const -> core::Ref<asset::Animation> {
        return mAnimation;
    }

    auto Animator::GetAnimationReference() const -> const asset::AssetRef<asset::Animation> & {
        return mAnimationReference;
    }

    auto Animator::GetTransitionDuration() const -> f32 {
        return mTransitionDuration;
    }

    auto Animator::GetGraph() -> AnimationGraphInstance * {
        return mGraph.get();
    }

    auto Animator::GetGraph() const -> const AnimationGraphInstance * {
        return mGraph.get();
    }

    auto Animator::GetGraphPath() const -> const filesystem::Path & {
        return mGraphPath;
    }

    auto Animator::IsGraphPlaying() const -> bool {
        return mIsPlaying && mUsesGraph;
    }

    auto Animator::GetRig() -> RigInstance * {
        return mRig.get();
    }

    auto Animator::GetRig() const -> const RigInstance * {
        return mRig.get();
    }

    auto Animator::GetRigPath() const -> const filesystem::Path & {
        return mRigPath;
    }

    auto Animator::GetOutput() const -> const AnimationOutput & {
        return mOutput;
    }

    auto Animator::SetEventValue( const f32 value ) -> void {
        mEventValue = value;
    }

    auto Animator::GetEventValue() const -> f32 {
        return mEventValue;
    }

    auto Animator::TakeEvents() -> eastl::vector<AnimationEvent> {
        return eastl::exchange( mOutput.mEvents, {} );
    }

    auto Animator::GetConstraints( const u32 armature ) -> JointConstraints & {
        return mPoses.at( armature ).mConstraints;
    }

    auto Animator::GetJointModelMatrices( const u32 armature ) const -> const eastl::vector<float4x4> & {
        static const eastl::vector<float4x4> empty{};
        return armature < mPoses.size() ? mPoses[armature].mFinalMatrices : empty;
    }

    auto Animator::GetUnconstrainedJointModelMatrices( const u32 armature ) const -> const eastl::vector<float4x4> & {
        const auto changed{ armature < mPoses.size() && !mPoses[armature].mUnconstrainedMatrices.empty() };
        return changed ? mPoses[armature].mUnconstrainedMatrices : GetJointModelMatrices( armature );
    }

    auto Animator::GetPoseRevision( const u32 armature ) const -> u64 {
        return armature < mPoses.size() ? mPoses[armature].mRevision : 0;
    }

    auto Animator::FindJoint( const eastl::string_view name, const u32 armature ) const -> i32 {
        return armature < mPoses.size() ? mModel->GetSkeleton( armature )->ResolveJoint( name ) : kInvalidJointID;
    }
}// namespace mikoto::animation
