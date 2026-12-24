#include "HotReload.hh"

#include <format>

using namespace mikoto::script;

// Change this colour and save during Play.
static constexpr Color kGlow{ 0.07f, 0.37f, 0.32f, 1.0f };

auto HotReload::Start() -> void {
    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }

    mRenderer = GetActor().GetComponent<Renderer>();
}

auto HotReload::Update() -> void {
    mSecond += Time::GetDeltaTime();

    if ( mSecond >= 1.0f ) {
        mSecond -= 1.0f;
        ++Count;
    }

    if ( mRenderer ) {
        mRenderer->SetEmissionColor( kGlow );
    }

    if ( mReadout ) {
        mReadout->SetValue( std::format( "C++: {}\ncount {}", Message, Count ) );
    }
}
