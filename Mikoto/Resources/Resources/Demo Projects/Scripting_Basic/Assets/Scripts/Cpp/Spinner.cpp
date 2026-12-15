#include "Spinner.hh"

#include <cmath>

using namespace mikoto::script;

auto Spinner::Start() -> void {
    mStart = GetTransform().GetLocalPosition();
}

auto Spinner::Update() -> void {
    GetTransform().Rotate( Vector3{ 0.0f, DegreesPerSecond * Time::GetDeltaTime(), 0.0f } );

    // Time::GetElapsed is scaled seconds since Play started: a sine of it bobs smoothly.
    const auto height{ BobHeight * std::sin( static_cast<float>( Time::GetElapsed() ) * BobFrequency * 2.0f * Mathf::PI ) };
    GetTransform().SetLocalPosition( mStart + kUp * height );
}
