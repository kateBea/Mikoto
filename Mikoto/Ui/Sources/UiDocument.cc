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

#include <fmt/format.h>

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementForm.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/StringUtilities.h>

#include <Core/Profiler.hh>

#include <Ui/UiDocument.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    static auto ToRml( const eastl::string_view text ) -> Rml::String {
        return Rml::String{ text.data(), text.size() };
    }

    static auto ToEastl( const Rml::String &text ) -> eastl::string {
        return eastl::string{ text.data(), text.size() };
    }

    // Enter in a text field sends its form, as in a browser. RmlUi itself only marks the change with it.
    static auto SubmitOnEnter( Rml::Event &event ) -> void {
        if ( event.GetId() != Rml::EventId::Change || !event.GetParameter<bool>( "linebreak", false ) ) {
            return;
        }

        for ( auto *element{ event.GetTargetElement() }; element; element = element->GetParentNode() ) {
            if ( auto *form{ rmlui_dynamic_cast<Rml::ElementForm *>( element ) } ) {
                form->Submit();
                return;
            }
        }
    }

    UiDocument::UiDocument( const UiDocumentId id, UiDocumentDescription description )
        : mId{ id }, mDescription{ eastl::move( description ) } {
    }

    UiDocument::~UiDocument() {
        Detach();
    }

    auto UiDocument::Attach( Rml::ElementDocument *document ) -> void {
        Detach();
        mDocument = document;

        if ( !mDocument ) {
            return;
        }

        mDocument->AddEventListener( Rml::EventId::Click, this );
        mDocument->AddEventListener( Rml::EventId::Change, this );
        mDocument->AddEventListener( Rml::EventId::Submit, this );

        SetOrder( mDescription.mOrder );
        ApplyVisibility( mWorldShown );
    }

    auto UiDocument::Detach() -> void {
        if ( !mDocument ) {
            return;
        }

        mDocument->RemoveEventListener( Rml::EventId::Click, this );
        mDocument->RemoveEventListener( Rml::EventId::Change, this );
        mDocument->RemoveEventListener( Rml::EventId::Submit, this );
        mDocument = nullptr;
        mEvents.clear();
    }

    auto UiDocument::ApplyVisibility( const bool worldShown ) -> void {
        mWorldShown = worldShown;

        if ( !mDocument ) {
            return;
        }

        const auto shown{ mDescription.mVisible && mWorldShown };

        if ( shown && !mDocument->IsVisible() ) {
            mDocument->Show();
        }
        else if ( !shown && mDocument->IsVisible() ) {
            mDocument->Hide();
        }
    }

    auto UiDocument::SetVisible( const bool visible ) -> void {
        mDescription.mVisible = visible;
        ApplyVisibility( mWorldShown );
    }

    auto UiDocument::SetOrder( const i32 order ) -> void {
        mDescription.mOrder = order;

        if ( mDocument ) {
            mDocument->SetProperty( "z-index", fmt::format( "{}", order ) );
        }
    }

    auto UiDocument::Find( const eastl::string_view id ) const -> Rml::Element * {
        return mDocument && !id.empty() ? mDocument->GetElementById( ToRml( id ) ) : nullptr;
    }

    auto UiDocument::Exists( const eastl::string_view id ) const -> bool {
        return Find( id ) != nullptr;
    }

    auto UiDocument::SetText( const eastl::string_view id, const eastl::string_view text ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->SetInnerRML( Rml::StringUtilities::EncodeRml( ToRml( text ) ) );
        }
    }

    auto UiDocument::SetRml( const eastl::string_view id, const eastl::string_view rml ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->SetInnerRML( ToRml( rml ) );
        }
    }

    // Rebuilds the element's children: appended markup keeps the RML of what was there, not
    // state such as a scroll position or typed text inside it.
    auto UiDocument::AppendRml( const eastl::string_view id, const eastl::string_view rml ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->SetInnerRML( element->GetInnerRML() + ToRml( rml ) );
        }
    }

    auto UiDocument::GetRml( const eastl::string_view id ) const -> eastl::string {
        const auto *element{ Find( id ) };
        return element ? ToEastl( element->GetInnerRML() ) : eastl::string{};
    }

    auto UiDocument::Remove( const eastl::string_view id ) -> void {
        auto *element{ Find( id ) };

        if ( element && element->GetParentNode() ) {
            element->GetParentNode()->RemoveChild( element );
        }
    }

    auto UiDocument::SetClass( const eastl::string_view id, const eastl::string_view name, const bool enabled ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->SetClass( ToRml( name ), enabled );
        }
    }

    auto UiDocument::HasClass( const eastl::string_view id, const eastl::string_view name ) const -> bool {
        const auto *element{ Find( id ) };
        return element && element->IsClassSet( ToRml( name ) );
    }

    auto UiDocument::SetStyle( const eastl::string_view id, const eastl::string_view property, const eastl::string_view value ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->SetProperty( ToRml( property ), ToRml( value ) );
        }
    }

    auto UiDocument::ClearStyle( const eastl::string_view id, const eastl::string_view property ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->RemoveProperty( ToRml( property ) );
        }
    }

    auto UiDocument::SetAttribute( const eastl::string_view id, const eastl::string_view name, const eastl::string_view value ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->SetAttribute( ToRml( name ), ToRml( value ) );
        }
    }

    auto UiDocument::GetAttribute( const eastl::string_view id, const eastl::string_view name ) const -> eastl::string {
        const auto *element{ Find( id ) };
        return element ? ToEastl( element->GetAttribute<Rml::String>( ToRml( name ), Rml::String{} ) ) : eastl::string{};
    }

    auto UiDocument::GetFormValue( const eastl::string_view id ) const -> eastl::string {
        const auto *control{ dynamic_cast<const Rml::ElementFormControl *>( Find( id ) ) };
        return control ? ToEastl( control->GetValue() ) : eastl::string{};
    }

    auto UiDocument::SetFormValue( const eastl::string_view id, const eastl::string_view value ) -> void {
        if ( auto *control{ dynamic_cast<Rml::ElementFormControl *>( Find( id ) ) } ) {
            control->SetValue( ToRml( value ) );
        }
    }

    auto UiDocument::Focus( const eastl::string_view id ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->Focus( true );
        }
    }

    auto UiDocument::ScrollTo( const eastl::string_view id ) -> void {
        if ( auto *element{ Find( id ) } ) {
            element->ScrollIntoView( true );
        }
    }

    auto UiDocument::HasEvent( const eastl::string_view id, const EventKind kind ) const -> bool {
        return eastl::any_of( mEvents.begin(), mEvents.end(), [id, kind]( const RecordedEvent &event ) {
            return event.mKind == kind && eastl::string_view{ event.mElement } == id;
        } );
    }

    auto UiDocument::WasClicked( const eastl::string_view id ) const -> bool {
        return HasEvent( id, EventKind::eClick );
    }

    auto UiDocument::FindClicked() const -> eastl::string_view {
        const auto found{ eastl::find_if( mEvents.begin(), mEvents.end(), []( const RecordedEvent &event ) { return event.mKind == EventKind::eClick; } ) };
        return found != mEvents.end() ? eastl::string_view{ found->mElement } : eastl::string_view{};
    }

    auto UiDocument::WasChanged( const eastl::string_view id ) const -> bool {
        return HasEvent( id, EventKind::eChange );
    }

    auto UiDocument::WasSubmitted( const eastl::string_view id ) const -> bool {
        return HasEvent( id, EventKind::eSubmit );
    }

    auto UiDocument::GetDocumentRml() const -> eastl::string {
        return mDocument ? ToEastl( mDocument->GetInnerRML() ) : eastl::string{};
    }

    // The element an event targets and every parent of it with an id record it, so a click on a
    // button's label counts for the button and the panel around it.
    auto UiDocument::ProcessEvent( Rml::Event &event ) -> void {
        SubmitOnEnter( event );
        EventKind kind{};

        switch ( event.GetId() ) {
            case Rml::EventId::Click:
                kind = EventKind::eClick;
                break;

            case Rml::EventId::Change:
                kind = EventKind::eChange;
                break;

            case Rml::EventId::Submit:
                kind = EventKind::eSubmit;
                break;

            default:
                return;
        }

        for ( auto *element{ event.GetTargetElement() }; element && element != mDocument; element = element->GetParentNode() ) {
            const auto &id{ element->GetId() };

            if ( !id.empty() && !HasEvent( eastl::string_view{ id.data(), id.size() }, kind ) ) {
                mEvents.push_back( RecordedEvent{ .mElement = ToEastl( id ), .mKind = kind } );
            }
        }
    }

}// namespace mikoto::ui
