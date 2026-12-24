#include "TimeControl.hh"

#include <format>

using namespace mikoto::script;

static constexpr Key kToggleKey{ Key::eU };

// The readout's window: one real second.
static constexpr float kWindowSeconds{ 1.0f };

auto TimeControl::Start() -> void {
    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }
}

auto TimeControl::FixedUpdate() -> void {
    ++mFixedSteps;
}

auto TimeControl::Update() -> void {
    if ( Input::GetKeyDown( kToggleKey ) ) {
        // The time scale is the game's, not this behaviour's: the other languages see it too.
        Time::SetTimeScale( Time::GetTimeScale() < 1.0f ? 1.0f : Scale );
    }

    mWindow += Time::GetUnscaledDeltaTime();

    if ( mWindow >= kWindowSeconds ) {
        mFixedPerSecond = mFixedSteps;
        mFixedSteps = 0;
        mWindow -= kWindowSeconds;
    }

    if ( mReadout ) {
        mReadout->SetValue( std::format( "C++  ( U )\nTimeScale {:.2f}\nElapsed {:.1f} s\nUnscaled {:.1f} s\nFixedUpdate {} per real s", Time::GetTimeScale(),
            Time::GetElapsed(), Time::GetUnscaledElapsed(), mFixedPerSecond ) );
    }
}
