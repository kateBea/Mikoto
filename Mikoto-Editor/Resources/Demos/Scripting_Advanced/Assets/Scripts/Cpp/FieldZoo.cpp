#include "FieldZoo.hh"

#include <format>

using namespace mikoto::script;

static auto NameOf( Mood mood ) -> const char * {
    switch ( mood ) {
        case Mood::Calm: return "Calm";
        case Mood::Curious: return "Curious";
        default: return "Bold";
    }
}

static auto NameOf( const std::optional<Actor> &actor ) -> std::string {
    return actor ? actor->GetName() : std::string{ "none" };
}

auto FieldZoo::Start() -> void {
    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }

    mRenderer = GetActor().GetComponent<Renderer>();
}

auto FieldZoo::Update() -> void {
    if ( mRenderer ) {
        mRenderer->SetColor( Tint );
    }

    if ( !mReadout ) {
        return;
    }

    std::string steps{};

    for ( const auto step: Steps ) {
        steps += std::format( "{}{:g}", steps.empty() ? "" : ", ", step );
    }

    mReadout->SetValue( std::format( "C++  {}  count {}  speed {:.1f}\nmood {}  steps {}\nfriend {}  lamp {}\nwatcher {}  icon {}", Toggle ? "on" : "off", Count,
        Speed, NameOf( Feeling ), steps, NameOf( Friend ), Lamp ? NameOf( Lamp->GetActor() ) : "none",
        Buddy ? NameOf( Buddy->GetActor() ) : "none", Icon.IsEmpty() ? "none" : Icon.mPath ) );
}
