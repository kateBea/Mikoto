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


#include <cmath>
#include <string>

#include <EASTL/algorithm.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/quaternion.hpp>

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <Animation/AnimationGraphInstance.hh>
#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Multiplayer/ActorBinding.hh>
#include <Multiplayer/PackedJson.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Api/AnimatableProperties.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/BehaviourWorldSystem.hh>

namespace mikoto::multiplayer {

    using namespace mikoto::core;

    /** The animator comes right behind the common values. */
    static constexpr usize kAnimatorValue{ kCommonValueCount };
    static constexpr usize kFirstProperty{ kAnimatorValue + 1 };

    MKT_NODISCARD static auto ToText( const nlohmann::json &value ) -> eastl::string {
        return value.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ).c_str();
    }

    MKT_NODISCARD static auto Parse( const eastl::string_view text ) -> nlohmann::json {
        return nlohmann::json::parse( text.begin(), text.end(), nullptr, false );
    }

    // Itself, or the first below it: a character's picture is usually a child of what moves it.
    MKT_NODISCARD static auto FindAnimated( const scene::World &world, const u64 actor ) -> u64 {
        const auto *found{ world.FindByID( actor ) };

        if ( !found || found->HasComponent<scene::AnimatorComponent>() ) {
            return found ? actor : 0;
        }

        for ( const auto child: found->GetComponent<scene::RelationComponent>().GetChildren() ) {
            const auto *below{ world.FindByID( child ) };
            const auto animated{ below && !below->HasComponent<scene::NetworkActorComponent>() ? FindAnimated( world, child ) : 0 };

            if ( animated != 0 ) {
                return animated;
            }
        }

        return 0;
    }

    // ---------------------------------------------------------------- Classes

    auto SchemaCache::Clear() -> void {
        mSchemas.clear();
    }

    auto SchemaCache::Find( const scene::BehaviourSlot &slot ) -> SchemaHandle {
        const auto key{ fmt::format( "{}|{}|{}", static_cast<u32>( slot.mLanguage ), slot.mSource.GetC_Str(), slot.mClassName.c_str() ) };
        auto &schema{ mSchemas[key] };

        if ( !schema ) {
            auto found{ scripting::BehaviourRuntimes::FindSchema( slot.mLanguage, slot.mSource, slot.mClassName ) };
            schema = eastl::make_shared<const scripting::BehaviourSchema>( found ? eastl::move( *found ) : scripting::BehaviourSchema{} );
        }

        return schema;
    }

    // ---------------------------------------------------------------- An actor

    ActorBinding::ActorBinding( scene::World &world, const u64 actor, SchemaCache &schemas )
        : mWorld{ world },
          mActor{ actor },
          mAnimated{ FindAnimated( world, actor ) } {
        const auto *found{ GetActor() };

        if ( !found ) {
            return;
        }

        for ( const auto &name: found->GetComponent<scene::NetworkActorComponent>().mProperties ) {
            if ( const auto *property{ scripting::api::FindAnimatableProperty( name ) } ) {
                mProperties.push_back( property );
            }
            else {
                MKT_CORE_LOGGER_WARN( "Network: no component has a property '{}'.", name );
            }
        }

        if ( found->HasComponent<scene::BehaviourComponent>() ) {
            for ( const auto &slot: found->GetComponent<scene::BehaviourComponent>().GetSlots() ) {
                mScripts.push_back( { .mSlot = slot.mId, .mSchema = schemas.Find( slot ) } );
            }
        }

        for ( usize script{}; script < mScripts.size(); ++script ) {
            for ( const auto &field: mScripts[script].mSchema->mFields ) {
                if ( field.mIsReplicated ) {
                    mFields.push_back( { .mScript = script, .mField = &field } );
                }
            }
        }

        mCaptured.resize( mScripts.size() );

        if ( kFirstProperty + mProperties.size() + mFields.size() > kMostValues ) {
            MKT_CORE_LOGGER_WARN( "Network: '{}' replicates more than {} values; the last ones stay behind.", found->GetComponent<scene::TagComponent>().GetTag(), kMostValues );
        }
    }

    auto ActorBinding::FindGraph() const -> animation::AnimationGraphInstance * {
        const auto *found{ mAnimated != 0 ? mWorld.FindByID( mAnimated ) : nullptr };

        if ( !found || !found->HasComponent<scene::AnimatorComponent>() ) {
            return nullptr;
        }

        auto *animator{ mWorld.GetAnimation().Find( found->GetComponent<scene::AnimatorComponent>().GetAnimatorID() ) };
        return animator ? animator->GetGraph() : nullptr;
    }

    auto ActorBinding::GetActor() const -> scene::Actor * {
        return mWorld.FindByID( mActor );
    }

    auto ActorBinding::GetActorID() const -> u64 {
        return mActor;
    }

    auto ActorBinding::GetScripts() const -> const eastl::vector<Script> & {
        return mScripts;
    }

    auto ActorBinding::GetValueNames() const -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> names{ "Position", "Rotation", "Scale", "Active", "Owner", "Animator" };

        for ( const auto *property: mProperties ) {
            names.emplace_back( property->mName );
        }

        for ( const auto &field: mFields ) {
            names.push_back( string::Format( "{}.{}", mScripts[field.mScript].mSchema->mClassName, field.mField->mName ) );
        }

        return names;
    }

    // ---------------------------------------------------------------- The server

    auto ActorBinding::Capture() -> ActorValues {
        ActorValues values{};
        auto *actor{ GetActor() };

        if ( !actor ) {
            return values;
        }

        const auto &network{ actor->GetComponent<scene::NetworkActorComponent>() };

        if ( network.mSendsMovement ) {
            const auto movement{ CaptureMovement( mWorld, *actor ) };
            const auto &basis{ actor->GetComponent<scene::TransformComponent>().GetWorldPose().mBasis };
            values.push_back( PackPosition( movement.mPosition ) );
            values.push_back( PackRotation( movement.mRotation ) );

            // Rounded, or the last digits of a turning actor's scale would travel all the time.
            const float3 scale{ glm::length( basis[0] ), glm::length( basis[1] ), glm::length( basis[2] ) };
            values.push_back( PackScale( glm::round( scale * 1000.0f ) / 1000.0f ) );
        }
        else {
            values.push_back( PackPosition( {} ) );
            values.push_back( PackRotation( quat{ 1.0f, 0.0f, 0.0f, 0.0f } ) );
            values.push_back( PackScale( float3{ 1.0f } ) );
        }

        values.push_back( Bytes{ static_cast<u8>( actor->GetComponent<scene::TagComponent>().IsActiveSelf() ? 1 : 0 ) } );
        values.push_back( Bytes{ network.mOwner } );
        values.push_back( CaptureAnimator() );

        if ( !mProperties.empty() ) {
            const scripting::ScriptContext::Scope scope{ mWorld };

            for ( const auto *property: mProperties ) {
                float4 value{};
                ByteWriter writer{};

                if ( scripting::api::TryRead( *property, *actor, value ) ) {
                    for ( u32 channel{}; channel < property->mChannels; ++channel ) {
                        writer.WriteFloat( value[static_cast<i32>( channel )] );
                    }
                }

                values.push_back( writer.GetBytes() );
            }
        }

        CaptureFields( values );
        return values;
    }

    auto ActorBinding::HearChanges() -> void {
        ActorValues values{};
        CaptureFields( values );
    }

    auto ActorBinding::CaptureFields( ActorValues &values ) -> void {
        if ( mFields.empty() ) {
            return;
        }

        auto *behaviours{ scripting::BehaviourWorldSystem::Find( mWorld ) };
        const auto *actor{ GetActor() };

        if ( !behaviours || !actor || !actor->HasComponent<scene::BehaviourComponent>() ) {
            return;
        }

        /** What a script wants to hear once every value is taken. */
        struct Change {
            u64 mSlot{};
            const eastl::string *mMethod{};
            eastl::string mBefore{};
        };

        eastl::vector<Change> changes{};
        const auto &component{ actor->GetComponent<scene::BehaviourComponent>() };
        nlohmann::json saved{};
        usize loaded{ mScripts.size() };

        for ( auto &field: mFields ) {
            const auto &script{ mScripts[field.mScript] };

            // Its text says whether anything is different at all; most of the time nothing is.
            if ( loaded != field.mScript ) {
                loaded = field.mScript;
                const auto *slot{ component.Find( script.mSlot ) };
                auto text{ slot ? behaviours->ReadFields( mActor, *slot ) : eastl::string{} };
                saved = text == mCaptured[field.mScript] ? nlohmann::json{} : Parse( text );
                mCaptured[field.mScript] = eastl::move( text );
            }

            if ( const auto found{ saved.is_object() ? saved.find( field.mField->mName.c_str() ) : saved.end() }; saved.is_object() && found != saved.end() ) {
                if ( auto text{ ToText( *found ) }; text != field.mText ) {
                    if ( field.mIsKnown && !field.mField->mOnChanged.empty() ) {
                        changes.push_back( { .mSlot = script.mSlot, .mMethod = &field.mField->mOnChanged, .mBefore = field.mText } );
                    }

                    field.mBytes = PackJson( text );
                    field.mText = eastl::move( text );
                    field.mIsKnown = true;
                }
            }

            values.push_back( field.mBytes );
        }

        for ( const auto &change: changes ) {
            ( void )behaviours->Invoke( mActor, change.mSlot, *change.mMethod, string::Format( "[{}]", change.mBefore ) );
        }
    }

    auto ActorBinding::CaptureAnimator() const -> Bytes {
        const auto *graph{ FindGraph() };

        if ( !graph ) {
            return {};
        }

        ByteWriter writer{};
        const auto values{ graph->CaptureParameters() };
        const auto &parameters{ graph->GetGraph()->mParameters };

        for ( usize index{}; index < values.size(); ++index ) {
            switch ( parameters[index].mType ) {
                case animation::GraphParameterType::eInteger:
                    writer.WriteSigned( std::llround( values[index] ) );
                    break;

                case animation::GraphParameterType::eBool:
                    writer.WriteByte( values[index] > 0.0f ? 1 : 0 );
                    break;

                case animation::GraphParameterType::eTrigger:
                    writer.WriteByte( static_cast<u8>( static_cast<u32>( values[index] ) ) );
                    break;

                default: {
                    // Half precision is more than a blend can show.
                    const auto half{ glm::packHalf1x16( values[index] ) };
                    writer.WriteByte( static_cast<u8>( half ) );
                    writer.WriteByte( static_cast<u8>( half >> 8 ) );
                    break;
                }
            }
        }

        return writer.GetBytes();
    }

    auto ActorBinding::CapturePredicted( const Script &script ) const -> eastl::string {
        const auto &fields{ script.mSchema->mFields };

        if ( eastl::none_of( fields.begin(), fields.end(), []( const scripting::BehaviourField &field ) { return field.mIsPredicted; } ) ) {
            return "{}";
        }

        auto *behaviours{ scripting::BehaviourWorldSystem::Find( mWorld ) };
        const auto *actor{ GetActor() };
        const auto *slot{ actor && actor->HasComponent<scene::BehaviourComponent>() ? actor->GetComponent<scene::BehaviourComponent>().Find( script.mSlot ) : nullptr };
        const auto saved = behaviours && slot ? Parse( behaviours->ReadFields( mActor, *slot ) ) : nlohmann::json{};
        auto predicted = nlohmann::json::object();

        for ( const auto &field: fields ) {
            if ( field.mIsPredicted && saved.is_object() && saved.contains( field.mName.c_str() ) ) {
                predicted[field.mName.c_str()] = saved[field.mName.c_str()];
            }
        }

        return ToText( predicted );
    }

    // ---------------------------------------------------------------- A client

    auto ActorBinding::Apply( const usize value, const ByteView bytes, const bool keepsPrediction ) -> void {
        auto *actor{ GetActor() };

        if ( !actor || value < kAnimatorValue ) {
            return;
        }

        if ( value == kAnimatorValue ) {
            if ( !keepsPrediction && !ApplyAnimator( bytes ) ) {
                mWaitingAnimator.assign( bytes.begin(), bytes.end() );
            }

            return;
        }

        if ( const auto property{ value - kFirstProperty }; property < mProperties.size() ) {
            const auto &target{ *mProperties[property] };
            ByteReader reader{ bytes };
            float4 channels{};

            for ( u32 channel{}; channel < target.mChannels; ++channel ) {
                channels[static_cast<i32>( channel )] = reader.ReadFloat();
            }

            if ( !reader.HasFailed() ) {
                const scripting::ScriptContext::Scope scope{ mWorld };
                ( void )scripting::api::TryWrite( target, *actor, channels );
            }

            return;
        }

        if ( const auto field{ value - kFirstProperty - mProperties.size() }; field < mFields.size() ) {
            ApplyField( mFields[field], bytes, keepsPrediction );
        }
    }

    auto ActorBinding::ApplyWaiting() -> void {
        if ( !mWaitingAnimator.empty() && ApplyAnimator( mWaitingAnimator ) ) {
            mWaitingAnimator.clear();
        }
    }

    auto ActorBinding::ApplyField( Field &field, const ByteView bytes, const bool keepsPrediction ) -> void {
        auto *behaviours{ scripting::BehaviourWorldSystem::Find( mWorld ) };
        auto *actor{ GetActor() };
        auto text{ UnpackJson( bytes ) };

        if ( !behaviours || !actor || !actor->HasComponent<scene::BehaviourComponent>() || !text || ( keepsPrediction && field.mField->mIsPredicted ) ) {
            return;
        }

        const auto &script{ mScripts[field.mScript] };
        auto &component{ actor->GetComponent<scene::BehaviourComponent>() };
        const auto *slot{ component.Find( script.mSlot ) };
        const auto name{ field.mField->mName.c_str() };

        if ( !slot ) {
            return;
        }

        auto saved = Parse( behaviours->ReadFields( mActor, *slot ) );
        saved = saved.is_object() ? saved : nlohmann::json::object();
        const auto before{ saved.contains( name ) ? ToText( saved[name] ) : field.mField->mDefault };
        saved[name] = Parse( *text );

        // One that hasn't been made yet starts with it, so its Awake and Start already know.
        if ( !behaviours->HasInstance( mActor, script.mSlot ) ) {
            component.SetFields( script.mSlot, ToText( saved ) );
            return;
        }

        auto change = nlohmann::json::object();
        change[name] = saved[name];
        behaviours->WriteFields( mActor, script.mSlot, ToText( change ) );

        if ( !field.mField->mOnChanged.empty() && !IsAlmostSameJson( before, *text ) ) {
            ( void )behaviours->Invoke( mActor, script.mSlot, field.mField->mOnChanged, string::Format( "[{}]", before ) );
        }
    }

    auto ActorBinding::ApplyAnimator( const ByteView bytes ) -> bool {
        auto *graph{ FindGraph() };

        if ( !graph ) {
            return bytes.empty();
        }

        ByteReader reader{ bytes };
        const auto parameters{ graph->GetGraph()->mParameters };
        mTriggers.resize( parameters.size() );

        for ( usize index{}; index < parameters.size() && !reader.IsAtEnd(); ++index ) {
            const auto &parameter{ parameters[index] };

            switch ( parameter.mType ) {
                case animation::GraphParameterType::eInteger:
                    graph->SetParameter( parameter.mID, static_cast<f32>( reader.ReadSigned() ) );
                    break;

                case animation::GraphParameterType::eBool:
                    graph->SetParameter( parameter.mID, reader.ReadByte() != 0 ? 1.0f : 0.0f );
                    break;

                case animation::GraphParameterType::eTrigger: {
                    const auto count{ reader.ReadByte() };

                    // The first count only says where counting starts.
                    if ( mHasTriggers && count != mTriggers[index] ) {
                        graph->SetParameter( parameter.mID, 1.0f );
                    }

                    mTriggers[index] = count;
                    break;
                }

                default: {
                    const auto low{ reader.ReadByte() };
                    const auto high{ reader.ReadByte() };
                    const auto value{ glm::unpackHalf1x16( static_cast<u16>( low | high << 8 ) ) };
                    graph->SetParameter( parameter.mID, std::isfinite( value ) ? value : 0.0f );
                    break;
                }
            }
        }

        mHasTriggers = true;
        return true;
    }

    auto CaptureMovement( scene::World &world, scene::Actor &actor ) -> Movement {
        const auto *physics{ world.GetPhysics() };

        if ( const auto pose{ physics ? physics->FindSimulatedPose( actor.Get() ) : eastl::nullopt } ) {
            return { .mPosition = pose->mPosition, .mRotation = pose->mRotation };
        }

        const auto pose{ actor.GetComponent<scene::TransformComponent>().GetWorldPose() };
        const float3x3 turned{ glm::normalize( pose.mBasis[0] ), glm::normalize( pose.mBasis[1] ), glm::normalize( pose.mBasis[2] ) };
        return { .mPosition = pose.mPosition, .mRotation = glm::quat_cast( turned ) };
    }

}// namespace mikoto::multiplayer
