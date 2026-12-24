#include "SchemeLamp.hh"

#include <cmath>

using namespace mikoto::script;

// The cube glows with a part of its colour.
static constexpr float kEmission{ 0.6f };

auto SchemeLamp::Start() -> void {
    mRenderer = GetActor().GetComponent<Renderer>();
}

auto SchemeLamp::Update() -> void {
    if ( !Scheme || !mRenderer ) {
        return;
    }

    const auto blend{ 0.5f + 0.5f * std::sin( static_cast<float>( Time::GetElapsed() ) * Scheme->PulseSpeed * 2.0f * Mathf::PI ) };
    const auto color{ Lerp( Scheme->Primary, Scheme->Secondary, blend ) };
    mRenderer->SetColor( color );
    mRenderer->SetEmissionColor( color * kEmission );
}
