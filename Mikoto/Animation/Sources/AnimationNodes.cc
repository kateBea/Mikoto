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
#include <glm/gtx/quaternion.hpp>

#include <Animation/AnimationGraphInstance.hh>
#include <Animation/AnimationNodes.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr f32 kLongestFade{ 30.0f };
    static constexpr f32 kTiny{ 1e-5f };

    // ---------------------------------------------------------------- PoseFade

    auto PoseFade::Begin( const f32 seconds, const bool frozen ) -> void {
        // Still on the way: the mixed pose becomes the one to leave from.
        mFrozen = frozen || IsActive();

        if ( mFrozen ) {
            eastl::swap( mFrom, mLast );
        }

        mElapsed = 0.0f;
        mDuration = glm::clamp( seconds, 0.0f, kLongestFade );
    }

    auto PoseFade::Remember( const u32 armature, const ConstPoseView pose ) -> void {
        mLast.resize( eastl::max( mLast.size(), static_cast<usize>( armature ) + 1 ) );
        mLast[armature].assign( pose.begin(), pose.end() );
    }

    auto PoseFade::Stop() -> void {
        mDuration = 0.0f;
        mFrozen = false;
    }

    auto PoseFade::Advance( const f32 seconds ) -> void {
        mElapsed += seconds;

        if ( mElapsed >= mDuration ) {
            Stop();
        }
    }

    auto PoseFade::IsActive() const -> bool {
        return mDuration > 0.0f;
    }

    auto PoseFade::IsFrozen() const -> bool {
        return mFrozen;
    }

    auto PoseFade::GetWeight() const -> f32 {
        return IsActive() ? glm::smoothstep( 0.0f, 1.0f, mElapsed / mDuration ) : 1.0f;
    }

    auto PoseFade::Apply( const u32 armature, const ConstPoseView from, const PoseView pose ) -> void {
        if ( !IsActive() ) {
            return;
        }

        if ( !mFrozen ) {
            BlendPoses( from, pose, GetWeight(), pose );
        }
        else if ( armature < mFrom.size() && mFrom[armature].size() == pose.size() ) {
            BlendPoses( { mFrom[armature].data(), mFrom[armature].size() }, pose, GetWeight(), pose );
        }

        Remember( armature, pose );
    }

    // ---------------------------------------------------------------- Shared by the nodes

    /** A value a parameter gives, followed over some time. */
    class SmoothValue final {
    public:
        auto Update( f32 value, f32 smoothing, f32 seconds ) -> void;
        auto Restart() -> void;

        MKT_NODISCARD auto Get() const -> f32;

    private:
        f32 mValue{};
        bool mStarted{};
    };

    auto SmoothValue::Update( const f32 value, const f32 smoothing, const f32 seconds ) -> void {
        const auto share{ mStarted && smoothing > 0.0f ? 1.0f - glm::exp( -seconds / smoothing ) : 1.0f };
        mValue = glm::mix( mValue, value, share );
        mStarted = true;
    }

    auto SmoothValue::Restart() -> void {
        mStarted = false;
    }

    auto SmoothValue::Get() const -> f32 {
        return mValue;
    }

    static auto GetSpeed( const AnimationGraphInstance &graph, const PoseNode &settings ) -> f32 {
        return settings.mSpeed * graph.GetParameter( settings.mSpeedParameter, 1.0f );
    }

    static auto GetWeight( const AnimationGraphInstance &graph, const PoseNode &settings ) -> f32 {
        return glm::clamp( settings.mWeight * graph.GetParameter( settings.mWeightParameter, 1.0f ), 0.0f, 1.0f );
    }

    static auto Lend( const PoseContext &context ) -> usize {
        return static_cast<usize>( context.mSkeleton.GetOzzSkeleton()->num_soa_joints() );
    }

    // A pose from the pool, holding what @p node makes or the rest pose without one.
    static auto EvaluateInput( const AnimationNodeHandle &node, const PoseContext &context, const PoseView output ) -> void {
        CopyPose( GetRestPose( *context.mSkeleton.GetOzzSkeleton() ), output );

        if ( node ) {
            node->Evaluate( context, output );
        }
    }

    // ---------------------------------------------------------------- Clip

    class ClipNode final : public IAnimationNode {
    public:
        explicit ClipNode( AnimationGraphInstance &graph, const PoseNode &settings );

        auto Restart() -> void override;
        auto Continue( const IAnimationNode &previous ) -> void override;
        auto Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void override;
        auto Evaluate( const PoseContext &context, PoseView output ) -> void override;

        MKT_NODISCARD auto GetProgress() const -> f32 override;
        MKT_NODISCARD auto GetDuration() const -> f32 override;
        MKT_NODISCARD auto GetPresence() const -> f32 override;

    private:
        const PoseNode &mSettings;
        ClipPlayer mPlayer;
    };

    ClipNode::ClipNode( AnimationGraphInstance &graph, const PoseNode &settings )
        : mSettings{ settings },
          mPlayer{ graph.GetClips().Find( settings.mClip ), settings.mLoop } {
    }

    auto ClipNode::Restart() -> void {
        mPlayer.SetProgress( 0.0f );
    }

    auto ClipNode::Continue( const IAnimationNode &previous ) -> void {
        mPlayer.SetProgress( previous.GetProgress() );
    }

    auto ClipNode::Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void {
        graph.CountNode( mSettings.mID, step.mWeight );

        if ( const auto duration{ mPlayer.GetDuration() }; duration > 0.0f ) {
            mPlayer.Advance( step.mSeconds * GetSpeed( graph, mSettings ) / duration, step, graph.GetOutput() );
        }
    }

    auto ClipNode::Evaluate( const PoseContext &context, const PoseView output ) -> void {
        mPlayer.Sample( context.mArmature, output );
    }

    auto ClipNode::GetProgress() const -> f32 {
        return mPlayer.GetProgress();
    }

    auto ClipNode::GetDuration() const -> f32 {
        return mPlayer.GetDuration();
    }

    auto ClipNode::GetPresence() const -> f32 {
        return 1.0f;
    }

    // ---------------------------------------------------------------- Blend space

    // All its clips keep step: at any moment each is the same share of the way through, so feet of a walk
    // and of a run touch the ground together.
    class BlendSpaceNode final : public IAnimationNode {
    public:
        explicit BlendSpaceNode( AnimationGraphInstance &graph, const PoseNode &settings );

        auto Restart() -> void override;
        auto Continue( const IAnimationNode &previous ) -> void override;
        auto Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void override;
        auto Evaluate( const PoseContext &context, PoseView output ) -> void override;

        MKT_NODISCARD auto GetProgress() const -> f32 override;
        MKT_NODISCARD auto GetDuration() const -> f32 override;
        MKT_NODISCARD auto GetPresence() const -> f32 override;

    private:
        // [Internal usage]
        auto UpdateWeights() -> void;

    private:
        const PoseNode &mSettings;
        eastl::vector<eastl::unique_ptr<ClipPlayer>> mPlayers{};
        eastl::vector<f32> mWeights{};
        SmoothValue mX{};
        SmoothValue mY{};
        f32 mDuration{};
    };

    BlendSpaceNode::BlendSpaceNode( AnimationGraphInstance &graph, const PoseNode &settings )
        : mSettings{ settings },
          mWeights( settings.mPoints.size() ) {
        for ( const auto &point: settings.mPoints ) {
            mPlayers.push_back( eastl::make_unique<ClipPlayer>( graph.GetClips().Find( point.mClip ), settings.mLoop ) );
        }
    }

    auto BlendSpaceNode::Restart() -> void {
        mX.Restart();
        mY.Restart();

        for ( const auto &player: mPlayers ) {
            player->SetProgress( 0.0f );
        }
    }

    auto BlendSpaceNode::Continue( const IAnimationNode &previous ) -> void {
        const auto &space{ static_cast<const BlendSpaceNode &>( previous ) };
        mX = space.mX;
        mY = space.mY;

        for ( const auto &player: mPlayers ) {
            player->SetProgress( space.GetProgress() );
        }
    }

    // Gradient band interpolation ( Johansen, "Automated Semi-Procedural Animation for Character
    // Locomotion", 2009 ): a point counts fully on itself and fades out toward each other one. It needs no
    // triangles, and works on a line as on a plane.
    auto BlendSpaceNode::UpdateWeights() -> void {
        const float2 place{ mX.Get(), mSettings.mParameterY == kInvalidGraphID ? 0.0f : mY.Get() };
        const auto &points{ mSettings.mPoints };
        f32 total{};

        for ( usize index{}; index < points.size(); ++index ) {
            auto weight{ 1.0f };

            for ( usize other{}; other < points.size(); ++other ) {
                const auto way{ points[other].mPosition - points[index].mPosition };
                const auto length{ glm::dot( way, way ) };

                if ( length > kTiny ) {
                    weight = glm::min( weight, 1.0f - glm::dot( place - points[index].mPosition, way ) / length );
                }
            }

            mWeights[index] = mPlayers[index]->GetClip() ? glm::clamp( weight, 0.0f, 1.0f ) : 0.0f;
            total += mWeights[index];
        }

        if ( total > 0.0f ) {
            for ( auto &weight: mWeights ) {
                weight /= total;
            }
        }
    }

    auto BlendSpaceNode::Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void {
        graph.CountNode( mSettings.mID, step.mWeight );
        mX.Update( graph.GetParameter( mSettings.mParameterX, 0.0f ), mSettings.mSmoothing, step.mSeconds );
        mY.Update( graph.GetParameter( mSettings.mParameterY, 0.0f ), mSettings.mSmoothing, step.mSeconds );
        UpdateWeights();

        f32 pace{};

        for ( usize index{}; index < mPlayers.size(); ++index ) {
            if ( mWeights[index] > 0.0f ) {
                pace += mWeights[index] * mSettings.mPoints[index].mSpeed / mPlayers[index]->GetDuration();
            }
        }

        mDuration = pace > 0.0f ? 1.0f / pace : 0.0f;
        const auto loudest{ static_cast<usize>( eastl::max_element( mWeights.begin(), mWeights.end() ) - mWeights.begin() ) };
        const auto loops{ step.mSeconds * GetSpeed( graph, mSettings ) * pace };

        // The ones nobody sees keep step too.
        for ( usize index{}; index < mPlayers.size(); ++index ) {
            const AnimationStep part{
                .mSeconds = step.mSeconds,
                .mWeight = step.mWeight * mWeights[index],
                .mSpeaks = step.mSpeaks && index == loudest,
            };
            mPlayers[index]->Advance( loops, part, graph.GetOutput() );
        }
    }

    auto BlendSpaceNode::Evaluate( const PoseContext &context, const PoseView output ) -> void {
        const PosePool::Lease lease{ context.mPool, output.size() };
        const auto rest{ GetRestPose( *context.mSkeleton.GetOzzSkeleton() ) };
        f32 sum{};

        for ( usize index{}; index < mPlayers.size(); ++index ) {
            if ( mWeights[index] <= 0.0f ) {
                continue;
            }

            sum += mWeights[index];

            if ( sum == mWeights[index] ) {
                mPlayers[index]->Sample( context.mArmature, output );
                continue;
            }

            CopyPose( rest, lease.Get() );
            mPlayers[index]->Sample( context.mArmature, lease.Get() );
            BlendPoses( output, lease.Get(), mWeights[index] / sum, output );
        }
    }

    auto BlendSpaceNode::GetProgress() const -> f32 {
        return mPlayers.empty() ? 0.0f : mPlayers.front()->GetProgress();
    }

    auto BlendSpaceNode::GetDuration() const -> f32 {
        return mDuration;
    }

    auto BlendSpaceNode::GetPresence() const -> f32 {
        return 1.0f;
    }

    // ---------------------------------------------------------------- Blend, additive, layer

    // Two inputs and how much the second one counts.
    class MixNode final : public IAnimationNode {
    public:
        explicit MixNode( AnimationGraphInstance &graph, const PoseNode &settings, AnimationNodeHandle base, AnimationNodeHandle over );

        auto Restart() -> void override;
        auto Continue( const IAnimationNode &previous ) -> void override;
        auto Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void override;
        auto Evaluate( const PoseContext &context, PoseView output ) -> void override;

        MKT_NODISCARD auto GetProgress() const -> f32 override;
        MKT_NODISCARD auto GetDuration() const -> f32 override;
        MKT_NODISCARD auto GetPresence() const -> f32 override;

    private:
        // [Internal usage]
        auto Add( const PoseContext &context, ConstPoseView over, PoseView output ) -> void;
        auto Layer( const PoseContext &context, ConstPoseView over, PoseView output ) const -> void;

        /** How much the second input shows. */
        MKT_NODISCARD auto GetShare() const -> f32;

    private:
        const PoseNode &mSettings;
        AnimationNodeHandle mBase{};
        AnimationNodeHandle mOver{};
        ClipPlayer mReference;
        SmoothValue mWeight{};
    };

    MixNode::MixNode( AnimationGraphInstance &graph, const PoseNode &settings, AnimationNodeHandle base, AnimationNodeHandle over )
        : mSettings{ settings },
          mBase{ eastl::move( base ) },
          mOver{ eastl::move( over ) },
          mReference{ settings.mReference.empty() ? nullptr : graph.GetClips().Find( settings.mReference ), false } {
    }

    auto MixNode::Restart() -> void {
        mWeight.Restart();

        for ( const auto *input: { &mBase, &mOver } ) {
            if ( *input ) {
                ( *input )->Restart();
            }
        }
    }

    auto MixNode::Continue( const IAnimationNode &previous ) -> void {
        mWeight = static_cast<const MixNode &>( previous ).mWeight;
    }

    auto MixNode::Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void {
        graph.CountNode( mSettings.mID, step.mWeight );
        mWeight.Update( GetWeight( graph, mSettings ), mSettings.mSmoothing, step.mSeconds );
        const auto weight{ mWeight.Get() };

        // Only a plain blend takes from the first what it gives to the second.
        const auto blends{ mSettings.mType == PoseNodeType::eBlend };

        if ( mBase ) {
            mBase->Update( graph, {
                .mSeconds = step.mSeconds,
                .mWeight = step.mWeight * ( blends ? 1.0f - weight : 1.0f ),
                .mSpeaks = step.mSpeaks && ( !blends || weight < 0.5f ),
            } );
        }

        if ( mOver ) {
            mOver->Update( graph, {
                .mSeconds = step.mSeconds,
                .mWeight = step.mWeight * weight,
                .mSpeaks = step.mSpeaks && ( blends ? weight >= 0.5f : weight > 0.0f ),
            } );
        }
    }

    auto MixNode::GetShare() const -> f32 {
        return mOver ? mWeight.Get() * mOver->GetPresence() : 0.0f;
    }

    auto MixNode::Add( const PoseContext &context, const ConstPoseView over, const PoseView output ) -> void {
        const PosePool::Lease reference{ context.mPool, output.size() };
        CopyPose( GetRestPose( *context.mSkeleton.GetOzzSkeleton() ), reference.Get() );
        mReference.Sample( context.mArmature, reference.Get() );
        AddPose( over, reference.Get(), GetShare(), output );
    }

    auto MixNode::Layer( const PoseContext &context, const ConstPoseView over, const PoseView output ) const -> void {
        const auto mask{ context.mRig ? context.mRig->FindMask( mSettings.mMask ) : JointWeightsView{} };

        if ( mask.size() != output.size() ) {
            return;
        }

        if ( !mSettings.mKeepsDirection ) {
            BlendPoses( output, over, GetShare(), output, mask );
            return;
        }

        // The topmost masked joints get the turn they have in the second input, seen from the model.
        const auto &runtime{ *context.mSkeleton.GetOzzSkeleton() };
        const SkeletonPose second{ runtime, over };
        BlendPoses( output, over, GetShare(), output, mask );
        SkeletonPose mixed{ runtime, output };
        const auto *weights{ reinterpret_cast<const f32 *>( mask.data() ) };

        for ( i32 joint{}; joint < runtime.num_joints(); ++joint ) {
            const auto parent{ mixed.GetParent( joint ) };
            const auto last{ parent == kInvalidJointID ? 0.0f : weights[parent] };

            if ( weights[joint] > last ) {
                // What the joints above have not made up for yet.
                const auto share{ last < 1.0f ? ( weights[joint] - last ) / ( 1.0f - last ) : 0.0f };
                mixed.SetRotation( joint, glm::slerp( mixed.GetModel( joint ).mRotation, second.GetModel( joint ).mRotation, share * GetShare() ) );
            }
        }

        mixed.Write( output );
    }

    auto MixNode::Evaluate( const PoseContext &context, const PoseView output ) -> void {
        const auto weight{ GetShare() };
        EvaluateInput( mBase, context, output );

        if ( weight <= 0.0f ) {
            return;
        }

        const PosePool::Lease over{ context.mPool, output.size() };
        EvaluateInput( mOver, context, over.Get() );

        if ( mSettings.mType == PoseNodeType::eAdditive ) {
            Add( context, over.Get(), output );
        }
        else if ( mSettings.mType == PoseNodeType::eLayer ) {
            Layer( context, over.Get(), output );
        }
        else {
            BlendPoses( output, over.Get(), weight, output );
        }
    }

    auto MixNode::GetProgress() const -> f32 {
        const auto &main{ mBase ? mBase : mOver };
        return main ? main->GetProgress() : 0.0f;
    }

    auto MixNode::GetDuration() const -> f32 {
        const auto &main{ mBase ? mBase : mOver };
        return main ? main->GetDuration() : 0.0f;
    }

    auto MixNode::GetPresence() const -> f32 {
        return 1.0f;
    }

    // ---------------------------------------------------------------- State machine

    class StateMachineNode final : public IAnimationNode {
    public:
        explicit StateMachineNode( AnimationGraphInstance &graph, const PoseNode &settings, const StateMachine &machine );

        auto Restart() -> void override;
        auto Continue( const IAnimationNode &previous ) -> void override;
        auto Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void override;
        auto Evaluate( const PoseContext &context, PoseView output ) -> void override;

        MKT_NODISCARD auto GetProgress() const -> f32 override;
        MKT_NODISCARD auto GetDuration() const -> f32 override;
        MKT_NODISCARD auto GetPresence() const -> f32 override;

    private:
        // [Internal constants]
        static constexpr usize kNoState{ ~usize{} };

    private:
        // [Internal usage]
        auto TakeTransition( AnimationGraphInstance &graph ) -> void;

        MKT_NODISCARD auto FindState( GraphID state ) const -> usize;
        MKT_NODISCARD auto HasPose( usize state ) const -> bool;
        MKT_NODISCARD auto CanTake( const AnimationGraphInstance &graph, const MachineTransition &transition ) const -> bool;
        MKT_NODISCARD static auto Holds( const AnimationGraphInstance &graph, const TransitionCondition &condition ) -> bool;

    private:
        const PoseNode &mSettings;
        const StateMachine &mMachine;
        /** By state. */
        eastl::vector<AnimationNodeHandle> mStates{};
        usize mCurrent{ kNoState };
        usize mPrevious{ kNoState };
        GraphID mTransition{};
        PoseFade mFade{};
        f32 mSeconds{};
        // Now, and when the fade began.
        f32 mPresence{ 1.0f };
        f32 mLeftPresence{ 1.0f };
        /** A state that starts over leaves its own last pose, which has to be there. */
        bool mStartsOver{};
    };

    StateMachineNode::StateMachineNode( AnimationGraphInstance &graph, const PoseNode &settings, const StateMachine &machine )
        : mSettings{ settings },
          mMachine{ machine } {
        for ( const auto &state: machine.mStates ) {
            const auto *poses{ graph.GetGraph()->FindGraph( state.mGraph ) };
            const auto *output{ poses ? poses->GetOutput() : nullptr };
            mStates.push_back( output ? CreateAnimationNode( graph, *poses, output->mInputs.front() ) : nullptr );
        }

        mCurrent = FindState( machine.mEntry );
        mPresence = HasPose( mCurrent ) ? 1.0f : 0.0f;
        mStartsOver = eastl::any_of( machine.mTransitions.begin(), machine.mTransitions.end(), []( const MachineTransition &transition ) {
            return transition.mFrom == transition.mTo;
        } );
    }

    auto StateMachineNode::FindState( const GraphID state ) const -> usize {
        const auto *found{ mMachine.FindState( state ) };
        return found ? static_cast<usize>( found - mMachine.mStates.begin() ) : kNoState;
    }

    auto StateMachineNode::HasPose( const usize state ) const -> bool {
        return state != kNoState && mStates[state] != nullptr;
    }

    auto StateMachineNode::Restart() -> void {
        mCurrent = FindState( mMachine.mEntry );
        mPrevious = kNoState;
        mTransition = kInvalidGraphID;
        mSeconds = 0.0f;
        mPresence = HasPose( mCurrent ) ? 1.0f : 0.0f;
        mFade.Stop();

        if ( mCurrent != kNoState && mStates[mCurrent] ) {
            mStates[mCurrent]->Restart();
        }
    }

    auto StateMachineNode::Continue( const IAnimationNode &previous ) -> void {
        const auto &machine{ static_cast<const StateMachineNode &>( previous ) };
        const auto id{ machine.mCurrent == kNoState ? kInvalidGraphID : machine.mMachine.mStates[machine.mCurrent].mID };

        if ( const auto state{ FindState( id ) }; state != kNoState ) {
            mCurrent = state;
            mSeconds = machine.mSeconds;
        }
    }

    auto StateMachineNode::Holds( const AnimationGraphInstance &graph, const TransitionCondition &condition ) -> bool {
        const auto value{ graph.GetParameter( condition.mParameter, 0.0f ) };
        const auto *parameter{ graph.GetGraph()->FindParameter( condition.mParameter ) };

        if ( parameter && parameter->mType == GraphParameterType::eTrigger ) {
            return value > 0.0f;
        }

        switch ( condition.mComparison ) {
            case ConditionOperator::eNotEqual:
                return glm::abs( value - condition.mThreshold ) > kTiny;
            case ConditionOperator::eGreater:
                return value > condition.mThreshold;
            case ConditionOperator::eLess:
                return value < condition.mThreshold;
            case ConditionOperator::eGreaterEqual:
                return value >= condition.mThreshold;
            case ConditionOperator::eLessEqual:
                return value <= condition.mThreshold;
            default:
                return glm::abs( value - condition.mThreshold ) <= kTiny;
        }
    }

    auto StateMachineNode::CanTake( const AnimationGraphInstance &graph, const MachineTransition &transition ) const -> bool {
        const auto here{ mMachine.mStates[mCurrent].mID };
        const auto fromAny{ transition.mFrom == kInvalidGraphID };

        if ( !transition.mEnabled || ( fromAny ? transition.mTo == here : transition.mFrom != here ) || FindState( transition.mTo ) == kNoState ) {
            return false;
        }

        // One without any rule would leave at once.
        if ( !transition.mHasExitTime && transition.mConditions.empty() ) {
            return false;
        }

        const auto progress{ mStates[mCurrent] ? mStates[mCurrent]->GetProgress() : transition.mExitTime };

        if ( transition.mHasExitTime && progress < transition.mExitTime ) {
            return false;
        }

        return eastl::all_of( transition.mConditions.begin(), transition.mConditions.end(), [&graph]( const TransitionCondition &condition ) {
            return Holds( graph, condition );
        } );
    }

    auto StateMachineNode::TakeTransition( AnimationGraphInstance &graph ) -> void {
        const auto &transitions{ mMachine.mTransitions };
        const auto taken{ eastl::find_if( transitions.begin(), transitions.end(), [&]( const MachineTransition &transition ) {
            return CanTake( graph, transition );
        } ) };

        if ( taken == transitions.end() ) {
            return;
        }

        for ( const auto &condition: taken->mConditions ) {
            graph.ConsumeTrigger( condition.mParameter );
        }

        const auto next{ FindState( taken->mTo ) };
        mFade.Begin( taken->mBlendDuration, next == mCurrent );
        mPrevious = mFade.IsFrozen() ? kNoState : mCurrent;
        mCurrent = next;
        mLeftPresence = mPresence;
        mTransition = taken->mID;
        mSeconds = 0.0f;

        if ( mStates[mCurrent] ) {
            mStates[mCurrent]->Restart();
        }
    }

    auto StateMachineNode::Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void {
        graph.CountNode( mSettings.mID, step.mWeight );

        if ( mCurrent == kNoState ) {
            return;
        }

        TakeTransition( graph );
        mFade.Advance( step.mSeconds );
        mSeconds += step.mSeconds;

        if ( !mFade.IsActive() ) {
            mPrevious = kNoState;
            mTransition = kInvalidGraphID;
        }

        const auto weight{ mFade.GetWeight() };
        mPresence = glm::mix( mLeftPresence, HasPose( mCurrent ) ? 1.0f : 0.0f, weight );

        if ( mPrevious != kNoState && mStates[mPrevious] ) {
            mStates[mPrevious]->Update( graph, { .mSeconds = step.mSeconds, .mWeight = step.mWeight * ( 1.0f - weight ), .mSpeaks = false } );
        }

        if ( mStates[mCurrent] ) {
            mStates[mCurrent]->Update( graph, { .mSeconds = step.mSeconds, .mWeight = step.mWeight * weight, .mSpeaks = step.mSpeaks } );
        }

        graph.Report( {
            .mMachine = mMachine.mID,
            .mState = mMachine.mStates[mCurrent].mID,
            .mPrevious = mPrevious == kNoState ? kInvalidGraphID : mMachine.mStates[mPrevious].mID,
            .mTransition = mTransition,
            .mWeight = weight,
            .mSeconds = mSeconds,
            .mProgress = GetProgress(),
        } );
    }

    auto StateMachineNode::Evaluate( const PoseContext &context, const PoseView output ) -> void {
        if ( mCurrent == kNoState ) {
            return;
        }

        // A state without a pose fades by the machine's presence, not through the rest pose.
        if ( mPrevious != kNoState && HasPose( mCurrent ) != HasPose( mPrevious ) ) {
            EvaluateInput( mStates[HasPose( mCurrent ) ? mCurrent : mPrevious], context, output );
            mFade.Remember( context.mArmature, output );
            return;
        }

        EvaluateInput( mStates[mCurrent], context, output );

        if ( mPrevious == kNoState ) {
            mFade.Apply( context.mArmature, {}, output );

            if ( mStartsOver ) {
                mFade.Remember( context.mArmature, output );
            }

            return;
        }

        const PosePool::Lease from{ context.mPool, output.size() };
        EvaluateInput( mStates[mPrevious], context, from.Get() );
        mFade.Apply( context.mArmature, from.Get(), output );
    }

    auto StateMachineNode::GetProgress() const -> f32 {
        return mCurrent != kNoState && mStates[mCurrent] ? mStates[mCurrent]->GetProgress() : 0.0f;
    }

    auto StateMachineNode::GetDuration() const -> f32 {
        return mCurrent != kNoState && mStates[mCurrent] ? mStates[mCurrent]->GetDuration() : 0.0f;
    }

    auto StateMachineNode::GetPresence() const -> f32 {
        return mPresence;
    }

    // ---------------------------------------------------------------- Rig

    class RigNode final : public IAnimationNode {
    public:
        explicit RigNode( const PoseNode &settings, AnimationNodeHandle input );

        auto Restart() -> void override;
        auto Continue( const IAnimationNode &previous ) -> void override;
        auto Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void override;
        auto Evaluate( const PoseContext &context, PoseView output ) -> void override;

        MKT_NODISCARD auto GetProgress() const -> f32 override;
        MKT_NODISCARD auto GetDuration() const -> f32 override;
        MKT_NODISCARD auto GetPresence() const -> f32 override;

    private:
        const PoseNode &mSettings;
        AnimationNodeHandle mInput{};
        SmoothValue mWeight{};
    };

    RigNode::RigNode( const PoseNode &settings, AnimationNodeHandle input )
        : mSettings{ settings },
          mInput{ eastl::move( input ) } {
    }

    auto RigNode::Restart() -> void {
        if ( mInput ) {
            mInput->Restart();
        }
    }

    auto RigNode::Continue( const IAnimationNode &previous ) -> void {
        mWeight = static_cast<const RigNode &>( previous ).mWeight;
    }

    auto RigNode::Update( AnimationGraphInstance &graph, const AnimationStep &step ) -> void {
        graph.CountNode( mSettings.mID, step.mWeight );
        mWeight.Update( GetWeight( graph, mSettings ), mSettings.mSmoothing, step.mSeconds );

        if ( mInput ) {
            mInput->Update( graph, step );
        }
    }

    auto RigNode::Evaluate( const PoseContext &context, const PoseView output ) -> void {
        EvaluateInput( mInput, context, output );

        if ( context.mRig ) {
            context.mRig->Solve( output, mWeight.Get(), context.mSeconds, context.mWeights );
        }
    }

    auto RigNode::GetProgress() const -> f32 {
        return mInput ? mInput->GetProgress() : 0.0f;
    }

    auto RigNode::GetDuration() const -> f32 {
        return mInput ? mInput->GetDuration() : 0.0f;
    }

    auto RigNode::GetPresence() const -> f32 {
        return mInput ? mInput->GetPresence() : 1.0f;
    }

    // ---------------------------------------------------------------- Making them

    static auto CreateNode( AnimationGraphInstance &instance, const PoseGraph &graph, const PoseNode &settings ) -> AnimationNodeHandle {
        const auto input{ [&]( const usize index ) {
            return CreateAnimationNode( instance, graph, settings.mInputs[index] );
        } };

        switch ( settings.mType ) {
            case PoseNodeType::eClip:
                return eastl::make_unique<ClipNode>( instance, settings );
            case PoseNodeType::eBlendSpace:
                return eastl::make_unique<BlendSpaceNode>( instance, settings );
            case PoseNodeType::eBlend:
            case PoseNodeType::eAdditive:
            case PoseNodeType::eLayer:
                return eastl::make_unique<MixNode>( instance, settings, input( 0 ), input( 1 ) );
            case PoseNodeType::eRig:
                return eastl::make_unique<RigNode>( settings, input( 0 ) );
            case PoseNodeType::eStateMachine:
                if ( const auto *machine{ instance.GetGraph()->FindMachine( settings.mMachine ) } ) {
                    return eastl::make_unique<StateMachineNode>( instance, settings, *machine );
                }

                return nullptr;
            default:
                // The rest pose is what an input without a node shows.
                return nullptr;
        }
    }

    auto CreateAnimationNode( AnimationGraphInstance &instance, const PoseGraph &graph, const GraphID node ) -> AnimationNodeHandle {
        const auto *settings{ graph.FindNode( node ) };

        if ( !settings ) {
            return nullptr;
        }

        auto handle{ CreateNode( instance, graph, *settings ) };

        if ( handle ) {
            instance.KeepNode( node, *handle );
        }

        return handle;
    }
}// namespace mikoto::animation
