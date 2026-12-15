#include "Countdown.hh"

#include <format>

using namespace mikoto::script;

static constexpr float kStepSeconds{ 1.0f };

auto Countdown::Start() -> void {
    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }

    Show( "C++: press G" );
}

auto Countdown::Update() -> void {
    if ( !Input::GetKeyDown( Key::eG ) ) {
        return;
    }

    if ( mRoutine ) {
        StopCoroutine( *mRoutine );
    }

    mRoutine = StartCoroutine( *this, Run() );
}

auto Countdown::Run() -> Coroutine {
    for ( auto count{ From }; count > 0; --count ) {
        Show( std::format( "C++: {}", count ) );
        co_await WaitForSeconds{ kStepSeconds };
    }

    Show( "C++: Go!\nhold H" );
    co_await WaitUntil{ [] { return Input::GetKey( Key::eH ); } };
    Show( "C++: done\n( co_await )" );
}

auto Countdown::Show( const std::string &text ) -> void {
    if ( mReadout ) {
        mReadout->SetValue( text );
    }
}
