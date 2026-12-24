#include "OrderSteps.hh"

#include <format>

using namespace mikoto::script;

// The frame number wraps at this, to keep the readout narrow.
static constexpr std::uint32_t kFrameWrap{ 1000 };

static auto FindText( const std::string &name ) -> std::optional<Text> {
    const auto actor{ Actor::Find( name ) };
    return actor ? actor->GetComponent<Text>() : std::nullopt;
}

auto OrderFirst::Awake() -> void {
    mReadout = FindText( ReadoutName );
}

auto OrderFirst::Update() -> void {
    if ( mReadout ) {
        mReadout->SetValue( std::format( "C++ frame {:03}\n1 OrderFirst ( -100 )", Time::GetFrameCount() % kFrameWrap ) );
    }
}

auto OrderSecond::Awake() -> void {
    mReadout = FindText( ReadoutName );
}

auto OrderSecond::Update() -> void {
    if ( mReadout ) {
        mReadout->SetValue( mReadout->GetValue() + "\n2 OrderSecond ( 0 )" );
    }
}

auto OrderThird::Awake() -> void {
    mReadout = FindText( ReadoutName );
}

auto OrderThird::Update() -> void {
    if ( mReadout ) {
        mReadout->SetValue( mReadout->GetValue() + "\n3 OrderThird ( 100 )" );
    }
}
