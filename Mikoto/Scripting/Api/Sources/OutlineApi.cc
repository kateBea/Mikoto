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
#include <Scene/Components/OutlineComponent.hh>

#include <Scripting/Api/ScriptContext.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto RequireOutline( scene::Actor &self ) -> scene::OutlineComponent & {
        if ( !self.HasComponent<scene::OutlineComponent>() ) {
            ThrowScriptError( "the actor has no Outline" );
        }

        return self.GetComponent<scene::OutlineComponent>();
    }

    auto Outline::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::OutlineComponent>();
    }

    auto Outline::GetEnabled( scene::Actor &self ) -> bool {
        return RequireOutline( self ).mEnabled;
    }

    auto Outline::SetEnabled( scene::Actor &self, bool value ) -> void {
        RequireOutline( self ).mEnabled = value;
    }

    auto Outline::GetColor( scene::Actor &self ) -> core::float4 {
        return RequireOutline( self ).mColor;
    }

    auto Outline::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        auto &outline{ RequireOutline( self ) };
        outline.mColor = value;
        outline.Sanitize();
    }

    auto Outline::GetWidth( scene::Actor &self ) -> core::f32 {
        return RequireOutline( self ).mWidth;
    }

    auto Outline::SetWidth( scene::Actor &self, core::f32 value ) -> void {
        auto &outline{ RequireOutline( self ) };
        outline.mWidth = value;
        outline.Sanitize();
    }

    auto Outline::GetFade( scene::Actor &self ) -> core::f32 {
        return RequireOutline( self ).mFade;
    }

    auto Outline::SetFade( scene::Actor &self, core::f32 value ) -> void {
        auto &outline{ RequireOutline( self ) };
        outline.mFade = value;
        outline.Sanitize();
    }

    auto Outline::GetBehindObjects( scene::Actor &self ) -> core::f32 {
        return RequireOutline( self ).mBehindObjects;
    }

    auto Outline::SetBehindObjects( scene::Actor &self, core::f32 value ) -> void {
        auto &outline{ RequireOutline( self ) };
        outline.mBehindObjects = value;
        outline.Sanitize();
    }

    auto Outline::GetGroup( scene::Actor &self ) -> core::u32 {
        return RequireOutline( self ).mGroup;
    }

    auto Outline::SetGroup( scene::Actor &self, core::u32 value ) -> void {
        RequireOutline( self ).mGroup = value;
    }
}// namespace mikoto::scripting::api
