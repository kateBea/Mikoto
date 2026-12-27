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


#include <algorithm>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Game/GameRendering.hh>

#include "ScriptApiImplementation.g.hh"

// Rendering: the script side of scripting::GameRendering. The API's enums list their values in the engine's order, so they
// convert by value.

namespace mikoto::scripting::api {

    template<typename To, typename From>
    static auto Convert( From value ) -> To {
        return static_cast<To>( static_cast<core::u32>( value ) );
    }

    template<typename Value>
    static auto Change( Value GameRenderingValues::*member, const Value value ) -> void {
        auto values{ GameRendering::Get() };
        values.*member = value;
        GameRendering::Set( values );
    }

    auto Rendering::GetPathTracing() -> bool {
        return GameRendering::Get().mPathTracing;
    }

    auto Rendering::SetPathTracing( bool value ) -> void {
        Change( &GameRenderingValues::mPathTracing, value );
    }

    auto Rendering::GetDeferredShading() -> bool {
        return GameRendering::Get().mDeferredShading;
    }

    auto Rendering::SetDeferredShading( bool value ) -> void {
        Change( &GameRenderingValues::mDeferredShading, value );
    }

    auto Rendering::GetVirtualGeometry() -> bool {
        return GameRendering::Get().mVirtualGeometry;
    }

    auto Rendering::SetVirtualGeometry( bool value ) -> void {
        Change( &GameRenderingValues::mVirtualGeometry, value );
    }

    auto Rendering::GetLevelOfDetailError() -> core::f32 {
        return GameRendering::Get().mLodError;
    }

    auto Rendering::SetLevelOfDetailError( core::f32 value ) -> void {
        Change( &GameRenderingValues::mLodError, std::max( value, 0.0f ) );
    }

    auto Rendering::GetVirtualShadowMaps() -> bool {
        return GameRendering::Get().mVirtualShadowMaps;
    }

    auto Rendering::SetVirtualShadowMaps( bool value ) -> void {
        Change( &GameRenderingValues::mVirtualShadowMaps, value );
    }

    auto Rendering::GetContactShadows() -> bool {
        return GameRendering::Get().mContactShadows;
    }

    auto Rendering::SetContactShadows( bool value ) -> void {
        Change( &GameRenderingValues::mContactShadows, value );
    }

    auto Rendering::GetSampledLamps() -> bool {
        return GameRendering::Get().mSampledLamps;
    }

    auto Rendering::SetSampledLamps( bool value ) -> void {
        Change( &GameRenderingValues::mSampledLamps, value );
    }

    auto Rendering::GetRayTracedReflections() -> bool {
        return GameRendering::Get().mRayTracedReflections;
    }

    auto Rendering::SetRayTracedReflections( bool value ) -> void {
        Change( &GameRenderingValues::mRayTracedReflections, value );
    }

    auto Rendering::GetIndirectLight() -> IndirectLight {
        return Convert<IndirectLight>( GameRendering::Get().mIndirectLight );
    }

    auto Rendering::SetIndirectLight( IndirectLight value ) -> void {
        Change( &GameRenderingValues::mIndirectLight, Convert<GameIndirectLight>( value ) );
    }

    auto Rendering::GetFogQuality() -> FogQuality {
        return Convert<FogQuality>( GameRendering::Get().mFogQuality );
    }

    auto Rendering::SetFogQuality( FogQuality value ) -> void {
        Change( &GameRenderingValues::mFogQuality, Convert<GameFogQuality>( value ) );
    }

    auto Rendering::GetPathSamples() -> core::i32 {
        return GameRendering::Get().mPathSamples;
    }

    auto Rendering::SetPathSamples( core::i32 value ) -> void {
        Change( &GameRenderingValues::mPathSamples, std::max( value, 1 ) );
    }

    auto Rendering::GetDenoiser() -> Denoiser {
        return Convert<Denoiser>( GameRendering::Get().mDenoiser );
    }

    auto Rendering::SetDenoiser( Denoiser value ) -> void {
        Change( &GameRenderingValues::mDenoiser, Convert<GameDenoiser>( value ) );
    }

    auto Rendering::GetTemporalQuality() -> TemporalQuality {
        return Convert<TemporalQuality>( GameRendering::Get().mTemporalQuality );
    }

    auto Rendering::SetTemporalQuality( TemporalQuality value ) -> void {
        Change( &GameRenderingValues::mTemporalQuality, Convert<GameTemporalQuality>( value ) );
    }

    auto Rendering::GetMotionBlur() -> core::f32 {
        return GameRendering::Get().mMotionBlur;
    }

    auto Rendering::SetMotionBlur( core::f32 value ) -> void {
        Change( &GameRenderingValues::mMotionBlur, std::max( value, 0.0f ) );
    }

    auto Rendering::GetView() -> RenderView {
        return Convert<RenderView>( GameRendering::Get().mView );
    }

    auto Rendering::SetView( RenderView value ) -> void {
        Change( &GameRenderingValues::mView, Convert<GameRenderView>( value ) );
    }

    auto Rendering::Reset() -> void {
        GameRendering::Reset();
    }

}// namespace mikoto::scripting::api
