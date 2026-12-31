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

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Game/GameSettings.hh>

#include "ScriptApiImplementation.g.hh"

// GameSettings: the script side of scripting::GameSettings. The API's enums list
// their values in the engine's order, so they convert by value.

namespace mikoto::scripting::api {

    using Settings = scripting::GameSettings;

    // Changes one value of the settings.
    template<typename Change>
    static auto Edit( Change &&change ) -> void {
        auto values{ Settings::Get() };
        change( values );
        Settings::Set( values );
    }

    // Changes one quality value: the preset becomes Custom, as in a settings menu.
    template<typename Change>
    static auto EditQuality( Change &&change ) -> void {
        Edit( [&]( GameSettingsValues &values ) {
            change( values );
            values.mPreset = renderer::RenderQuality::eCustom;
        } );
    }

    template<typename To, typename From>
    static auto Convert( From value ) -> To {
        return static_cast<To>( static_cast<core::u32>( value ) );
    }

    static auto RequireResolution( core::i32 index ) -> const GameResolution & {
        const auto resolutions{ Settings::GetResolutions() };

        if ( index < 0 || static_cast<core::usize>( index ) >= resolutions.size() ) {
            ThrowScriptError( "the resolution index is out of range ( ResolutionCount )" );
        }

        return resolutions[static_cast<core::usize>( index )];
    }

    auto GameSettings::GetWindowMode() -> WindowMode {
        return Convert<WindowMode>( Settings::Get().mWindowMode );
    }

    auto GameSettings::SetWindowMode( WindowMode value ) -> void {
        Edit( [&]( GameSettingsValues &values ) { values.mWindowMode = Convert<GameWindowMode>( value ); } );
    }

    auto GameSettings::GetWidth() -> core::i32 {
        return Settings::Get().mWidth;
    }

    auto GameSettings::GetHeight() -> core::i32 {
        return Settings::Get().mHeight;
    }

    auto GameSettings::SetResolution( core::i32 width, core::i32 height ) -> void {
        Edit( [&]( GameSettingsValues &values ) {
            values.mWidth = width;
            values.mHeight = height;
        } );
    }

    auto GameSettings::GetResolutionCount() -> core::i32 {
        return static_cast<core::i32>( Settings::GetResolutions().size() );
    }

    auto GameSettings::GetResolutionWidth( core::i32 index ) -> core::i32 {
        return RequireResolution( index ).mWidth;
    }

    auto GameSettings::GetResolutionHeight( core::i32 index ) -> core::i32 {
        return RequireResolution( index ).mHeight;
    }

    auto GameSettings::GetVSync() -> bool {
        return Settings::Get().mVSync;
    }

    auto GameSettings::SetVSync( bool value ) -> void {
        Edit( [&]( GameSettingsValues &values ) { values.mVSync = value; } );
    }

    auto GameSettings::GetFrameCap() -> core::i32 {
        return Settings::Get().mFrameCap;
    }

    auto GameSettings::SetFrameCap( core::i32 value ) -> void {
        Edit( [&]( GameSettingsValues &values ) { values.mFrameCap = value; } );
    }

    auto GameSettings::GetQualityPreset() -> QualityPreset {
        return Convert<QualityPreset>( Settings::Get().mPreset );
    }

    auto GameSettings::SetQualityPreset( QualityPreset value ) -> void {
        Settings::Set( Settings::WithPreset( Settings::Get(), Convert<renderer::RenderQuality>( value ) ) );
    }

    auto GameSettings::GetShadowQuality() -> ShadowQuality {
        return Convert<ShadowQuality>( Settings::Get().mShadowQuality );
    }

    auto GameSettings::SetShadowQuality( ShadowQuality value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mShadowQuality = Convert<GameShadowQuality>( value ); } );
    }

    auto GameSettings::GetShadows() -> bool {
        return Settings::Get().mShadows;
    }

    auto GameSettings::SetShadows( bool value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mShadows = value; } );
    }

    auto GameSettings::GetAmbientOcclusion() -> bool {
        return Settings::Get().mAmbientOcclusion;
    }

    auto GameSettings::SetAmbientOcclusion( bool value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mAmbientOcclusion = value; } );
    }

    auto GameSettings::GetAntiAliasing() -> AntiAliasing {
        return Convert<AntiAliasing>( Settings::Get().mAntiAliasing );
    }

    auto GameSettings::SetAntiAliasing( AntiAliasing value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mAntiAliasing = Convert<GameAntiAliasing>( value ); } );
    }

    auto GameSettings::GetRenderResolution() -> RenderResolution {
        return Convert<RenderResolution>( Settings::Get().mRenderResolution );
    }

    auto GameSettings::SetRenderResolution( RenderResolution value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mRenderResolution = Convert<GameRenderResolution>( value ); } );
    }

    auto GameSettings::GetBloom() -> bool {
        return Settings::Get().mBloom;
    }

    auto GameSettings::SetBloom( bool value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mBloom = value; } );
    }

    auto GameSettings::GetGpuOverlay() -> GpuOverlayDetail {
        return Convert<GpuOverlayDetail>( Settings::Get().mGpuOverlay );
    }

    auto GameSettings::SetGpuOverlay( GpuOverlayDetail value ) -> void {
        Edit( [&]( GameSettingsValues &values ) { values.mGpuOverlay = Convert<GameGpuOverlay>( value ); } );
    }

    auto GameSettings::GetRayTracedShadows() -> bool {
        return Settings::Get().mRayTracedShadows;
    }

    auto GameSettings::SetRayTracedShadows( bool value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mRayTracedShadows = value && Settings::IsRayTracingSupported(); } );
    }

    auto GameSettings::GetIndirectLightQuality() -> IndirectLightQuality {
        return Convert<IndirectLightQuality>( Settings::Get().mIndirectLightQuality );
    }

    auto GameSettings::SetIndirectLightQuality( IndirectLightQuality value ) -> void {
        EditQuality( [&]( GameSettingsValues &values ) { values.mIndirectLightQuality = Convert<GameIndirectLightQuality>( value ); } );
    }

    auto GameSettings::GetIsRayTracingSupported() -> bool {
        return Settings::IsRayTracingSupported();
    }

    auto GameSettings::GetMasterVolume() -> core::f32 {
        return Settings::Get().mMasterVolume;
    }

    auto GameSettings::SetMasterVolume( core::f32 value ) -> void {
        Edit( [&]( GameSettingsValues &values ) { values.mMasterVolume = value; } );
    }

    auto GameSettings::GetVolume( eastl::string_view name ) -> core::f32 {
        const auto &volumes{ Settings::Get().mVolumes };
        const auto found{ eastl::find_if( volumes.begin(), volumes.end(), [&]( const GameVolume &volume ) { return volume.mName == name; } ) };
        return found != volumes.end() ? found->mValue : 1.0f;
    }

    auto GameSettings::SetVolume( eastl::string_view name, core::f32 value ) -> void {
        if ( name.empty() ) {
            ThrowScriptError( "the volume needs a name" );
        }

        Edit( [&]( GameSettingsValues &values ) {
            auto found{ eastl::find_if( values.mVolumes.begin(), values.mVolumes.end(), [&]( const GameVolume &volume ) { return volume.mName == name; } ) };

            if ( found == values.mVolumes.end() ) {
                values.mVolumes.push_back( { .mName = eastl::string{ name }, .mValue = value } );
            }
            else {
                found->mValue = value;
            }
        } );
    }

    auto GameSettings::Save() -> bool {
        return Settings::Save();
    }

    auto GameSettings::Load() -> void {
        Settings::Load();
    }

    auto GameSettings::ResetToDefaults() -> void {
        Settings::Set( Settings::GetDefaults() );
    }

}// namespace mikoto::scripting::api
