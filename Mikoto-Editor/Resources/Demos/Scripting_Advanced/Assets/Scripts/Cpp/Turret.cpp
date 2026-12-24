#include "Turret.hh"

#include <algorithm>
#include <cmath>

using namespace mikoto::script;

// Where bolts leave the head, along its forward axis, and the height of the target they aim at
// ( the player's chest, above its feet ).
static constexpr float kMuzzleDistance{ 0.6f };
static constexpr float kAimHeight{ 1.0f };

// Defaults for a turret with no tuning file.
static const TurretTuning kDefaultTuning{};

auto Turret::Start() -> void {
    mHead = GetTransform().Find( "Head" );

    if ( const auto bolt{ GetTransform().Find( "Bolt" ) } ) {
        mBolt = bolt->GetActor();
        mBolt->SetActive( false );
    }

    // Turrets start at different times so they do not fire together.
    mCooldown = std::fmod( GetTransform().GetPosition().mX * 0.37f, 1.0f ) + 0.5f;
}

auto Turret::Update() -> void {
    const auto &tuning{ Tuning ? *Tuning : kDefaultTuning };
    const auto target{ Target ? Target->GetTransform() : std::nullopt };

    if ( !mHead || !target ) {
        return;
    }

    const auto aim{ target->GetPosition() + kUp * kAimHeight };
    const auto toTarget{ aim - mHead->GetPosition() };

    if ( Magnitude( toTarget ) > tuning.Range ) {
        return;
    }

    // Turn toward the target at TurnSpeed, about the up axis only.
    const auto wanted{ std::atan2( toTarget.mX, toTarget.mZ ) * Mathf::Rad2Deg };
    const auto yaw{ mHead->GetEulerAngles().mY };
    const auto turned{ yaw + std::clamp( Mathf::DeltaAngle( yaw, wanted ), -tuning.TurnSpeed * Time::GetDeltaTime(), tuning.TurnSpeed * Time::GetDeltaTime() ) };
    mHead->SetEulerAngles( Vector3{ 0.0f, turned, 0.0f } );

    mCooldown -= Time::GetDeltaTime();

    if ( mCooldown <= 0.0f ) {
        mCooldown = tuning.FireInterval;
        Fire( aim );
    }
}

auto Turret::Fire( const Vector3 &target ) -> void {
    if ( !mBolt ) {
        return;
    }

    const auto &tuning{ Tuning ? *Tuning : kDefaultTuning };
    const auto muzzle{ mHead->GetPosition() + mHead->GetForward() * kMuzzleDistance };
    const auto bolt{ Actor::Instantiate( &*mBolt, muzzle, kIdentity ) };

    if ( !bolt ) {
        return;
    }

    bolt->SetActive( true );

    if ( const auto body{ bolt->GetComponent<Rigidbody>() } ) {
        body->SetVelocity( Normalize( target - muzzle ) * tuning.BoltSpeed );
    }

    Actor::Destroy( &*bolt, BoltLife );
}
