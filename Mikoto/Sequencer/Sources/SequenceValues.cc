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
#include <glm/gtc/quaternion.hpp>

#include <Animation/AnimationWorld.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scene/Systems/MorphSystem.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Sequencer/SequenceValues.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::sequencer {

    using namespace mikoto::core;

    static auto GetId( const scene::Actor &actor ) -> u64 {
        return static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() );
    }

    static auto GetLocal( const scene::Actor &actor ) -> SequenceTransform {
        const auto &transform{ actor.GetComponent<scene::TransformComponent>() };

        return {
            .mPosition = transform.GetTranslation(),
            .mRotation = transform.GetRotationQuat(),
            .mScale = transform.GetScale(),
        };
    }

    template<typename Entries>
    static auto FindEntry( Entries &entries, const u64 actor ) {
        return eastl::find_if( entries.begin(), entries.end(), [actor]( const auto &entry ) { return entry.mActor == actor; } );
    }

    static auto FindAnimator( scene::World &world, const u64 actor ) -> animation::Animator * {
        const auto *found{ world.FindByID( actor ) };
        const auto *component{ found && found->HasComponent<scene::AnimatorComponent>() ? &found->GetComponent<scene::AnimatorComponent>() : nullptr };

        return component ? world.GetAnimation().Find( component->GetAnimatorID() ) : nullptr;
    }

    // Without physics in the world there is no body to tell, and nothing to do.
    static auto SetKinematic( scene::World &world, scene::Actor &actor, const bool kinematic ) -> void {
        const scripting::ScriptContext::Scope scope{ world };

        try {
            scripting::api::Rigidbody::SetIsKinematic( actor, kinematic );
        } catch ( const scripting::ScriptError & ) {
        }
    }

    SequenceValues::SequenceValues( scene::World &world )
        : mWorld{ world } {
    }

    // ---------------------------------------------------------------- A frame

    auto SequenceValues::Begin() -> void {
        // Every value starts from what was there before the sequence.
        const auto start{ []( auto &entries ) {
            for ( auto &entry: entries ) {
                entry.mValue = entry.mRest;
                entry.mTouched = false;
                entry.mKeeps = false;
            }
        } };
        start( mTransforms );
        start( mProperties );
        start( mActives );
        start( mGoals );
        start( mMorphs );

        for ( auto &clips: mClips ) {
            clips.mLayers.clear();
        }

        GiveTimeBack();
    }

    auto SequenceValues::Finish() -> void {
        const auto isLeft{ []( const auto &entry ) { return !entry.mTouched; } };

        for ( const auto &entry: mTransforms ) {
            if ( isLeft( entry ) ) {
                GiveBack( entry );
            }
        }

        const auto giveBack{ [&]( auto &entries ) {
            for ( const auto &entry: entries ) {
                if ( isLeft( entry ) ) {
                    Write( entry, entry.mRest );
                }
            }

            eastl::erase_if( entries, isLeft );
        } };
        eastl::erase_if( mTransforms, isLeft );

        // The shared material comes back once nothing writes to the actor's own any more.
        for ( const auto &entry: mProperties ) {
            const auto isUsed{ [&entry]( const PropertyEntry &other ) { return other.mTouched && other.mMaterial && other.mActor == entry.mActor; } };

            if ( isLeft( entry ) && entry.mMaterial && !eastl::any_of( mProperties.begin(), mProperties.end(), isUsed ) ) {
                Write( entry, entry.mRest );
                GiveMaterialBack( entry );
            }
            else if ( isLeft( entry ) ) {
                Write( entry, entry.mRest );
            }
        }

        eastl::erase_if( mProperties, isLeft );
        giveBack( mActives );
        giveBack( mGoals );

        for ( const auto &entry: mMorphs ) {
            if ( isLeft( entry ) ) {
                GiveBack( entry );
            }
        }

        eastl::erase_if( mMorphs, isLeft );

        for ( const auto &clips: mClips ) {
            if ( clips.mLayers.empty() ) {
                WriteClips( clips, false );
            }
        }

        eastl::erase_if( mClips, []( const ClipEntry &clips ) { return clips.mLayers.empty(); } );

        WriteAll();
    }

    auto SequenceValues::WriteAll() -> void {
        for ( const auto &entry: mTransforms ) {
            Write( entry, entry.mValue );
        }

        for ( const auto &entry: mProperties ) {
            Write( entry, entry.mValue );
        }

        for ( const auto &entry: mActives ) {
            Write( entry, entry.mValue );
        }

        for ( const auto &entry: mGoals ) {
            Write( entry, entry.mValue );
        }

        for ( const auto &entry: mMorphs ) {
            Write( entry, entry.mValue );
        }

        for ( const auto &entry: mClips ) {
            WriteClips( entry, true );
        }

        if ( mDilates ) {
            mWorld.SetTimeDilation( mTimeDilation );
        }
    }

    auto SequenceValues::Suspend() -> void {
        // Someone may have moved things by hand since they were written.
        for ( auto &entry: mTransforms ) {
            if ( const auto *actor{ mWorld.FindByID( entry.mActor ) } ) {
                entry.mValue = GetLocal( *actor );
            }
        }

        for ( auto &entry: mProperties ) {
            const scripting::ScriptContext::Scope scope{ mWorld };

            if ( auto *actor{ mWorld.FindByID( entry.mActor ) } ) {
                ( void )scripting::api::TryRead( *entry.mProperty, *actor, entry.mValue );
            }
        }

        GiveAllBack();
    }

    auto SequenceValues::GiveAllBack() -> void {
        for ( const auto &entry: mTransforms ) {
            GiveBack( entry );
        }

        for ( const auto &entry: mProperties ) {
            Write( entry, entry.mRest );
        }

        // After the last write, for a write makes a copy.
        for ( const auto &entry: mProperties ) {
            GiveMaterialBack( entry );
        }

        for ( const auto &entry: mActives ) {
            Write( entry, entry.mRest );
        }

        for ( const auto &entry: mGoals ) {
            Write( entry, entry.mRest );
        }

        for ( const auto &entry: mMorphs ) {
            GiveBack( entry );
        }

        for ( const auto &entry: mClips ) {
            WriteClips( entry, false );
        }
    }

    auto SequenceValues::Resume() -> void {
        // The scene may have changed meanwhile: what is there now is what comes back later.
        eastl::erase_if( mTransforms, [this]( TransformEntry &entry ) {
            const auto *actor{ mWorld.FindByID( entry.mActor ) };

            if ( actor ) {
                const auto now{ Capture( *actor ) };
                entry.mRest = now.mRest;
                entry.mStoppedBody = now.mStoppedBody;
            }

            return !actor;
        } );
        eastl::erase_if( mProperties, [this]( PropertyEntry &entry ) {
            const scripting::ScriptContext::Scope scope{ mWorld };
            auto *actor{ mWorld.FindByID( entry.mActor ) };

            if ( actor && entry.mMaterial ) {
                entry.mMaterial = actor->GetComponent<scene::MaterialComponent>().GetMaterial();
            }

            return !actor || !scripting::api::TryRead( *entry.mProperty, *actor, entry.mRest );
        } );
        WriteAll();
    }

    auto SequenceValues::Restore( const bool leaveKept ) -> void {
        const auto stays{ [leaveKept]( const auto &entry ) { return leaveKept && entry.mKeeps; } };
        eastl::erase_if( mTransforms, stays );
        eastl::erase_if( mProperties, stays );
        eastl::erase_if( mActives, stays );
        eastl::erase_if( mMorphs, stays );
        GiveAllBack();
        mTransforms.clear();
        mProperties.clear();
        mActives.clear();
        mGoals.clear();
        mMorphs.clear();
        mClips.clear();

        GiveTimeBack();
    }

    auto SequenceValues::GiveTimeBack() -> void {
        if ( eastl::exchange( mDilates, false ) ) {
            mWorld.SetTimeDilation( 1.0f );
        }

        mTimeDilation = 1.0f;
    }

    // ---------------------------------------------------------------- Taking values

    // Physics lets go of a body the sequence moves: it follows as a kinematic one, and pushes others.
    auto SequenceValues::Capture( const scene::Actor &actor ) -> TransformEntry {
        TransformEntry entry{};
        entry.mActor = GetId( actor );
        entry.mRest = GetLocal( actor );
        entry.mValue = entry.mRest;

        using BodyType = scene::RigidBodyComponent::BodyType;

        if ( mWorld.IsPlaying() && actor.HasComponent<scene::RigidBodyComponent>() && actor.GetComponent<scene::RigidBodyComponent>().IsBodyType( BodyType::eDynamic ) ) {
            SetKinematic( mWorld, *mWorld.FindByID( entry.mActor ), true );
            entry.mStoppedBody = true;
        }

        return entry;
    }

    auto SequenceValues::TakeTransform( const scene::Actor &actor, const bool keeps ) -> SequenceTransform * {
        auto entry{ FindEntry( mTransforms, GetId( actor ) ) };

        if ( entry == mTransforms.end() ) {
            mTransforms.push_back( Capture( actor ) );
            entry = mTransforms.end() - 1;
        }

        entry->mTouched = true;
        entry->mKeeps = keeps;
        return &entry->mValue;
    }

    auto SequenceValues::TakeProperty( scene::Actor &actor, const scripting::api::AnimatableProperty &property, const bool keeps ) -> float4 * {
        const auto id{ GetId( actor ) };
        auto entry{ eastl::find_if( mProperties.begin(), mProperties.end(), [&]( const PropertyEntry &candidate ) {
            return candidate.mActor == id && candidate.mProperty == &property;
        } ) };

        if ( entry == mProperties.end() ) {
            const scripting::ScriptContext::Scope scope{ mWorld };
            PropertyEntry made{};
            made.mActor = id;
            made.mProperty = &property;
            made.mMaterial = FindMaterial( actor, property );

            if ( !scripting::api::TryRead( property, actor, made.mRest ) ) {
                return nullptr;
            }

            made.mValue = made.mRest;
            mProperties.push_back( eastl::move( made ) );
            entry = mProperties.end() - 1;
        }

        entry->mTouched = true;
        entry->mKeeps = keeps;
        return &entry->mValue;
    }

    auto SequenceValues::TakeActive( const scene::Actor &actor, const bool keeps ) -> bool * {
        auto entry{ FindEntry( mActives, GetId( actor ) ) };

        if ( entry == mActives.end() ) {
            const auto active{ actor.GetComponent<scene::TagComponent>().IsActiveSelf() };
            mActives.push_back( Entry<bool>{
                .mActor = GetId( actor ),
                .mRest = active,
                .mValue = active,
            } );
            entry = mActives.end() - 1;
        }

        entry->mTouched = true;
        entry->mKeeps = keeps;
        return &entry->mValue;
    }

    auto SequenceValues::TakeTimeDilation() -> f32 * {
        mDilates = true;
        return &mTimeDilation;
    }

    auto SequenceValues::AddClip( const scene::Actor &animated, animation::ClipLayer layer ) -> void {
        auto entry{ FindEntry( mClips, GetId( animated ) ) };

        if ( entry == mClips.end() ) {
            mClips.push_back( { .mActor = GetId( animated ) } );
            entry = mClips.end() - 1;
        }

        entry->mLayers.push_back( eastl::move( layer ) );
    }

    auto SequenceValues::SetGoal( const scene::Actor &animated, const scene::AnimatorGoal &goal ) -> void {
        const auto id{ GetId( animated ) };
        auto entry{ eastl::find_if( mGoals.begin(), mGoals.end(), [&]( const GoalEntry &candidate ) {
            return candidate.mActor == id && candidate.mName == goal.mName;
        } ) };

        if ( entry == mGoals.end() ) {
            const auto &goals{ animated.GetComponent<scene::AnimatorComponent>().GetGoals() };
            const auto before{ eastl::find_if( goals.begin(), goals.end(), [&goal]( const scene::AnimatorGoal &candidate ) {
                return candidate.mName == goal.mName;
            } ) };
            GoalEntry made{};
            made.mActor = id;
            made.mName = goal.mName;

            if ( before != goals.end() ) {
                made.mRest = *before;
            }

            mGoals.push_back( eastl::move( made ) );
            entry = mGoals.end() - 1;
        }

        entry->mTouched = true;
        entry->mValue = goal;
    }

    auto SequenceValues::TakeMorph( const scene::Actor &morphed, const eastl::string_view target, const bool keeps ) -> f32 * {
        const auto id{ GetId( morphed ) };
        auto entry{ eastl::find_if( mMorphs.begin(), mMorphs.end(), [&]( const MorphEntry &candidate ) {
            return candidate.mActor == id && eastl::string_view{ candidate.mName } == target;
        } ) };

        if ( entry == mMorphs.end() ) {
            const auto *before{ morphed.GetComponent<scene::MorphTargetsComponent>().FindWeight( target ) };
            MorphEntry made{};
            made.mActor = id;
            made.mName = eastl::string{ target };
            made.mWasFree = before == nullptr;
            made.mRest = before != nullptr ? *before : scene::MorphSystem::GetModelWeight( mWorld, morphed, target );
            made.mValue = made.mRest;
            mMorphs.push_back( eastl::move( made ) );
            entry = mMorphs.end() - 1;
        }

        entry->mTouched = true;
        entry->mKeeps = keeps;
        return &entry->mValue;
    }

    auto SequenceValues::FindMorph( const u64 actor, const eastl::string_view target ) const -> const f32 * {
        const auto entry{ eastl::find_if( mMorphs.begin(), mMorphs.end(), [&]( const MorphEntry &candidate ) {
            return candidate.mActor == actor && eastl::string_view{ candidate.mName } == target;
        } ) };

        return entry != mMorphs.end() ? &entry->mValue : nullptr;
    }

    auto SequenceValues::FindTransform( const u64 actor ) const -> const SequenceTransform * {
        const auto entry{ FindEntry( mTransforms, actor ) };
        return entry != mTransforms.end() ? &entry->mValue : nullptr;
    }

    auto SequenceValues::FindProperty( const u64 actor, const scripting::api::AnimatableProperty &property ) const -> const float4 * {
        const auto entry{ eastl::find_if( mProperties.begin(), mProperties.end(), [&]( const PropertyEntry &candidate ) {
            return candidate.mActor == actor && candidate.mProperty == &property;
        } ) };

        return entry != mProperties.end() ? &entry->mValue : nullptr;
    }

    // ---------------------------------------------------------------- Writing them

    auto SequenceValues::Write( const TransformEntry &entry, const SequenceTransform &value ) const -> void {
        if ( auto *actor{ mWorld.FindByID( entry.mActor ) } ) {
            auto &transform{ actor->GetComponent<scene::TransformComponent>() };
            transform.SetTranslation( value.mPosition );
            transform.SetRotation( value.mRotation );
            transform.SetScale( value.mScale );
        }
    }

    auto SequenceValues::Write( const MorphEntry &entry, const f32 value ) const -> void {
        if ( auto *actor{ mWorld.FindByID( entry.mActor ) }; actor && actor->HasComponent<scene::MorphTargetsComponent>() ) {
            actor->GetComponent<scene::MorphTargetsComponent>().SetWeight( entry.mName, value );
        }
    }

    auto SequenceValues::GiveBack( const MorphEntry &entry ) const -> void {
        if ( !entry.mWasFree ) {
            Write( entry, entry.mRest );
        }
        else if ( auto *actor{ mWorld.FindByID( entry.mActor ) }; actor && actor->HasComponent<scene::MorphTargetsComponent>() ) {
            actor->GetComponent<scene::MorphTargetsComponent>().ResetWeight( entry.mName );
        }
    }

    auto SequenceValues::GiveBack( const TransformEntry &entry ) const -> void {
        Write( entry, entry.mRest );

        if ( auto *actor{ entry.mStoppedBody ? mWorld.FindByID( entry.mActor ) : nullptr }; actor && actor->HasComponent<scene::RigidBodyComponent>() ) {
            SetKinematic( mWorld, *actor, false );
        }
    }

    auto SequenceValues::Write( const PropertyEntry &entry, const float4 &value ) const -> void {
        if ( auto *actor{ mWorld.FindByID( entry.mActor ) } ) {
            const scripting::ScriptContext::Scope scope{ mWorld };
            ( void )scripting::api::TryWrite( *entry.mProperty, *actor, value );
        }
    }

    auto SequenceValues::FindMaterial( const scene::Actor &actor, const scripting::api::AnimatableProperty &property ) const -> material::MaterialHandle {
        if ( eastl::string_view{ property.mComponent } != "Renderer" || !actor.HasComponent<scene::MaterialComponent>() ) {
            return {};
        }

        // Another property may have made the copy already.
        const auto id{ GetId( actor ) };
        const auto before{ eastl::find_if( mProperties.begin(), mProperties.end(), [id]( const PropertyEntry &entry ) { return entry.mActor == id && entry.mMaterial; } ) };
        return before != mProperties.end() ? before->mMaterial : actor.GetComponent<scene::MaterialComponent>().GetMaterial();
    }

    auto SequenceValues::GiveMaterialBack( const PropertyEntry &entry ) const -> void {
        auto *actor{ entry.mMaterial ? mWorld.FindByID( entry.mActor ) : nullptr };

        if ( actor && actor->HasComponent<scene::MaterialComponent>() && !( actor->GetComponent<scene::MaterialComponent>().GetMaterialReference() == entry.mMaterial ) ) {
            actor->GetComponent<scene::MaterialComponent>().SetMaterial( entry.mMaterial );
        }
    }

    auto SequenceValues::Write( const Entry<bool> &entry, const bool value ) const -> void {
        if ( auto *actor{ mWorld.FindByID( entry.mActor ) }; actor && actor->GetComponent<scene::TagComponent>().IsActiveSelf() != value ) {
            actor->GetComponent<scene::TagComponent>().SetActive( value );
        }
    }

    auto SequenceValues::Write( const GoalEntry &entry, const eastl::optional<scene::AnimatorGoal> &value ) const -> void {
        auto *actor{ mWorld.FindByID( entry.mActor ) };

        if ( !actor || !actor->HasComponent<scene::AnimatorComponent>() ) {
            return;
        }

        if ( value ) {
            actor->GetComponent<scene::AnimatorComponent>().SetGoal( *value );
        }
        else {
            actor->GetComponent<scene::AnimatorComponent>().RemoveGoal( entry.mName );
        }
    }

    auto SequenceValues::WriteClips( const ClipEntry &entry, const bool give ) const -> void {
        if ( auto *animator{ FindAnimator( mWorld, entry.mActor ) } ) {
            animator->SetClipLayers( give ? eastl::span<const animation::ClipLayer>{ entry.mLayers } : eastl::span<const animation::ClipLayer>{} );
        }
    }

}// namespace mikoto::sequencer
