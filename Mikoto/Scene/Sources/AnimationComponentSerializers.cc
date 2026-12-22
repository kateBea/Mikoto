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

#include <nlohmann/json.hpp>

#include <Animation/AnimationController.hh>
#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>
#include <Animation/KeyframeClip.hh>
#include <Animation/Utility.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

namespace mikoto::scene {

    using namespace mikoto::animation;

    static auto Vector( const core::float3 &value ) -> nlohmann::json {
        MKT_BEGIN_PROFILER();
        return { value.x, value.y, value.z };
    }

    static auto Vector( const nlohmann::json &value ) -> core::float3 {
        MKT_BEGIN_PROFILER();

        if ( !value.is_array() || value.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( "Expected an IK vector." );
        }

        const core::float3 result{ value[0].get<core::f32>(), value[1].get<core::f32>(), value[2].get<core::f32>() };
        return result;
    }

    static auto Scalar( const nlohmann::json &value, core::f32 minimum, core::f32 maximum ) -> core::f32 {
        MKT_BEGIN_PROFILER();
        const core::f32 result{ value.get<core::f32>() };

        if ( result < minimum || result > maximum ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid animator setting." );
        }

        return result;
    }

    static auto DecodeRigSettings( const nlohmann::json &data, Animator &animator, core::u32 rig, eastl::string &error ) -> bool {
        MKT_BEGIN_PROFILER();

        try {
            if ( !data.at( "aim" ).is_array() || !data.at( "two_bone" ).is_array() ||
                 data.at( "aim" ).size() > 32 || data.at( "two_bone" ).size() > 32 ) {
                MKT_THROW_RUNTIME_ERROR( "Unsupported animator settings." );
            }

            const auto model{ animator.GetModel() };

            if ( model.IsEmpty() || !model->HasArmature() ) {
                MKT_THROW_RUNTIME_ERROR( "Animator has no skeleton." );
            }

            const core::i32 count{ model->GetSkeleton( rig )->GetOzzSkeleton()->num_joints() };
            const auto joint{ [count]( const nlohmann::json &value ) -> core::i32 {
                if ( !value.is_number_integer() || value.get<core::f64>() < -1 || value.get<core::f64>() >= count ) {
                    MKT_THROW_RUNTIME_ERROR( "IK joint is outside the skeleton." );
                }

                return value.get<core::i32>();
            } };
            eastl::vector<AimIKConstraint> aims{};
            eastl::vector<TwoBoneIKConstraint> chains{};

            for ( const auto &value: data.at( "aim" ) ) {
                AimIKConstraint aim{};
                aim.mJoint = joint( value.at( "joint" ) );
                aim.mEnabled = value.at( "enabled" ).get<bool>();
                aim.mTarget = Vector( value.at( "target" ) );
                aim.mPole = Vector( value.at( "pole" ) );
                aim.mForward = Vector( value.at( "forward" ) );
                aim.mUp = Vector( value.at( "up" ) );
                aim.mOffset = Vector( value.at( "offset" ) );
                aim.mWeight = Scalar( value.at( "weight" ), 0, 1 );
                aim.mTwist = Scalar( value.at( "twist" ), -1000000, 1000000 );
                aims.push_back( aim );
            }

            for ( const auto &value: data.at( "two_bone" ) ) {
                TwoBoneIKConstraint chain{};
                chain.mStart = joint( value.at( "start" ) );
                chain.mMiddle = joint( value.at( "middle" ) );
                chain.mEnd = joint( value.at( "end" ) );
                chain.mEnabled = value.at( "enabled" ).get<bool>();
                chain.mTarget = Vector( value.at( "target" ) );
                chain.mPole = Vector( value.at( "pole" ) );
                chain.mMiddleAxis = Vector( value.at( "axis" ) );
                chain.mWeight = Scalar( value.at( "weight" ), 0, 1 );
                chain.mTwist = Scalar( value.at( "twist" ), -1000000, 1000000 );
                chain.mSoften = Scalar( value.at( "soften" ), 0, 1 );
                chains.push_back( chain );
            }
            // Publish only after every entry validates; a failed load leaves the
            // previous animator settings intact.
            animator.GetAimConstraints( rig ) = eastl::move( aims );
            animator.GetTwoBoneConstraints( rig ) = eastl::move( chains );
            error.clear();
            return true;
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return false;
        }
    }

    static auto EncodeRigSettings( const Animator &animator, core::u32 rig ) -> nlohmann::json {
        MKT_BEGIN_PROFILER();
        nlohmann::json data{ { "aim", nlohmann::json::array() }, { "two_bone", nlohmann::json::array() } };

        for ( const auto &aim: animator.GetAimConstraints( rig ) ) {
            data["aim"].push_back( { { "joint", aim.mJoint }, { "enabled", aim.mEnabled }, { "target", Vector( aim.mTarget ) }, { "pole", Vector( aim.mPole ) }, { "forward", Vector( aim.mForward ) }, { "up", Vector( aim.mUp ) }, { "offset", Vector( aim.mOffset ) }, { "weight", aim.mWeight }, { "twist", aim.mTwist } } );
        }

        for ( const auto &chain: animator.GetTwoBoneConstraints( rig ) ) {
            data["two_bone"].push_back( { { "start", chain.mStart }, { "middle", chain.mMiddle }, { "end", chain.mEnd }, { "enabled", chain.mEnabled }, { "target", Vector( chain.mTarget ) }, { "pole", Vector( chain.mPole ) }, { "axis", Vector( chain.mMiddleAxis ) }, { "weight", chain.mWeight }, { "twist", chain.mTwist }, { "soften", chain.mSoften } } );
        }

        return data;
    }

    static auto EncodeAnimatorSettings( const Animator &animator ) -> nlohmann::json {
        nlohmann::json data{ { "version", 2 }, { "blend", animator.GetTransitionDuration() }, { "rigs", nlohmann::json::array() } };
        const auto model{ animator.GetModel() };

        for ( core::u32 rig{}; model && rig < model->GetRigs().size(); ++rig ) {
            auto settings{ EncodeRigSettings( animator, rig ) };
            settings["name"] = model->GetRigs()[rig].mName.c_str();
            data["rigs"].push_back( eastl::move( settings ) );
        }

        return data;
    }

    static auto DecodeAnimatorSettings( const nlohmann::json &data, Animator &animator, eastl::string &error ) -> bool {
        try {
            // Parse into private pose state first. Invalid data for any rig must
            // not partially replace the settings on a live character.
            Animator pending{ animator.GetModel() };
            const auto model{ animator.GetModel() };

            if ( !model || !model->HasArmature() ) {
                MKT_THROW_RUNTIME_ERROR( "Animator has no skeleton." );
            }

            const core::u32 count{ static_cast<core::u32>( model->GetRigs().size() ) };
            pending.SetTransitionDuration( Scalar( data.at( "blend" ), 0, 30 ) );

            if ( data.at( "version" ) == 1 ) {
                if ( !DecodeRigSettings( data, pending, 0, error ) ) {
                    return false;
                }
                // Legacy projects only authored settings for their single rig.
                for ( core::u32 rig{ 1 }; rig < count; ++rig ) {
                    pending.GetAimConstraints( rig ) = animator.GetAimConstraints( rig );
                    pending.GetTwoBoneConstraints( rig ) = animator.GetTwoBoneConstraints( rig );
                }
            }
            else if ( data.at( "version" ) == 2 && data.at( "rigs" ).is_array() && data.at( "rigs" ).size() == count ) {
                for ( core::u32 rig{}; rig < count; ++rig ) {
                    const auto &settings{ data.at( "rigs" ).at( rig ) };

                    if ( settings.at( "name" ) != model->GetRigs()[rig].mName.c_str() ) {
                        MKT_THROW_RUNTIME_ERROR( "Animator settings refer to a different skeleton." );
                    }

                    if ( !DecodeRigSettings( settings, pending, rig, error ) ) {
                        return false;
                    }
                }
            }
            else {
                MKT_THROW_RUNTIME_ERROR( "Unsupported animator rig settings." );
            }

            animator.SetTransitionDuration( pending.GetTransitionDuration() );

            for ( core::u32 rig{}; rig < count; ++rig ) {
                animator.GetAimConstraints( rig ) = eastl::move( pending.GetAimConstraints( rig ) );
                animator.GetTwoBoneConstraints( rig ) = eastl::move( pending.GetTwoBoneConstraints( rig ) );
            }

            error.clear();
            return true;
        } catch ( const std::exception &exception ) {
            error = exception.what();
            return false;
        }
    }

    static auto SerializeComponent( const AnimatorComponent &component, YAML::Emitter &emitter, const animation::AnimationWorld &animations ) -> void {
        MKT_BEGIN_PROFILER();
        YAML::Node node{};

        node["ID"] = component.GetAnimatorID();

        if ( const auto *animator{ animations.Find( component.GetAnimatorID() ) } ) {
            node["ModelPath"] = animator->GetModel()->GetPath().GetC_Str();

            if ( const auto *clip{ animator->GetCurrentAnimation() } ) {
                node["Clip"] = clip->GetName().c_str();
            }

            if ( !animator->GetAnimationReference().GetPath().IsEmpty() ) {
                node["AnimationPath"] = animator->GetAnimationReference().GetPath().GetC_Str();
            }
            node["Playing"] = animator->IsPlaying();
            node["ControllerPlaying"] = animator->GetControllerPlayback().IsPlaying();
            node["Controller"] = animator->GetController().EncodeController().dump();
            node["Settings"] = EncodeAnimatorSettings( *animator ).dump();
        }

        emitter << node;
    }

    static auto SerializeComponent( const SkinnedMeshRenderer &component, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        YAML::Node node;
        node["AnimatorID"] = component.GetAnimatorID();
        emitter << node;
    }

    static auto SerializeComponent( const KeyframeAnimationComponent &component, YAML::Emitter &emitter ) -> void {
        emitter << component.mClip.EncodeKeyframeClip();
    }

    auto AnimatorArchive::Read( const YAML::Node &node ) -> bool {
        if ( !node["ModelPath"] ) {
            return false;
        }

        Entry entry{ .mNode = node };
        entry.mModel = asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{ node["ModelPath"].as<std::string>().c_str() } ).Get();

        if ( entry.mModel.IsEmpty() ) {
            MKT_THROW_RUNTIME_ERROR( "Animator model could not be loaded." );
        }

        if ( node["Controller"] ) {
            eastl::string error{};

            if ( !entry.mController.emplace().DecodeController( nlohmann::json::parse( node["Controller"].as<std::string>() ), error ) ) {
                MKT_THROW_RUNTIME_ERROR( error.c_str() );
            }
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

        if ( entry.mController ) {
            animator->GetController() = *entry.mController;
        }

        if ( node["Settings"] ) {
            eastl::string error{};

            // Scenes with unreadable settings kept loading before; report instead of failing.
            if ( !DecodeAnimatorSettings( nlohmann::json::parse( node["Settings"].as<std::string>() ), *animator, error ) ) {
                MKT_CORE_LOGGER_ERROR( "Animator settings ignored: {}", error.c_str() );
            }
        }

        if ( node["AnimationPath"] ) {
            const filesystem::Path path{ node["AnimationPath"].as<std::string>().c_str() };
            auto clip{ asset::AssetRegistryService::Get()->LoadNow<asset::Animation>( path ).Get() };
            animator->SetAnimation( clip, asset::AssetRef<asset::Animation>{ path } );

            if ( !clip || animator->GetCurrentAnimation() != clip->GetResource() ) {
                MKT_THROW_RUNTIME_ERROR( "Saved animation uses an incompatible skeleton." );
            }

            animator->StopCurrentAnimation();
        }
        else if ( node["Clip"] ) {
            animator->SetCurrentAnimation( node["Clip"].as<std::string>().c_str() );
        }

        if ( node["ControllerPlaying"].as<bool>( false ) ) {
            ( void )animator->PlayController();
        }
        else if ( node["Playing"].as<bool>( false ) ) {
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

        return [savedID = reader.mNode["ID"].as<core::u64>()]( ComponentTarget &target ) {
            target.mActor.AddComponent<AnimatorComponent>( target.mAnimators.Acquire( target.mWorld, savedID ) );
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

    static auto ReadKeyframes( const ComponentReader &reader ) -> ComponentInstaller {
        KeyframeClip clip{};
        clip.DecodeKeyframeClip( reader.mNode );

        return [clip = eastl::move( clip )]( ComponentTarget &target ) {
            target.mActor.AddComponent<KeyframeAnimationComponent>().mClip = clip;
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

        try {
            copy.mResult.AddComponent<AnimatorComponent>( id );
        } catch ( ... ) {
            animations.Destroy( id );
            throw;
        }

        auto *animator{ animations.Find( id ) };

        if ( !animator ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot duplicate animator" );
        }

        animator->GetController() = original.GetController();
        animator->SetTransitionDuration( original.GetTransitionDuration() );
        animator->GetAimConstraints() = original.GetAimConstraints();
        animator->GetTwoBoneConstraints() = original.GetTwoBoneConstraints();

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

        if ( original.GetControllerPlayback().IsPlaying() ) {
            ( void )animator->PlayController();
        }
        else if ( original.IsPlaying() ) {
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
            .mKey = "KeyframeAnimationComponent",
            .mHas = &HasComponentToWrite<KeyframeAnimationComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<KeyframeAnimationComponent>(), writer.mOutput );
            },
            .mRead = &ReadKeyframes,
            .mCopy = &CopyComponent<KeyframeAnimationComponent>,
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
