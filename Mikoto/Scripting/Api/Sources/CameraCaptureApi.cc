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
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Components/TextureCapture.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

// CameraCapture ( scene::TextureRenderComponent ). Brightness and the look edit the screen's runtime
// override, so a script never rewrites the shared video material.

namespace mikoto::scripting::api {

    // The brightest screen scripts can set, as for VideoPlayer.
    static constexpr core::f32 kMaxBrightnessNits{ 100000.0f };

    static auto RequireCapture( scene::Actor &self ) -> scene::TextureRenderComponent & {
        if ( !self.HasComponent<scene::TextureRenderComponent>() ) {
            ThrowScriptError( "the actor has no CameraCapture" );
        }

        return self.GetComponent<scene::TextureRenderComponent>();
    }

    // The screen's material, made here when a script asks before the first view.
    static auto RequireMaterial( scene::Actor &self ) -> scene::ScreenMaterial & {
        const auto &capture{ RequireCapture( self ) };
        auto &material{ self.GetOrEmplace<scene::TextureCapture>().GetMaterial() };
        material.Follow( capture.GetMaterialAsset() );
        return material;
    }

    auto CameraCapture::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::TextureRenderComponent>();
    }

    auto CameraCapture::GetCamera( scene::Actor &self ) -> scene::Actor * {
        const auto camera{ RequireCapture( self ).GetCameraEntityID() };
        return camera != 0 ? ScriptContext::RequireCurrent().FindByID( camera ) : nullptr;
    }

    auto CameraCapture::SetCamera( scene::Actor &self, scene::Actor *value ) -> void {
        if ( value && !value->HasComponent<scene::CameraComponent>() ) {
            ThrowScriptError( "a CameraCapture shows an actor with a Camera" );
        }

        RequireCapture( self ).SetCameraEntityID( value ? static_cast<core::u64>( value->GetComponent<scene::TagComponent>().GetGuid() ) : 0 );
    }

    auto CameraCapture::GetFrameRate( scene::Actor &self ) -> core::i32 {
        return static_cast<core::i32>( RequireCapture( self ).GetFrameRate() );
    }

    auto CameraCapture::SetFrameRate( scene::Actor &self, core::i32 value ) -> void {
        RequireCapture( self ).SetFrameRate( static_cast<core::u32>( glm::max( value, 1 ) ) );
    }

    auto CameraCapture::GetPathTraced( scene::Actor &self ) -> bool {
        return RequireCapture( self ).GetRenderPath() == scene::TextureRenderPath::ePathTracing;
    }

    auto CameraCapture::SetPathTraced( scene::Actor &self, bool value ) -> void {
        RequireCapture( self ).SetRenderPath( value ? scene::TextureRenderPath::ePathTracing : scene::TextureRenderPath::eRasterization );
    }

    auto CameraCapture::GetMaterial( scene::Actor &self ) -> eastl::string {
        const auto &asset{ RequireCapture( self ).GetMaterialAsset() };
        return asset.IsEmpty() ? eastl::string{} : ProjectScripts::MakeRelative( asset );
    }

    auto CameraCapture::SetMaterial( scene::Actor &self, eastl::string_view value ) -> void {
        RequireCapture( self ).SetMaterialAsset( value.empty() ? filesystem::Path{} : ProjectScripts::Resolve( value ) );
    }

    auto CameraCapture::GetBrightness( scene::Actor &self ) -> core::f32 {
        return RequireMaterial( self ).GetSettings().mLuminance;
    }

    auto CameraCapture::SetBrightness( scene::Actor &self, core::f32 value ) -> void {
        RequireMaterial( self ).Edit().mLuminance = glm::clamp( value, 0.0f, kMaxBrightnessNits );
    }

    auto CameraCapture::GetSaturation( scene::Actor &self ) -> core::f32 {
        return RequireMaterial( self ).GetSettings().mSaturation;
    }

    auto CameraCapture::SetSaturation( scene::Actor &self, core::f32 value ) -> void {
        RequireMaterial( self ).Edit().mSaturation = glm::max( value, 0.0f );
    }

    auto CameraCapture::GetTint( scene::Actor &self ) -> core::float4 {
        return core::float4{ RequireMaterial( self ).GetSettings().mTint, 1.0f };
    }

    auto CameraCapture::SetTint( scene::Actor &self, const core::float4 &value ) -> void {
        RequireMaterial( self ).Edit().mTint = glm::max( core::float3{ value }, core::float3{ 0.0f } );
    }

    // The script enum lists the looks in the engine's order.
    auto CameraCapture::GetLook( scene::Actor &self ) -> VideoDisplayLook {
        return static_cast<VideoDisplayLook>( RequireMaterial( self ).GetSettings().mLook );
    }

    auto CameraCapture::SetLook( scene::Actor &self, VideoDisplayLook value ) -> void {
        RequireMaterial( self ).Edit().mLook = static_cast<material::VideoDisplayLook>( value );
    }

    auto CameraCapture::ResetMaterial( scene::Actor &self ) -> void {
        RequireMaterial( self ).ClearOverride();
    }
}// namespace mikoto::scripting::api
