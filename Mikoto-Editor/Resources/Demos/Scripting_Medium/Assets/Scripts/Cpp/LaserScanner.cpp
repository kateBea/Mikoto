#include "LaserScanner.hh"

#include <cmath>
#include <format>

using namespace mikoto::script;

// The beam's thickness, and how far in front of the scanner the ray starts ( clear of its collider ).
static constexpr float kBeamWidth{ 0.02f };
static constexpr float kMuzzleOffset{ 0.45f };

static auto FindTransform( const std::string &name ) -> std::optional<Transform> {
    const auto actor{ Actor::Find( name ) };
    return actor ? actor->GetTransform() : std::nullopt;
}

auto LaserScanner::Start() -> void {
    mBeam = FindTransform( BeamName );
    mMarker = FindTransform( MarkerName );

    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }

    mStartYaw = GetTransform().GetLocalEulerAngles().mY;
}

auto LaserScanner::Update() -> void {
    auto transform{ GetTransform() };
    const auto yaw{ mStartYaw + SweepDegrees * std::sin( static_cast<float>( Time::GetElapsed() ) * SweepSpeed * 2.0f * Mathf::PI ) };
    transform.SetLocalEulerAngles( Vector3{ 0.0f, yaw, 0.0f } );

    const auto forward{ transform.GetForward() };
    const auto origin{ transform.GetPosition() + forward * kMuzzleOffset };
    RaycastHit result{};
    const bool hit{ Physics::Raycast( origin, forward, result, MaxDistance ) };
    const auto distance{ hit ? result.mDistance : MaxDistance };

    if ( mBeam ) {
        mBeam->SetPosition( origin + forward * ( distance * 0.5f ) );
        mBeam->SetRotation( transform.GetRotation() );
        mBeam->SetLocalScale( Vector3{ kBeamWidth, kBeamWidth, distance * 0.5f } );
    }

    if ( mMarker ) {
        mMarker->SetPosition( hit ? result.mPoint : origin + forward * MaxDistance );
    }

    if ( mReadout ) {
        mReadout->SetValue( hit ? std::format( "C++ ray hit: {}\n{:.2f} m", Actor{ result.mActor }.GetName(), result.mDistance ) : std::string{ "C++ ray: nothing" } );
    }
}
