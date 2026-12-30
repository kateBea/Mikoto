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

#include <string>

#include <glm/glm.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>
#include <Animation/Utility.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::animation;

    // The clip or the graph it plays, and what the user chose for it.
    static auto SerializeComponent( const AnimatorComponent &component, yaml::Emitter &emitter, const animation::AnimationWorld &animations ) -> void {
        MKT_BEGIN_PROFILER();
        yaml::Node node{};
        node["ID"] = component.GetAnimatorID();

        if ( const auto *animator{ animations.Find( component.GetAnimatorID() ) } ) {
            node["ModelPath"] = animator->GetModel()->GetPath().GetC_Str();

            if ( const auto *clip{ animator->GetCurrentAnimation() } ) {
                node["Clip"] = clip->GetName().c_str();
            }

            if ( !animator->GetAnimationReference().GetPath().IsEmpty() ) {
                node["AnimationPath"] = animator->GetAnimationReference().GetPath().GetC_Str();
            }

            if ( !animator->GetGraphPath().IsEmpty() ) {
                node["GraphPath"] = animator->GetGraphPath().GetC_Str();
            }

            if ( !animator->GetRigPath().IsEmpty() ) {
                node["RigPath"] = animator->GetRigPath().GetC_Str();
            }

            node["Playing"] = animator->IsPlaying();
            node["Blend"] = animator->GetTransitionDuration();
        }

        node["RootMotion"] = component.HasRootMotion();

        for ( const auto &goal: component.GetGoals() ) {
            if ( goal.mActor != 0 ) {
                yaml::Node entry{};
                entry["Goal"] = goal.mName.c_str();
                entry["ActorID"] = goal.mActor;
                entry["Weight"] = goal.mWeight;
                node["Goals"].push_back( entry );
            }
        }

        emitter << node;
    }

    static auto SerializeComponent( const SkinnedMeshRenderer &component, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        yaml::Node node;
        node["AnimatorID"] = component.GetAnimatorID();
        emitter << node;
    }

    auto AnimatorArchive::Read( const yaml::Node &node ) -> bool {
        if ( !node["ModelPath"] ) {
            return false;
        }

        Entry entry{ .mNode = node };
        entry.mModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{ node["ModelPath"].as<std::string>().c_str() } ).Get();

        if ( entry.mModel.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Animator model could not be loaded." );
        }

        const auto savedID{ node["ID"].as<core::u64>() };

        if ( savedID == 0 || !mEntries.try_emplace( savedID, eastl::move( entry ) ).second ) {
            MKT_THROW_RUNTIME_ERROR( "Scene contains an invalid or duplicate animator ID." );
        }

        return true;
    }

    // Animator ids are local to a world: the saved one only connects the document's own actors.
    auto AnimatorArchive::Acquire( World &world, core::u64 savedID ) -> core::u64 {
        const auto found{ mEntries.find( savedID ) };

        if ( found == mEntries.end() ) {
            MKT_THROW_RUNTIME_ERROR( "Skin references a missing animator." );
        }

        auto &entry{ found->second };

        if ( entry.mID ) {
            return entry.mID;
        }

        entry.mID = world.GetAnimation().Create( entry.mModel );
        auto *animator{ world.GetAnimation().Find( entry.mID ) };

        if ( !animator ) {
            MKT_THROW_RUNTIME_ERROR( "Unable to register the scene animator" );
        }

        const auto &node{ entry.mNode };

        animator->SetTransitionDuration( node["Blend"].as<core::f32>( animator->GetTransitionDuration() ) );

        if ( node["AnimationPath"] ) {
            const filesystem::Path path{ node["AnimationPath"].as<std::string>().c_str() };
            auto clip{ asset::AssetRegistryService::Get()->LoadNow<asset::Animation>( path ).Get() };
            animator->SetAnimation( clip, asset::AssetRef<asset::Animation>{ path } );

            if ( clip && animator->GetCurrentAnimation() == clip->GetResource() ) {
                animator->StopCurrentAnimation();
            }
            else {
                // The rest of the scene is fine without it.
                MKT_CORE_LOGGER_WARN( "'{}' doesn't fit the skeleton of '{}' and is not played. Import the animation again.", path.GetC_Str(), entry.mModel->GetPath().GetC_Str() );
                animator->KeepAnimationReference( asset::AssetRef<asset::Animation>{ path } );
            }
        }
        else if ( node["Clip"] ) {
            animator->SetCurrentAnimation( node["Clip"].as<std::string>().c_str() );
        }

        // The rig first: the graph makes its nodes for it.
        if ( node["RigPath"] ) {
            animator->SetRig( filesystem::Path{ node["RigPath"].as<std::string>().c_str() } );
        }

        if ( node["GraphPath"] ) {
            animator->SetGraph( filesystem::Path{ node["GraphPath"].as<std::string>().c_str() } );
        }

        if ( node["Playing"].as<bool>( false ) ) {
            animator->PlayCurrentAnimation();
        }

        return entry.mID;
    }

    auto AnimatorArchive::Discard( World &world ) -> void {
        for ( const auto &[savedID, entry]: mEntries ) {
            if ( entry.mID ) {
                world.GetAnimation().Destroy( entry.mID );
            }
        }

        mEntries.clear();
    }

    static auto ReadAnimator( const ComponentReader &reader ) -> ComponentInstaller {
        if ( !reader.mAnimators.Read( reader.mNode ) ) {
            return {};
        }

        AnimatorComponent settings{};
        settings.SetRootMotion( reader.mNode["RootMotion"].as<bool>( true ) );

        for ( const auto &goal: reader.mNode["Goals"] ) {
            settings.SetGoal( {
                .mName = goal["Goal"].as<std::string>( "" ).c_str(),
                .mActor = goal["ActorID"].as<core::u64>( 0 ),
                .mWeight = goal["Weight"].as<core::f32>( 1.0f ),
            } );
        }

        return [savedID = reader.mNode["ID"].as<core::u64>(), settings = eastl::move( settings )]( ComponentTarget &target ) {
            auto component{ settings };
            component.SetAnimatorID( target.mAnimators.Acquire( target.mWorld, savedID ) );
            target.mActor.AddComponent<AnimatorComponent>( eastl::move( component ) );
        };
    }

    static auto ReadSkin( const ComponentReader &reader ) -> ComponentInstaller {
        const auto savedID{ reader.mNode["AnimatorID"].as<core::u64>() };

        if ( savedID == 0 ) {
            return {};
        }

        return [savedID]( ComponentTarget &target ) {
            target.mActor.AddComponent<SkinnedMeshRenderer>( target.mAnimators.Acquire( target.mWorld, savedID ) );
        };
    }

    // The copy of an animator, made the first time the hierarchy being duplicated uses it and owned
    // by that actor.
    static auto CopyAnimator( ComponentCopy &copy, const Animator &original, core::u64 sourceID ) -> core::u64 {
        if ( const auto mapped{ copy.mAnimatorIDs.find( sourceID ) }; mapped != copy.mAnimatorIDs.end() ) {
            return mapped->second;
        }

        auto &animations{ copy.mWorld.GetAnimation() };
        const auto id{ animations.Create( original.GetModel() ) };

        // The settings beside the animator come along when this is its own actor.
        AnimatorComponent component{};

        if ( copy.mSource.HasComponent<AnimatorComponent>() ) {
            component = copy.mSource.GetComponent<AnimatorComponent>();
        }

        component.SetAnimatorID( id );

        try {
            copy.mResult.AddComponent<AnimatorComponent>( eastl::move( component ) );
        } catch ( ... ) {
            animations.Destroy( id );
            throw;
        }

        auto *animator{ animations.Find( id ) };

        if ( !animator ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot duplicate animator" );
        }

        animator->SetTransitionDuration( original.GetTransitionDuration() );

        for ( const auto &[name, clip]: original.GetAnimationList() ) {
            if ( clip.get() == original.GetCurrentAnimation() ) {
                animator->SetCurrentAnimation( name );
                break;
            }
        }

        if ( auto external{ original.GetAnimationAsset() } ) {
            animator->SetAnimation( external, original.GetAnimationReference() );
            animator->StopCurrentAnimation();
        }

        animator->SetRig( original.GetRigPath() );
        animator->SetGraph( original.GetGraphPath() );

        if ( original.IsPlaying() ) {
            animator->PlayCurrentAnimation();
        }

        animator->EvaluatePose();
        copy.mAnimatorIDs.emplace( sourceID, id );
        return id;
    }

    // Animators and the skins that follow them, copied together: a skin duplicated without its
    // animator's actor owns a copy of the animator.
    static auto CopyAnimatorComponents( ComponentCopy &copy ) -> void {
        const bool skinned{ copy.mSource.HasComponent<SkinnedMeshRenderer>() };
        core::u64 sourceID{};

        if ( copy.mSource.HasComponent<AnimatorComponent>() ) {
            sourceID = copy.mSource.GetComponent<AnimatorComponent>().GetAnimatorID();
        }
        else if ( skinned ) {
            sourceID = copy.mSource.GetComponent<SkinnedMeshRenderer>().GetAnimatorID();
        }

        const auto *original{ sourceID ? copy.mWorld.GetAnimation().Find( sourceID ) : nullptr };

        if ( !original ) {
            return;
        }

        const auto id{ CopyAnimator( copy, *original, sourceID ) };

        if ( skinned ) {
            copy.mResult.AddComponent<SkinnedMeshRenderer>( id );
        }
    }

    static auto SerializeComponent( const SequencePlayerComponent &component, yaml::Emitter &emitter ) -> void {
        yaml::Node node{};
        node["SequencePath"] = component.mSequence.GetC_Str();
        node["PlayOnStart"] = component.mPlayOnStart;
        node["Loops"] = component.mLoops;
        node["Speed"] = component.mSpeed;
        node["DisablesInput"] = component.mDisablesInput;

        for ( const auto &binding: component.mBindings ) {
            yaml::Node entry{};
            entry["Name"] = binding.mName.c_str();
            entry["Actor"] = binding.mActor;
            node["Bindings"].push_back( entry );
        }

        emitter << node;
    }

    static auto ReadSequencePlayer( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        SequencePlayerComponent player{
            .mPlayOnStart = node["PlayOnStart"].as<bool>( true ),
            .mLoops = node["Loops"].as<bool>( false ),
            .mSpeed = glm::max( node["Speed"].as<core::f32>( 1.0f ), 0.0f ),
            .mDisablesInput = node["DisablesInput"].as<bool>( false ),
        };

        if ( const auto &path{ node["SequencePath"] }; path && path.IsScalar() && !path.Scalar().empty() ) {
            player.mSequence = filesystem::Path{ path.Scalar() };
        }

        for ( const auto &entry: node["Bindings"] ) {
            player.mBindings.push_back( {
                .mName = eastl::string{ entry["Name"].as<std::string>( "" ).c_str() },
                .mActor = entry["Actor"].as<core::u64>( 0 ),
            } );
        }

        return InstallComponent( eastl::move( player ) );
    }

    static auto ReconnectSequencePlayer( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<SequencePlayerComponent>() ) {
            for ( auto &binding: references.mActor.GetComponent<SequencePlayerComponent>().mBindings ) {
                binding.mActor = references.mFind( binding.mActor );
            }
        }
    }

    auto AddAnimationSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "AnimatorComponent",
            .mHas = &HasComponentToWrite<AnimatorComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<AnimatorComponent>(), writer.mOutput, writer.mWorld.GetAnimation() );
            },
            .mRead = &ReadAnimator,
            .mCopy = &CopyAnimatorComponents,
        } );

        serializers.Add( {
            .mKey = "SequencePlayerComponent",
            .mHas = &HasComponentToWrite<SequencePlayerComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SequencePlayerComponent>(), writer.mOutput );
            },
            .mRead = &ReadSequencePlayer,
            .mCopy = &CopyComponent<SequencePlayerComponent>,
            .mReconnect = &ReconnectSequencePlayer,
        } );

        serializers.Add( {
            .mKey = "SkinnedMeshRenderer",
            .mHas = &HasComponentToWrite<SkinnedMeshRenderer>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SkinnedMeshRenderer>(), writer.mOutput );
            },
            .mRead = &ReadSkin,
        } );
    }
}// namespace mikoto::scene
