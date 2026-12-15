#include "SpinBooster.hh"

using namespace mikoto::script;

auto SpinBooster::Start() -> void {
    // Behaviours of the same actor find each other like components.
    mSpinner = GetBehaviour<Spinner>( GetActor() );
    mRenderer = GetActor().GetComponent<Renderer>();
    mNormalSpeed = mSpinner ? mSpinner->DegreesPerSecond : 0.0f;
}

auto SpinBooster::Update() -> void {
    const bool boosting{ Input::GetKey( Key::eB ) };

    if ( mSpinner ) {
        mSpinner->DegreesPerSecond = boosting ? mNormalSpeed * BoostFactor : mNormalSpeed;
    }

    if ( mRenderer ) {
        mRenderer->SetEmissionColor( boosting ? BoostGlow : kBlack );
    }
}
