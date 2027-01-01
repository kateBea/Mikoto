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
#include <glm/gtc/constants.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Animation/ClipPlayer.hh>
#include <Core/String.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr float3 kUp{ 0.0f, 1.0f, 0.0f };
    static constexpr f32 kRootSamplesPerSecond{ 30.0f };

    static auto SampleClip( const SkinnedAnimation &clip, const f32 place, ozz::animation::SamplingJob::Context &context, const PoseView output ) -> bool {
        const auto *animation{ clip.GetOzzAnimation() };

        if ( !animation || animation->num_tracks() > context.max_tracks() ) {
            return false;
        }

        ozz::animation::SamplingJob job{};
        job.animation = animation;
        job.context = &context;
        job.ratio = place;
        job.output = ozz::span<ozz::math::SoaTransform>{ output.data(), output.size() };
        return job.Run();
    }

    // The turn about the vertical in @p rotation.
    static auto GetTurn( const quat &rotation ) -> f32 {
        return 2.0f * glm::atan( rotation.y, rotation.w );
    }

    static auto Turn( const f32 angle ) -> quat {
        return glm::angleAxis( angle, kUp );
    }

    // The same angle within half a turn of nothing.
    static auto Wrap( const f32 angle ) -> f32 {
        return angle - glm::two_pi<f32>() * glm::round( angle / glm::two_pi<f32>() );
    }

    // ---------------------------------------------------------------- RootPath

    RootPath::RootPath( const SkinnedAnimation &clip, const Skeleton &skeleton, const i32 joint, const bool turns )
        : mJoint{ joint },
          mDuration{ clip.GetDuration() } {
        const auto &runtime{ *skeleton.GetOzzSkeleton() };

        for ( auto above{ runtime.joint_parents()[joint] }; above >= 0; above = runtime.joint_parents()[above] ) {
            mAbove.push_back( above );
        }

        eastl::reverse( mAbove.begin(), mAbove.end() );

        ozz::animation::SamplingJob::Context context{ runtime.num_joints() };
        Pose pose( static_cast<usize>( runtime.num_soa_joints() ) );
        const auto count{ glm::max( static_cast<i32>( glm::ceil( mDuration * kRootSamplesPerSecond ) ), 1 ) };
        quat first{ 1.0f, 0.0f, 0.0f, 0.0f };

        for ( i32 sample{}; sample <= count; ++sample ) {
            if ( !SampleClip( clip, static_cast<f32>( sample ) / static_cast<f32>( count ), context, { pose.data(), pose.size() } ) ) {
                break;
            }

            const ConstPoseView view{ pose.data(), pose.size() };
            const auto place{ GetParent( view ) * GetJoint( view, joint ) };
            first = sample == 0 ? place.mRotation : first;
            const auto turn{ turns ? GetTurn( place.mRotation * glm::inverse( first ) ) : 0.0f };
            const auto last{ mPlaces.empty() ? 0.0f : mPlaces.back().mTurn };
            mPlaces.push_back( { .mPosition = place.mPosition, .mTurn = last + Wrap( turn - last ) } );
        }

        if ( mPlaces.empty() ) {
            mPlaces.push_back( {} );
        }

        const auto start{ mPlaces.front().mPosition };

        for ( auto &place: mPlaces ) {
            place.mPosition = float3{ place.mPosition.x - start.x, 0.0f, place.mPosition.z - start.z };
        }
    }

    auto RootPath::GetParent( const ConstPoseView pose ) const -> JointTransform {
        JointTransform parent{};

        for ( const auto joint: mAbove ) {
            parent = parent * GetJoint( pose, joint );
        }

        return parent;
    }

    auto RootPath::Sample( const f32 time ) const -> Place {
        const auto last{ static_cast<f32>( mPlaces.size() - 1 ) };
        const auto place{ mDuration > 0.0f ? glm::clamp( time / mDuration, 0.0f, 1.0f ) * last : 0.0f };
        const auto index{ static_cast<usize>( glm::min( glm::floor( place ), glm::max( last - 1.0f, 0.0f ) ) ) };
        const auto &a{ mPlaces[index] };
        const auto &b{ mPlaces[eastl::min( index + 1, mPlaces.size() - 1 )] };
        const auto share{ place - static_cast<f32>( index ) };
        return { .mPosition = glm::mix( a.mPosition, b.mPosition, share ), .mTurn = glm::mix( a.mTurn, b.mTurn, share ) };
    }

    auto RootPath::Remove( const PoseView pose, const f32 time ) const -> void {
        const auto place{ Sample( time ) };
        const auto start{ Sample( 0.0f ) };
        const auto parent{ GetParent( pose ) };
        auto model{ parent * GetJoint( pose, mJoint ) };

        model.mPosition -= place.mPosition - start.mPosition;
        model.mRotation = Turn( start.mTurn - place.mTurn ) * model.mRotation;

        const auto back{ glm::inverse( parent.mRotation ) };
        auto local{ GetJoint( pose, mJoint ) };
        local.mPosition = back * ( model.mPosition - parent.mPosition ) / parent.mScale;
        local.mRotation = back * model.mRotation;
        SetJoint( pose, mJoint, local );
    }

    auto RootPath::GetStep( const f32 from, const f32 to ) const -> RootStep {
        const auto a{ Sample( from ) };
        const auto b{ Sample( to ) };
        return { .mMove = Turn( -a.mTurn ) * ( b.mPosition - a.mPosition ), .mTurn = b.mTurn - a.mTurn };
    }

    // ---------------------------------------------------------------- CharacterClips

    static auto LoadSettings( const asset::ModelHandle &model ) -> eastl::shared_ptr<const ClipSettingsFile> {
        return model.IsEmpty() ? nullptr : ClipSettingsFile::Load( model->GetPath() );
    }

    CharacterClips::CharacterClips( asset::ModelHandle model, asset::ModelHandle library, eastl::shared_ptr<const AnimationRig> rig )
        : mModel{ eastl::move( model ) },
          mLibrary{ eastl::move( library ) },
          mRig{ eastl::move( rig ) },
          mSettings{ LoadSettings( mModel ) },
          mLibrarySettings{ LoadSettings( mLibrary ) } {
        const auto *own{ mModel.IsEmpty() ? nullptr : mModel->GetSkeleton() };
        const auto *other{ mLibrary.IsEmpty() ? nullptr : mLibrary->GetSkeleton() };

        if ( own && other && own->GetSignature() != other->GetSignature() ) {
            mRetargeter = eastl::make_unique<Retargeter>( *other, *AnimationRig::GetDefault( mLibrary->GetPath(), *other ), *own, *mRig );
        }
    }

    auto CharacterClips::IsCurrent() const -> bool {
        return mSettings == LoadSettings( mModel ) && mLibrarySettings == LoadSettings( mLibrary );
    }

    auto CharacterClips::Finish( CharacterClip &clip ) -> void {
        const auto &track{ clip.mTracks.front() };

        if ( clip.mSettings.mRootMotion == RootMotion::eKeep || !track.mClip ) {
            return;
        }

        // The hips carry a body; a skeleton without them moves by its first joint.
        const auto &skeleton{ *track.mSkeleton };
        const auto rig{ track.mRetargeter ? AnimationRig::GetDefault( mLibrary->GetPath(), skeleton ) : mRig };
        const auto hips{ skeleton.ResolveJoint( rig->mHips ) };
        clip.mRootPath = eastl::make_unique<RootPath>( *track.mClip, skeleton, glm::max( hips, 0 ), clip.mSettings.mRootTurns );
        clip.mRootScale = track.mRetargeter ? track.mRetargeter->GetScale() : 1.0f;
    }

    auto CharacterClips::Find( const eastl::string_view name ) -> const CharacterClip * {
        const eastl::string key{ name };

        if ( const auto found{ mClips.find( key ) }; found != mClips.end() ) {
            return found->second.get();
        }

        auto clip{ eastl::make_unique<CharacterClip>() };
        clip->mName = key;

        const auto take{ [&]( const asset::Model &model, const eastl::shared_ptr<const ClipSettingsFile> &settings, const Retargeter *retargeter ) {
            const auto *source{ model.FindAnimation( name ) };

            if ( !source || !source->GetOzzAnimation() || source->GetDuration() <= 0.0f ) {
                return false;
            }

            clip->mDuration = source->GetDuration();

            for ( u32 armature{}; armature < mModel->GetRigs().size(); ++armature ) {
                auto &track{ clip->mTracks.push_back() };

                // Another character has no say over the smaller armatures, such as a cape's.
                if ( retargeter == nullptr || armature == 0 ) {
                    track.mClip = armature < model.GetRigs().size() ? model.FindAnimation( name, armature ) : nullptr;
                    track.mSkeleton = model.GetSkeleton( armature );
                    track.mRetargeter = retargeter;
                }
            }

            if ( const auto *found{ settings ? settings->Find( name ) : nullptr } ) {
                clip->mSettings = *found;
            }

            return true;
        } };

        const auto own{ !mModel.IsEmpty() && take( *mModel, mSettings, nullptr ) };
        const auto shared{ !own && !mLibrary.IsEmpty() && ( !mRetargeter || mRetargeter->IsUseful() ) && take( *mLibrary, mLibrarySettings, mRetargeter.get() ) };

        if ( !own && !shared ) {
            return nullptr;
        }

        Finish( *clip );
        return mClips.emplace( key, eastl::move( clip ) ).first->second.get();
    }

    auto CharacterClips::Add( const Ref<asset::Animation> &animation ) -> const CharacterClip * {
        if ( !animation || !animation->GetResource() || mModel.IsEmpty() ) {
            return nullptr;
        }

        const auto fitsOne{ [&] {
            for ( u32 armature{}; armature < mModel->GetRigs().size(); ++armature ) {
                if ( animation->IsCompatible( *mModel->GetSkeleton( armature ) ) ) {
                    return true;
                }
            }

            return false;
        } };

        // Baked for an older skeleton of this character, or for another one.
        if ( auto changed{ animation }; !fitsOne() && !changed->Refit( *mModel ) ) {
            return nullptr;
        }

        const auto *source{ animation->GetResource() };

        // The key can't be a clip's name: no name holds a line break. Two files may name theirs alike.
        const auto key{ string::Format( "{}\n{}", source->GetName(), static_cast<const void *>( animation.GetPtr() ) ) };

        if ( const auto found{ mClips.find( key ) }; found != mClips.end() ) {
            return found->second.get();
        }

        auto clip{ eastl::make_unique<CharacterClip>() };
        clip->mAsset = animation;
        clip->mName = source->GetName();
        clip->mDuration = source->GetDuration();

        for ( u32 armature{}; armature < mModel->GetRigs().size(); ++armature ) {
            const auto *skeleton{ mModel->GetSkeleton( armature ) };
            clip->mTracks.push_back( { .mClip = animation->IsCompatible( *skeleton ) ? source : nullptr, .mSkeleton = skeleton } );
        }

        return mClips.emplace( key, eastl::move( clip ) ).first->second.get();
    }

    // ---------------------------------------------------------------- ClipPlayer

    auto AnimationOutput::Clear() -> void {
        mRoot = {};
        mEvents.clear();
        mCurves.clear();
    }

    ClipPlayer::ClipPlayer( const CharacterClip *clip, const bool loop )
        : mClip{ clip },
          mLoop{ loop } {
        if ( !clip ) {
            return;
        }

        for ( const auto &track: clip->mTracks ) {
            mContexts.push_back( track.mClip ? ozz::make_unique<ozz::animation::SamplingJob::Context>( track.mSkeleton->GetJointCount() ) : nullptr );
        }
    }

    auto ClipPlayer::Gather( const f32 from, const f32 to, const AnimationStep &step, AnimationOutput &output ) const -> void {
        const auto start{ from * mClip->mDuration };
        const auto end{ to * mClip->mDuration };

        if ( step.mSpeaks ) {
            for ( const auto &event: mClip->mSettings.mEvents ) {
                // One at the very start is heard when the clip starts or comes round.
                if ( ( event.mTime > start || ( event.mTime == 0.0f && start == 0.0f ) ) && event.mTime <= end ) {
                    output.mEvents.push_back( { .mName = event.mName, .mClip = mClip->mName, .mValue = event.mValue } );
                }
            }
        }

        if ( mClip->mRootPath && mClip->mSettings.mRootMotion == RootMotion::eExtract ) {
            const auto way{ mClip->mRootPath->GetStep( start, end ) };
            output.mRoot.mMove += way.mMove * mClip->mRootScale * step.mWeight;
            output.mRoot.mTurn += way.mTurn * step.mWeight;
        }
    }

    auto ClipPlayer::Advance( f32 loops, const AnimationStep &step, AnimationOutput &output ) -> void {
        if ( !mClip ) {
            return;
        }

        const auto last{ mPlace };
        const auto next{ mPlace + glm::max( loops, 0.0f ) };

        if ( !mLoop ) {
            mPlace = glm::min( next, 1.0f );
            mLoops = 0;

            // At its end it stays silent.
            if ( mPlace > last ) {
                Gather( last, mPlace, step, output );
            }
        }
        else if ( next < 1.0f ) {
            mPlace = next;

            if ( mPlace > last ) {
                Gather( last, mPlace, step, output );
            }
        }
        else {
            const auto rounds{ glm::floor( next ) };
            mPlace = next - rounds;
            mLoops += static_cast<u32>( rounds );
            Gather( last, 1.0f, step, output );

            for ( f32 round{ 1.0f }; round < rounds; ++round ) {
                Gather( 0.0f, 1.0f, step, output );
            }

            Gather( 0.0f, mPlace, step, output );
        }

        AddCurves( step.mWeight, output );
    }

    template<typename Visitor>
    auto ClipPlayer::VisitCurves( const Visitor &visit ) const -> void {
        if ( !mClip ) {
            return;
        }

        const auto time{ GetTime() };
        const auto &own{ mClip->mSettings.mCurves };
        const auto *source{ mClip->mTracks.empty() ? nullptr : mClip->mTracks.front().mClip };

        for ( const auto &curve: source ? source->GetCurves() : eastl::span<const ClipCurve>{} ) {
            // One made in the editor takes the place of the file's.
            if ( eastl::none_of( own.begin(), own.end(), [&curve]( const ClipCurve &other ) { return other.mName == curve.mName; } ) ) {
                visit( curve.mName, curve.Sample( time ) );
            }
        }

        for ( const auto &curve: own ) {
            visit( curve.mName, curve.Sample( time ) );
        }
    }

    auto ClipPlayer::AddCurves( const f32 weight, AnimationOutput &output ) const -> void {
        VisitCurves( [&]( const eastl::string &name, const f32 value ) { output.mCurves[name] += value * weight; } );
    }

    auto ClipPlayer::BlendCurves( const f32 weight, AnimationOutput &output ) const -> void {
        VisitCurves( [&]( const eastl::string &name, const f32 value ) {
            auto &curve{ output.mCurves[name] };
            curve = glm::mix( curve, value, weight );
        } );
    }

    auto ClipPlayer::SetProgress( const f32 loops ) -> void {
        const auto whole{ mLoop ? glm::floor( loops ) : 0.0f };
        mLoops = static_cast<u32>( whole );
        mPlace = mLoop ? loops - whole : glm::clamp( loops, 0.0f, 1.0f );
    }

    auto ClipPlayer::Sample( const u32 armature, const PoseView output ) -> void {
        const auto *track{ mClip && armature < mClip->mTracks.size() ? &mClip->mTracks[armature] : nullptr };

        if ( !track || !track->mClip ) {
            return;
        }

        const auto *path{ armature == 0 ? mClip->mRootPath.get() : nullptr };

        if ( !track->mRetargeter ) {
            if ( SampleClip( *track->mClip, mPlace, *mContexts[armature], output ) && path ) {
                path->Remove( output, GetTime() );
            }

            return;
        }

        const PosePool::Lease source{ PosePool::GetForThread(), static_cast<usize>( track->mSkeleton->GetOzzSkeleton()->num_soa_joints() ) };

        if ( SampleClip( *track->mClip, mPlace, *mContexts[armature], source.Get() ) ) {
            if ( path ) {
                path->Remove( source.Get(), GetTime() );
            }

            track->mRetargeter->Apply( source.Get(), output );
        }
    }

    auto ClipPlayer::GetClip() const -> const CharacterClip * {
        return mClip;
    }

    auto ClipPlayer::GetDuration() const -> f32 {
        return mClip ? mClip->mDuration : 0.0f;
    }

    auto ClipPlayer::GetProgress() const -> f32 {
        return static_cast<f32>( mLoops ) + mPlace;
    }

    auto ClipPlayer::GetTime() const -> f32 {
        return mPlace * GetDuration();
    }
}// namespace mikoto::animation
