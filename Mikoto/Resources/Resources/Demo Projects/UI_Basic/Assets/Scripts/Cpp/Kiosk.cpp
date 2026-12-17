#include "Kiosk.hh"

#include <cmath>
#include <format>

using namespace mikoto::script;

auto Kiosk::Start() -> void {
    mUi = GetActor().GetComponent<UiDocument>();

    if ( mUi ) {
        mUi->SetString( "language", "C++" );
    }
}

auto Kiosk::Update() -> void {
    if ( !mUi ) {
        return;
    }

    if ( mUi->WasClicked( "add" ) ) {
        ++mClicks;
        mUi->SetNumber( "clicks", mClicks );
        mUi->SetClass( "add", "hot", mClicks >= kHotClicks );
    }

    // Reset is a data event ( data-event-click="reset()" ): queued until taken.
    while ( mUi->TakeEvent( "reset" ) ) {
        mClicks = 0;
        mUi->SetNumber( "clicks", 0 );
        mUi->SetClass( "add", "hot", false );
        mUi->SetText( "status", "Reset by a data event." );
    }

    if ( mUi->WasClicked( "greet" ) ) {
        const auto name{ mUi->GetValue( "name" ) };
        mUi->SetText( "status", name.empty() ? std::string{ "Type a name first." } : std::format( "Hello, {}, from C++!", name ) );
    }

    // The bar fills and empties: a bound value, set every frame.
    mUi->SetNumber( "charge", 0.5 + 0.5 * std::sin( Time::GetElapsed() ) );
}
