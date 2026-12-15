#include "Bouncer.hh"

#include <algorithm>
#include <format>

using namespace mikoto::script;

// How fast a flash fades, per second, and the landing speed that flashes fully.
static constexpr float kFlashDecay{ 3.0f };
static constexpr float kFullFlashSpeed{ 5.0f };

// A small spin with the throw shows AddTorque as well.
static constexpr Vector3 kThrowSpin{ 0.0f, 0.5f, 0.3f };

auto Bouncer::Start() -> void {
    mBody = GetActor().GetComponent<Rigidbody>();
    mRenderer = GetActor().GetComponent<Renderer>();

    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }
}

auto Bouncer::Update() -> void {
    if ( mBody && Input::GetKeyDown( Key::eV ) ) {
        mBody->AddForce( kUp * Impulse, ForceMode::eImpulse );
        mBody->AddTorque( kThrowSpin, ForceMode::eImpulse );
    }

    mFlash = std::max( 0.0f, mFlash - kFlashDecay * Time::GetDeltaTime() );

    if ( mRenderer ) {
        mRenderer->SetEmissionColor( kWhite * mFlash );
    }
}

auto Bouncer::OnCollisionEnter( const Collision &collision ) -> void {
    const auto speed{ Magnitude( collision.mRelativeVelocity ) };
    mFlash = Mathf::Clamp01( speed / kFullFlashSpeed );
    ++mLandings;

    if ( mReadout ) {
        mReadout->SetValue( std::format( "C++ crate: hit {}\nat {:.1f} m/s ( #{} )", Actor{ collision.mActor }.GetName(), speed, mLandings ) );
    }
}
