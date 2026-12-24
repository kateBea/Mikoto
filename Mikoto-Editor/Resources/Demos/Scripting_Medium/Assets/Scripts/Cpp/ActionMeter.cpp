#include "ActionMeter.hh"

#include <algorithm>
#include <format>

using namespace mikoto::script;

static constexpr float kJumpHeight{ 0.25f };
static constexpr float kJumpDecay{ 4.0f };

auto ActionMeter::Start() -> void {
    mCentre = GetTransform().GetLocalPosition();

    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }
}

auto ActionMeter::Update() -> void {
    const auto horizontal{ Input::GetAxis( "Horizontal" ) };
    const auto vertical{ Input::GetAxis( "Vertical" ) };

    if ( Input::GetActionDown( "Jump" ) ) {
        mJump = 1.0f;
    }

    mJump = std::max( 0.0f, mJump - kJumpDecay * Time::GetDeltaTime() );
    GetTransform().SetLocalPosition( mCentre + Vector3{ horizontal * Reach, mJump * kJumpHeight, -vertical * Reach } );

    if ( mReadout ) {
        mReadout->SetValue( std::format( "C++\nHorizontal {:+.2f}\nVertical {:+.2f}\nJump {}", horizontal, vertical, Input::GetAction( "Jump" ) ? "held" : "-" ) );
    }
}
