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

#include <glm/glm.hpp>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Api/AnimatableProperties.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Sequencer/SequencePlayerSystem.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static_assert( static_cast<core::u32>( TweenEase::eElastic ) == static_cast<core::u32>( sequencer::TweenEase::eElastic ) );

    // ---------------------------------------------------------------- SequencePlayer

    static auto RequirePlayer( scene::Actor &self ) -> scene::SequencePlayerComponent & {
        if ( !self.HasComponent<scene::SequencePlayerComponent>() ) {
            ThrowScriptError( "the actor has no SequencePlayer" );
        }

        return self.GetComponent<scene::SequencePlayerComponent>();
    }

    // The sequence as it plays; null without a file.
    static auto FindInstance( scene::Actor &self ) -> sequencer::SequenceInstance * {
        ( void )RequirePlayer( self );
        auto &world{ ScriptContext::RequireCurrent() };
        return sequencer::SequencePlayers::Get( world ).Resolve( world, self );
    }

    static auto GetStart( const sequencer::SequenceInstance &instance ) -> core::f64 {
        const auto *document{ instance.GetDocument() };
        return document ? static_cast<core::f64>( document->mRange.mStart ) : 0.0;
    }

    auto SequencePlayer::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::SequencePlayerComponent>();
    }

    auto SequencePlayer::GetSequence( scene::Actor &self ) -> eastl::string {
        return eastl::string{ RequirePlayer( self ).mSequence.GetC_Str() };
    }

    auto SequencePlayer::SetSequence( scene::Actor &self, const eastl::string_view value ) -> void {
        RequirePlayer( self ).mSequence = value.empty() ? filesystem::Path{} : filesystem::Path{ eastl::string{ value } };
        ( void )FindInstance( self );
    }

    auto SequencePlayer::GetIsPlaying( scene::Actor &self ) -> bool {
        const auto *instance{ FindInstance( self ) };
        return instance && instance->IsPlaying();
    }

    auto SequencePlayer::GetTime( scene::Actor &self ) -> core::f32 {
        const auto *instance{ FindInstance( self ) };
        return instance ? static_cast<core::f32>( sequencer::ToSeconds( instance->GetTime() - GetStart( *instance ) ) ) : 0.0f;
    }

    auto SequencePlayer::SetTime( scene::Actor &self, const core::f32 value ) -> void {
        if ( !std::isfinite( value ) ) {
            ThrowScriptError( "the value is not a finite number" );
        }

        if ( auto *instance{ FindInstance( self ) } ) {
            instance->SetTime( GetStart( *instance ) + static_cast<core::f64>( value ) * static_cast<core::f64>( sequencer::kTicksPerSecond ) );
        }
    }

    auto SequencePlayer::GetDuration( scene::Actor &self ) -> core::f32 {
        const auto *instance{ FindInstance( self ) };
        const auto *document{ instance ? instance->GetDocument() : nullptr };
        return document ? static_cast<core::f32>( sequencer::ToSeconds( static_cast<core::f64>( document->mRange.GetLength() ) ) ) : 0.0f;
    }

    auto SequencePlayer::GetSpeed( scene::Actor &self ) -> core::f32 {
        return RequirePlayer( self ).mSpeed;
    }

    auto SequencePlayer::SetSpeed( scene::Actor &self, const core::f32 value ) -> void {
        auto &speed{ RequirePlayer( self ).mSpeed };
        speed = std::isfinite( value ) ? glm::max( value, 0.0f ) : 1.0f;

        if ( auto *instance{ FindInstance( self ) } ) {
            instance->SetSpeed( speed );
        }
    }

    auto SequencePlayer::GetIsLooping( scene::Actor &self ) -> bool {
        return RequirePlayer( self ).mLoops;
    }

    auto SequencePlayer::SetIsLooping( scene::Actor &self, const bool value ) -> void {
        RequirePlayer( self ).mLoops = value;

        if ( auto *instance{ FindInstance( self ) } ) {
            instance->SetLoops( value );
        }
    }

    auto SequencePlayer::Play( scene::Actor &self ) -> void {
        if ( auto *instance{ FindInstance( self ) } ) {
            instance->Play();
        }
    }

    auto SequencePlayer::Pause( scene::Actor &self ) -> void {
        if ( auto *instance{ FindInstance( self ) } ) {
            instance->Pause();
        }
    }

    auto SequencePlayer::Stop( scene::Actor &self ) -> void {
        if ( auto *instance{ FindInstance( self ) } ) {
            instance->Stop( false );
        }
    }

    auto SequencePlayer::Skip( scene::Actor &self ) -> void {
        if ( auto *instance{ FindInstance( self ) } ) {
            instance->Skip();
        }
    }

    auto SequencePlayer::GoTo( scene::Actor &self, const eastl::string_view marker ) -> bool {
        auto *instance{ FindInstance( self ) };
        const auto *document{ instance ? instance->GetDocument() : nullptr };
        const auto *found{ document ? document->FindMarker( marker ) : nullptr };

        if ( !found ) {
            return false;
        }

        instance->SetTime( static_cast<core::f64>( found->mTime ) );
        return true;
    }

    auto SequencePlayer::Bind( scene::Actor &self, const eastl::string_view role, scene::Actor *performer ) -> void {
        auto &roles{ RequirePlayer( self ).mBindings };
        eastl::erase_if( roles, [role]( const scene::SequenceRole &candidate ) { return role == eastl::string_view{ candidate.mName }; } );

        if ( performer ) {
            roles.push_back( { .mName = eastl::string{ role }, .mActor = ScriptContext::GetActorId( *performer ) } );
        }

        if ( auto *instance{ FindInstance( self ) } ) {
            instance->SetRoles( roles );
        }
    }

    // ---------------------------------------------------------------- Tween

    static auto StartTween( const scene::Actor *actor, sequencer::Tween tween, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        if ( !actor ) {
            ThrowScriptError( "there is no actor to move" );
        }

        const auto finite{ std::isfinite( tween.mTo.x ) && std::isfinite( tween.mTo.y ) && std::isfinite( tween.mTo.z ) && std::isfinite( tween.mTo.w ) };

        if ( !finite || !std::isfinite( seconds ) ) {
            ThrowScriptError( "the value is not a finite number" );
        }

        tween.mActor = ScriptContext::GetActorId( *actor );
        tween.mSeconds = seconds;
        tween.mEase = static_cast<sequencer::TweenEase>( ease );
        return sequencer::SequencePlayers::Get( ScriptContext::RequireCurrent() ).mTweens.Start( tween );
    }

    static auto StartPropertyTween( scene::Actor *actor, const eastl::string_view name, const core::float4 &to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        const auto *property{ FindAnimatableProperty( name ) };

        if ( !property ) {
            ThrowScriptError( std::string{ "there is no property named " } + std::string{ name.data(), name.size() } );
        }

        return StartTween( actor, { .mTarget = sequencer::TweenTarget::eProperty, .mProperty = property, .mTo = sequencer::TweenValue{ to } }, seconds, ease );
    }

    auto Tween::Move( scene::Actor *transform, const core::float3 &to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        return StartTween( transform, { .mTarget = sequencer::TweenTarget::ePosition, .mTo = { to, 0.0f } }, seconds, ease );
    }

    auto Tween::Rotate( scene::Actor *transform, const core::quat &to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        return StartTween( transform, { .mTarget = sequencer::TweenTarget::eRotation, .mTo = { to.x, to.y, to.z, to.w } }, seconds, ease );
    }

    auto Tween::Scale( scene::Actor *transform, const core::float3 &to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        return StartTween( transform, { .mTarget = sequencer::TweenTarget::eScale, .mTo = { to, 0.0f } }, seconds, ease );
    }

    auto Tween::Property( scene::Actor *actor, const eastl::string_view property, const core::f32 to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        return StartPropertyTween( actor, property, core::float4{ to, 0.0f, 0.0f, 0.0f }, seconds, ease );
    }

    auto Tween::PropertyVector( scene::Actor *actor, const eastl::string_view property, const core::float3 &to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        return StartPropertyTween( actor, property, core::float4{ to, 0.0f }, seconds, ease );
    }

    auto Tween::PropertyColor( scene::Actor *actor, const eastl::string_view property, const core::float4 &to, const core::f32 seconds, const TweenEase ease ) -> core::u32 {
        return StartPropertyTween( actor, property, to, seconds, ease );
    }

    auto Tween::Stop( const core::u32 tween ) -> void {
        sequencer::SequencePlayers::Get( ScriptContext::RequireCurrent() ).mTweens.Stop( tween );
    }

    auto Tween::StopAll( scene::Actor *actor ) -> void {
        if ( actor ) {
            sequencer::SequencePlayers::Get( ScriptContext::RequireCurrent() ).mTweens.StopActor( ScriptContext::GetActorId( *actor ) );
        }
    }

    auto Tween::IsRunning( const core::u32 tween ) -> bool {
        return sequencer::SequencePlayers::Get( ScriptContext::RequireCurrent() ).mTweens.IsRunning( tween );
    }

}// namespace mikoto::scripting::api
