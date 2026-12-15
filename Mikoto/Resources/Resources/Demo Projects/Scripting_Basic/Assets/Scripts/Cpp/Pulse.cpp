#include "Pulse.hh"

#include <cmath>

using namespace mikoto::script;

auto Pulse::Start() -> void {
    mRenderer = GetActor().GetComponent<Renderer>();

    if ( const auto label{ GetTransform().Find( "Label" ) } ) {
        mLabel = label->GetActor().GetComponent<Text>();
    }

    mScale = GetTransform().GetLocalScale();
}

auto Pulse::Update() -> void {
    const auto wave{ std::sin( static_cast<float>( Time::GetElapsed() ) * Speed ) };
    GetTransform().SetLocalScale( mScale * ( 1.0f + Amplitude * wave ) );

    if ( mRenderer ) {
        const auto glow{ Glow ? 0.5f + 0.5f * wave : 0.0f };
        mRenderer->SetColor( Tint );
        mRenderer->SetEmissionColor( Color{ Tint.mR * glow, Tint.mG * glow, Tint.mB * glow, 1.0f } );
    }

    if ( mLabel ) {
        mLabel->SetValue( Label );
    }
}
