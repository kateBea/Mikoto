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

#include <Scene/Actor.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"


namespace mikoto::scripting::api {

    // The script enums carry Unity's names for the component's modes.
    static auto ToScene( ReflectionProbeMode mode ) -> scene::ReflectionProbeMode {
        return mode == ReflectionProbeMode::eRealtime ? scene::ReflectionProbeMode::eRealtime : scene::ReflectionProbeMode::eBaked;
    }

    static auto ToScene( ReflectionProbeRefreshMode refresh ) -> scene::ReflectionProbeRefresh {
        switch ( refresh ) {
            case ReflectionProbeRefreshMode::eEveryFrame: return scene::ReflectionProbeRefresh::eEveryFrame;
            case ReflectionProbeRefreshMode::eViaScripting: return scene::ReflectionProbeRefresh::eViaScript;
            default: return scene::ReflectionProbeRefresh::eOnLoad;
        }
    }

    static auto ToScene( ReflectionProbeTimeSlicingMode slicing ) -> scene::ReflectionProbeTimeSlicing {
        switch ( slicing ) {
            case ReflectionProbeTimeSlicingMode::eRefilterEachFace: return scene::ReflectionProbeTimeSlicing::eRefilterEachFace;
            case ReflectionProbeTimeSlicingMode::eNoTimeSlicing: return scene::ReflectionProbeTimeSlicing::eNoTimeSlicing;
            default: return scene::ReflectionProbeTimeSlicing::eIndividualFaces;
        }
    }

    static auto RequireProbe( scene::Actor &self ) -> scene::ReflectionProbeComponent & {
        if ( !self.HasComponent<scene::ReflectionProbeComponent>() ) {
            ThrowScriptError( "the actor has no ReflectionProbe" );
        }

        return self.GetComponent<scene::ReflectionProbeComponent>();
    }

    // Applies a change and clamps the component back to valid values.
    template<typename Change>
    static auto Modify( scene::Actor &self, Change &&change ) -> void {
        auto &probe{ RequireProbe( self ) };
        change( probe );
        probe.Sanitize();
    }

    auto ReflectionProbe::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::ReflectionProbeComponent>();
    }

    auto ReflectionProbe::GetMode( scene::Actor &self ) -> ReflectionProbeMode {
        return RequireProbe( self ).mMode == scene::ReflectionProbeMode::eRealtime ? ReflectionProbeMode::eRealtime : ReflectionProbeMode::eBaked;
    }

    auto ReflectionProbe::SetMode( scene::Actor &self, ReflectionProbeMode value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mMode = ToScene( value ); } );
    }

    auto ReflectionProbe::GetRefreshMode( scene::Actor &self ) -> ReflectionProbeRefreshMode {
        switch ( RequireProbe( self ).mRefresh ) {
            case scene::ReflectionProbeRefresh::eEveryFrame: return ReflectionProbeRefreshMode::eEveryFrame;
            case scene::ReflectionProbeRefresh::eViaScript: return ReflectionProbeRefreshMode::eViaScripting;
            default: return ReflectionProbeRefreshMode::eOnAwake;
        }
    }

    auto ReflectionProbe::SetRefreshMode( scene::Actor &self, ReflectionProbeRefreshMode value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mRefresh = ToScene( value ); } );
    }

    auto ReflectionProbe::GetTimeSlicingMode( scene::Actor &self ) -> ReflectionProbeTimeSlicingMode {
        switch ( RequireProbe( self ).mTimeSlicing ) {
            case scene::ReflectionProbeTimeSlicing::eRefilterEachFace: return ReflectionProbeTimeSlicingMode::eRefilterEachFace;
            case scene::ReflectionProbeTimeSlicing::eNoTimeSlicing: return ReflectionProbeTimeSlicingMode::eNoTimeSlicing;
            default: return ReflectionProbeTimeSlicingMode::eIndividualFaces;
        }
    }

    auto ReflectionProbe::SetTimeSlicingMode( scene::Actor &self, ReflectionProbeTimeSlicingMode value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mTimeSlicing = ToScene( value ); } );
    }

    auto ReflectionProbe::GetIntensity( scene::Actor &self ) -> core::f32 {
        return RequireProbe( self ).mIntensity;
    }

    auto ReflectionProbe::SetIntensity( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mIntensity = value; } );
    }

    auto ReflectionProbe::GetSkyVisibility( scene::Actor &self ) -> core::f32 {
        return RequireProbe( self ).mSkyVisibility;
    }

    auto ReflectionProbe::SetSkyVisibility( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mSkyVisibility = value; } );
    }

    auto ReflectionProbe::GetImportance( scene::Actor &self ) -> core::i32 {
        return RequireProbe( self ).mPriority;
    }

    auto ReflectionProbe::SetImportance( scene::Actor &self, core::i32 value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mPriority = value; } );
    }

    auto ReflectionProbe::GetBlendDistance( scene::Actor &self ) -> core::f32 {
        return RequireProbe( self ).mBlendDistance;
    }

    auto ReflectionProbe::SetBlendDistance( scene::Actor &self, core::f32 value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mBlendDistance = value; } );
    }

    auto ReflectionProbe::GetBoxProjection( scene::Actor &self ) -> bool {
        return RequireProbe( self ).mBoxProjection;
    }

    auto ReflectionProbe::SetBoxProjection( scene::Actor &self, bool value ) -> void {
        Modify( self, [value]( scene::ReflectionProbeComponent &probe ) { probe.mBoxProjection = value; } );
    }

    auto ReflectionProbe::GetSize( scene::Actor &self ) -> core::float3 {
        return RequireProbe( self ).mInfluenceSize;
    }

    auto ReflectionProbe::SetSize( scene::Actor &self, const core::float3 &value ) -> void {
        Modify( self, [&value]( scene::ReflectionProbeComponent &probe ) {
            const auto radius{ 0.5f * glm::max( value.x, glm::max( value.y, value.z ) ) };
            probe.mInfluenceSize = value;
            probe.mProxySize = value;
            probe.mInfluenceRadius = radius;
            probe.mProxyRadius = radius;
        } );
    }

    auto ReflectionProbe::RenderProbe( scene::Actor &self ) -> void {
        RequireProbe( self ).RequestCapture();
    }

}// namespace mikoto::scripting::api
