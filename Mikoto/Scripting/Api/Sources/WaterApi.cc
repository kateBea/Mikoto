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

#include <Scene/Actor.hh>
#include <Scene/Components/DryAreaComponent.hh>
#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/Components/SeaState.hh>
#include <Scene/WaterSurface.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptApiBridge.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

// Water ( the waves of scene::WaterSimulationComponent, and any water's surface ) and dry areas.

namespace mikoto::scripting::api {

    using FftSettings = scene::WaterSimulationComponent::FftSettings;

    static auto RequireWater( scene::Actor &self ) -> scene::WaterSimulationComponent & {
        if ( !self.HasComponent<scene::WaterSimulationComponent>() ) {
            ThrowScriptError( "the actor has no Water" );
        }

        return self.GetComponent<scene::WaterSimulationComponent>();
    }

    static auto GetSetting( scene::Actor &self, core::f32 FftSettings::*member ) -> core::f32 {
        return RequireWater( self ).GetCurrentSettings().*member;
    }

    static auto SetSetting( scene::Actor &self, core::f32 FftSettings::*member, const core::f32 value ) -> void {
        auto &water{ RequireWater( self ) };
        auto settings{ water.GetCurrentSettings() };
        settings.*member = value;
        water.SetFftSettings( settings );
    }

    static auto Change( scene::Actor &self, const scene::SeaState &state, const core::f32 seconds ) -> void {
        auto &water{ RequireWater( self ) };

        if ( seconds > 0.0f ) {
            water.BlendTo( state, seconds );
        }
        else {
            water.SetSeaState( state );
        }
    }

    auto Water::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::WaterSimulationComponent>();
    }

    auto Water::Sample( const core::float3 &position, abi::WaterSample &sample ) -> bool {
        const auto surface{ scene::SampleWater( ScriptContext::RequireCurrent(), position ) };

        if ( !surface ) {
            sample = {};
            return false;
        }

        ToAbi( surface->mPoint, sample.mPoint );
        ToAbi( surface->mNormal, sample.mNormal );
        ToAbi( surface->mFlow, sample.mFlow );
        sample.mFoam = surface->mFoam;
        return true;
    }

    auto Water::BlendTo( scene::Actor &self, const SeaState state, const core::f32 seconds ) -> void {
        static_assert( kSeaStateCount == 4, "scene::SeaState::GetPresets has the same states in the same order" );
        Change( self, scene::SeaState::GetPresets()[static_cast<core::usize>( state )], seconds );
    }

    auto Water::BlendToAsset( scene::Actor &self, const eastl::string_view path, const core::f32 seconds ) -> void {
        if ( const auto state{ scene::SeaState::Load( ProjectScripts::Resolve( path ) ) } ) {
            Change( self, *state, seconds );
        }
    }

    auto Water::GetWaveHeight( scene::Actor &self ) -> core::f32 {
        return RequireWater( self ).GetWaveHeight();
    }

    auto Water::GetWindSpeed( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mWindSpeed );
    }

    auto Water::SetWindSpeed( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mWindSpeed, value );
    }

    auto Water::GetWindDirection( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mWindDirection );
    }

    auto Water::SetWindDirection( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mWindDirection, value );
    }

    auto Water::GetSwellHeight( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mSwellHeight );
    }

    auto Water::SetSwellHeight( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mSwellHeight, value );
    }

    auto Water::GetSwellPeriod( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mSwellPeriod );
    }

    auto Water::SetSwellPeriod( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mSwellPeriod, value );
    }

    auto Water::GetSwellDirection( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mSwellDirection );
    }

    auto Water::SetSwellDirection( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mSwellDirection, value );
    }

    auto Water::GetChoppiness( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mChoppiness );
    }

    auto Water::SetChoppiness( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mChoppiness, value );
    }

    auto Water::GetSpray( scene::Actor &self ) -> core::f32 {
        return GetSetting( self, &FftSettings::mSpray );
    }

    auto Water::SetSpray( scene::Actor &self, const core::f32 value ) -> void {
        SetSetting( self, &FftSettings::mSpray, value );
    }

    auto Water::GetTimeScale( scene::Actor &self ) -> core::f32 {
        return RequireWater( self ).GetTimeScale();
    }

    auto Water::SetTimeScale( scene::Actor &self, const core::f32 value ) -> void {
        RequireWater( self ).SetTimeScale( value );
    }

    static auto RequireDryArea( scene::Actor &self ) -> scene::DryAreaComponent & {
        if ( !self.HasComponent<scene::DryAreaComponent>() ) {
            ThrowScriptError( "the actor has no DryArea" );
        }

        return self.GetComponent<scene::DryAreaComponent>();
    }

    auto DryArea::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::DryAreaComponent>();
    }

    auto DryArea::GetEnabled( scene::Actor &self ) -> bool {
        return RequireDryArea( self ).mEnabled;
    }

    auto DryArea::SetEnabled( scene::Actor &self, const bool value ) -> void {
        RequireDryArea( self ).mEnabled = value;
    }

    auto DryArea::GetHalfExtents( scene::Actor &self ) -> core::float3 {
        return RequireDryArea( self ).mHalfExtents;
    }

    auto DryArea::SetHalfExtents( scene::Actor &self, const core::float3 &value ) -> void {
        RequireDryArea( self ).mHalfExtents = glm::abs( value );
    }

    auto DryArea::GetFitsMesh( scene::Actor &self ) -> bool {
        return RequireDryArea( self ).mShape == scene::DryAreaShape::eMesh;
    }

    auto DryArea::SetFitsMesh( scene::Actor &self, const bool value ) -> void {
        RequireDryArea( self ).mShape = value ? scene::DryAreaShape::eMesh : scene::DryAreaShape::eBox;
    }
}// namespace mikoto::scripting::api
