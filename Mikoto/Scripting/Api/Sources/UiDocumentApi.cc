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

#include <filesystem>
#include <fstream>
#include <sstream>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Ui/RmlUiService.hh>
#include <Ui/UiDocumentSystem.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static auto RequireComponent( scene::Actor &self ) -> scene::UiDocumentComponent & {
        if ( !self.HasComponent<scene::UiDocumentComponent>() ) {
            ThrowScriptError( "the actor has no UiDocument" );
        }

        return self.GetComponent<scene::UiDocumentComponent>();
    }

    // The actor's open document, opened now if needed; null while it has no file or text.
    static auto FindDocument( scene::Actor &self ) -> ui::UiDocument * {
        ( void )RequireComponent( self );
        return ui::UiDocumentSystem::Resolve( ScriptContext::RequireCurrent(), self );
    }

    // Element and data calls on a document that is not open do nothing, and reads give empty values.
    template<typename Call>
    static auto WithDocument( scene::Actor &self, Call &&call ) -> void {
        if ( auto *document{ FindDocument( self ) } ) {
            call( *document );
        }
    }

    template<typename Call>
    static auto ReadDocument( scene::Actor &self, Call &&call ) {
        using Result = decltype( call( eastl::declval<ui::UiDocument &>() ) );
        auto *document{ FindDocument( self ) };
        return document ? call( *document ) : Result{};
    }

    static auto ToText( const Rml::Variant *value ) -> eastl::string {
        return value ? eastl::string{ value->Get<Rml::String>().c_str() } : eastl::string{};
    }

    static auto ToRmlString( const eastl::string_view text ) -> Rml::String {
        return Rml::String{ text.data(), text.size() };
    }

    auto UiDocument::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::UiDocumentComponent>();
    }

    auto UiDocument::GetPath( scene::Actor &self ) -> eastl::string {
        return RequireComponent( self ).mPath;
    }

    auto UiDocument::SetPath( scene::Actor &self, const eastl::string_view value ) -> void {
        RequireComponent( self ).mPath = eastl::string{ value };
        ( void )FindDocument( self );
    }

    auto UiDocument::GetVisible( scene::Actor &self ) -> bool {
        return RequireComponent( self ).mVisible;
    }

    auto UiDocument::SetVisible( scene::Actor &self, const bool value ) -> void {
        RequireComponent( self ).mVisible = value;
        ( void )FindDocument( self );
    }

    auto UiDocument::GetOrder( scene::Actor &self ) -> core::i32 {
        return RequireComponent( self ).mOrder;
    }

    auto UiDocument::SetOrder( scene::Actor &self, const core::i32 value ) -> void {
        RequireComponent( self ).mOrder = value;
        ( void )FindDocument( self );
    }

    auto UiDocument::GetIsLoaded( scene::Actor &self ) -> bool {
        const auto *document{ FindDocument( self ) };
        return document && document->IsLoaded();
    }

    auto UiDocument::LoadRml( scene::Actor &self, const eastl::string_view rml ) -> void {
        auto *service{ ui::RmlUiService::GetPtr() };

        if ( !service ) {
            return;
        }

        if ( auto *document{ FindDocument( self ) } ) {
            service->SetDocumentSource( document->GetId(), eastl::string{ rml } );
            return;
        }

        // No file: the text is the document.
        auto &world{ ScriptContext::RequireCurrent() };
        const auto &component{ RequireComponent( self ) };
        const auto &tag{ self.GetComponent<scene::TagComponent>() };
        const auto panel{ component.mSpace == scene::UiDocumentSpace::eWorld };

        ( void )service->OpenDocument( ui::UiDocumentDescription{
            .mSource = eastl::string{ rml },
            .mTarget = panel ? ui::GetPanelTarget( &world, tag.GetGuid() ) : world.GetScreen(),
            .mWorld = &world,
            .mOwner = tag.GetGuid(),
            .mOrder = component.mOrder,
            .mVisible = component.mVisible && tag.IsActive(),
        } );
    }

    auto UiDocument::SaveRml( scene::Actor &self, const eastl::string_view path ) -> bool {
        const auto *document{ FindDocument( self ) };

        if ( !document || path.empty() ) {
            return false;
        }

        const auto &description{ document->GetDescription() };
        eastl::string text{ description.mSource };

        if ( text.empty() && !description.mPath.empty() ) {
            std::ifstream source{ ProjectScripts::Resolve( eastl::string_view{ description.mPath } ).GetPathTyped<std::filesystem::path>(), std::ios::binary };
            std::ostringstream contents{};
            contents << source.rdbuf();
            text = contents.str().c_str();
        }

        std::ofstream file{ ProjectScripts::Resolve( path ).GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        file.write( text.data(), static_cast<std::streamsize>( text.size() ) );
        return static_cast<bool>( file );
    }

    auto UiDocument::Reload( scene::Actor &self ) -> void {
        auto *service{ ui::RmlUiService::GetPtr() };
        const auto *document{ FindDocument( self ) };

        if ( service && document ) {
            service->ReloadDocument( document->GetId() );
        }
    }

    auto UiDocument::HasElement( scene::Actor &self, const eastl::string_view id ) -> bool {
        return ReadDocument( self, [id]( ui::UiDocument &document ) { return document.Exists( id ); } );
    }

    auto UiDocument::SetText( scene::Actor &self, const eastl::string_view id, const eastl::string_view text ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.SetText( id, text ); } );
    }

    auto UiDocument::SetRml( scene::Actor &self, const eastl::string_view id, const eastl::string_view rml ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.SetRml( id, rml ); } );
    }

    auto UiDocument::AppendRml( scene::Actor &self, const eastl::string_view id, const eastl::string_view rml ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.AppendRml( id, rml ); } );
    }

    auto UiDocument::GetRml( scene::Actor &self, const eastl::string_view id ) -> eastl::string {
        return ReadDocument( self, [id]( ui::UiDocument &document ) { return document.GetRml( id ); } );
    }

    auto UiDocument::Remove( scene::Actor &self, const eastl::string_view id ) -> void {
        WithDocument( self, [id]( ui::UiDocument &document ) { document.Remove( id ); } );
    }

    auto UiDocument::SetClass( scene::Actor &self, const eastl::string_view id, const eastl::string_view name, const bool enabled ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.SetClass( id, name, enabled ); } );
    }

    auto UiDocument::HasClass( scene::Actor &self, const eastl::string_view id, const eastl::string_view name ) -> bool {
        return ReadDocument( self, [&]( ui::UiDocument &document ) { return document.HasClass( id, name ); } );
    }

    auto UiDocument::SetStyle( scene::Actor &self, const eastl::string_view id, const eastl::string_view property, const eastl::string_view value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.SetStyle( id, property, value ); } );
    }

    auto UiDocument::ClearStyle( scene::Actor &self, const eastl::string_view id, const eastl::string_view property ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.ClearStyle( id, property ); } );
    }

    auto UiDocument::SetAttribute( scene::Actor &self, const eastl::string_view id, const eastl::string_view name, const eastl::string_view value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.SetAttribute( id, name, value ); } );
    }

    auto UiDocument::GetAttribute( scene::Actor &self, const eastl::string_view id, const eastl::string_view name ) -> eastl::string {
        return ReadDocument( self, [&]( ui::UiDocument &document ) { return document.GetAttribute( id, name ); } );
    }

    auto UiDocument::GetValue( scene::Actor &self, const eastl::string_view id ) -> eastl::string {
        return ReadDocument( self, [id]( ui::UiDocument &document ) { return document.GetFormValue( id ); } );
    }

    auto UiDocument::SetValue( scene::Actor &self, const eastl::string_view id, const eastl::string_view value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.SetFormValue( id, value ); } );
    }

    auto UiDocument::Focus( scene::Actor &self, const eastl::string_view id ) -> void {
        WithDocument( self, [id]( ui::UiDocument &document ) { document.Focus( id ); } );
    }

    auto UiDocument::ScrollTo( scene::Actor &self, const eastl::string_view id ) -> void {
        WithDocument( self, [id]( ui::UiDocument &document ) { document.ScrollTo( id ); } );
    }

    auto UiDocument::WasClicked( scene::Actor &self, const eastl::string_view id ) -> bool {
        return ReadDocument( self, [id]( ui::UiDocument &document ) { return document.WasClicked( id ); } );
    }

    auto UiDocument::WasChanged( scene::Actor &self, const eastl::string_view id ) -> bool {
        return ReadDocument( self, [id]( ui::UiDocument &document ) { return document.WasChanged( id ); } );
    }

    auto UiDocument::WasSubmitted( scene::Actor &self, const eastl::string_view id ) -> bool {
        return ReadDocument( self, [id]( ui::UiDocument &document ) { return document.WasSubmitted( id ); } );
    }

    auto UiDocument::SetString( scene::Actor &self, const eastl::string_view name, const eastl::string_view value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetValue( name, Rml::Variant{ ToRmlString( value ) } ); } );
    }

    auto UiDocument::SetNumber( scene::Actor &self, const eastl::string_view name, const core::f64 value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetValue( name, Rml::Variant{ value } ); } );
    }

    auto UiDocument::SetBool( scene::Actor &self, const eastl::string_view name, const bool value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetValue( name, Rml::Variant{ value } ); } );
    }

    auto UiDocument::GetString( scene::Actor &self, const eastl::string_view name ) -> eastl::string {
        return ReadDocument( self, [name]( ui::UiDocument &document ) { return ToText( document.GetModel().GetValue( name ) ); } );
    }

    auto UiDocument::GetNumber( scene::Actor &self, const eastl::string_view name ) -> core::f64 {
        return ReadDocument( self, [name]( ui::UiDocument &document ) {
            const auto *value{ document.GetModel().GetValue( name ) };
            return value ? value->Get<core::f64>() : 0.0;
        } );
    }

    auto UiDocument::GetBool( scene::Actor &self, const eastl::string_view name ) -> bool {
        return ReadDocument( self, [name]( ui::UiDocument &document ) {
            const auto *value{ document.GetModel().GetValue( name ) };
            return value && value->Get<bool>();
        } );
    }

    auto UiDocument::SetListCount( scene::Actor &self, const eastl::string_view list, const core::u32 count ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetListCount( list, count ); } );
    }

    auto UiDocument::GetListCount( scene::Actor &self, const eastl::string_view list ) -> core::u32 {
        return ReadDocument( self, [list]( ui::UiDocument &document ) { return document.GetModel().GetListCount( list ); } );
    }

    auto UiDocument::SetListString( scene::Actor &self, const eastl::string_view list, const core::u32 index, const eastl::string_view field, const eastl::string_view value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetListValue( list, index, field, Rml::Variant{ ToRmlString( value ) } ); } );
    }

    auto UiDocument::SetListNumber( scene::Actor &self, const eastl::string_view list, const core::u32 index, const eastl::string_view field, const core::f64 value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetListValue( list, index, field, Rml::Variant{ value } ); } );
    }

    auto UiDocument::SetListBool( scene::Actor &self, const eastl::string_view list, const core::u32 index, const eastl::string_view field, const bool value ) -> void {
        WithDocument( self, [&]( ui::UiDocument &document ) { document.GetModel().SetListValue( list, index, field, Rml::Variant{ value } ); } );
    }

    auto UiDocument::TakeEvent( scene::Actor &self, const eastl::string_view name ) -> bool {
        return ReadDocument( self, [name]( ui::UiDocument &document ) { return document.GetModel().TakeEvent( name ); } );
    }

    auto UiDocument::GetEventArgument( scene::Actor &self ) -> eastl::string {
        return ReadDocument( self, []( ui::UiDocument &document ) { return document.GetModel().GetEventArgument(); } );
    }

}// namespace mikoto::scripting::api
