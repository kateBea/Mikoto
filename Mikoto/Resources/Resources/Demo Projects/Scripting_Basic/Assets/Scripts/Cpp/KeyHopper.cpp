#include "KeyHopper.hh"

#include <algorithm>
#include <format>

using namespace mikoto::script;

static constexpr float kGravity{ 9.81f };
static constexpr Key kHopKey{ Key::eL };

auto KeyHopper::Start() -> void {
    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }

    mGround = GetTransform().GetLocalPosition();
}

auto KeyHopper::Update() -> void {
    const auto dt{ Time::GetDeltaTime() };
    const bool held{ Input::GetKey( kHopKey ) };

    // A hop starts on the ground while the key is held, then falls under gravity.
    if ( held && mHeight <= 0.0f ) {
        mVelocity = HopSpeed;
    }

    mVelocity -= kGravity * dt;
    mHeight = std::max( 0.0f, mHeight + mVelocity * dt );
    GetTransform().SetLocalPosition( mGround + kUp * mHeight );

    if ( mReadout ) {
        const auto mouse{ Input::GetMousePosition() };
        mReadout->SetValue( std::format( "C++: hold L\nL held: {}\nmouse: {:.0f}, {:.0f}\nleft button: {}", held ? "yes" : "no", mouse.mX, mouse.mY,
            Input::GetMouseButton( MouseButton::eLeft ) ? "down" : "up" ) );
    }
}
