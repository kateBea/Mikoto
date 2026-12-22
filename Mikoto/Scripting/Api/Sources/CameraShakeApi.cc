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

#include <Scene/Actor.hh>
#include <Scene/CameraShake.hh>
#include <Scene/Components/CameraShakeSourceComponent.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // CameraShake.Play's longest blend out, so a short jolt still ends on a fade.
    static constexpr core::f32 kBlendOutShare{ 0.5f };

    static auto ShakeId( scene::Actor &self ) -> core::u64 {
        return static_cast<core::u64>( self.GetComponent<scene::TagComponent>().GetGuid() );
    }

    static auto RequireSource( scene::Actor &self ) -> scene::CameraShakeSourceComponent & {
        if ( !self.HasComponent<scene::CameraShakeSourceComponent>() ) {
            ThrowScriptError( "the actor has no CameraShakeSource" );
        }

        return self.GetComponent<scene::CameraShakeSourceComponent>();
    }

    // Applies a change and clamps the source back to valid values.
    template<typename Change>
    static auto Modify( scene::Actor &self, Change &&change ) -> void {
        auto &source{ RequireSource( self ) };
        change( source );
        source.Sanitize();
    }

    auto CameraShake::Play( core::f32 intensity, core::f32 duration ) -> void {
        if ( !std::isfinite( intensity ) || !std::isfinite( duration ) || intensity <= 0.0f ) {
            return;
        }

        auto shake{ scene::MakeDefaultCameraShake() };
        shake.mDuration = duration;

        if ( duration > 0.0f ) {
            shake.mBlendOut = glm::min( shake.mBlendOut, duration * kBlendOutShare );
        }

        shake.Sanitize();
        ScriptContext::RequireCurrent().GetCameraShakes().Play( shake, intensity );
    }

    auto CameraShake::StopAll( bool immediately ) -> void {
        ScriptContext::RequireCurrent().GetCameraShakes().StopAll( immediately );
    }

    auto CameraShake::IsShaking() -> bool {
        return ScriptContext::RequireCurrent().GetCameraShakes().GetCount() > 0;
    }

    auto CameraShakeSource::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::CameraShakeSourceComponent>();
    }

    auto CameraShakeSource::GetScale( scene::Actor &self ) -> core::f32 {
        return RequireSource( self ).mScale;
    }

    auto CameraShakeSource::SetScale( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::CameraShakeSourceComponent &source ) { source.mScale = value; } );
    }

    auto CameraShakeSource::GetInnerRadius( scene::Actor &self ) -> core::f32 {
        return RequireSource( self ).mInnerRadius;
    }

    auto CameraShakeSource::SetInnerRadius( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::CameraShakeSourceComponent &source ) { source.mInnerRadius = value; } );
    }

    auto CameraShakeSource::GetOuterRadius( scene::Actor &self ) -> core::f32 {
        return RequireSource( self ).mOuterRadius;
    }

    auto CameraShakeSource::SetOuterRadius( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::CameraShakeSourceComponent &source ) { source.mOuterRadius = value; } );
    }

    auto CameraShakeSource::GetFalloff( scene::Actor &self ) -> core::f32 {
        return RequireSource( self ).mFalloff;
    }

    auto CameraShakeSource::SetFalloff( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::CameraShakeSourceComponent &source ) { source.mFalloff = value; } );
    }

    auto CameraShakeSource::GetDuration( scene::Actor &self ) -> core::f32 {
        return RequireSource( self ).mShake.mDuration;
    }

    auto CameraShakeSource::SetDuration( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::CameraShakeSourceComponent &source ) { source.mShake.mDuration = value; } );
    }

    auto CameraShakeSource::GetPlayOnStart( scene::Actor &self ) -> bool {
        return RequireSource( self ).mPlayOnStart;
    }

    auto CameraShakeSource::SetPlayOnStart( scene::Actor &self, bool value ) -> void {
        RequireSource( self ).mPlayOnStart = value;
    }

    auto CameraShakeSource::GetIsPlaying( scene::Actor &self ) -> bool {
        RequireSource( self );
        return ScriptContext::RequireCurrent().GetCameraShakes().IsPlaying( ShakeId( self ) );
    }

    auto CameraShakeSource::Play( scene::Actor &self, core::f32 scale ) -> void {
        const auto &source{ RequireSource( self ) };

        if ( std::isfinite( scale ) && scale > 0.0f ) {
            ScriptContext::RequireCurrent().GetCameraShakes().Play( source.mShake, source.mScale * scale, ShakeId( self ) );
        }
    }

    auto CameraShakeSource::Stop( scene::Actor &self, bool immediately ) -> void {
        RequireSource( self );
        ScriptContext::RequireCurrent().GetCameraShakes().Stop( ShakeId( self ), immediately );
    }
}// namespace mikoto::scripting::api
