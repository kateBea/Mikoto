#include "TriggerPad.hh"

#include <algorithm>
#include <format>

using namespace mikoto::script;

auto TriggerPad::Start() -> void {
    mRenderer = GetActor().GetComponent<Renderer>();

    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }

    Show( "C++ pad: empty" );
}

auto TriggerPad::OnTriggerEnter( const Collider &other ) -> void {
    ++mInside;
    Show( std::format( "C++ pad: {} came in", other.GetActor().GetName() ) );
}

auto TriggerPad::OnTriggerExit( const Collider &other ) -> void {
    mInside = std::max( 0, mInside - 1 );
    Show( std::format( "C++ pad: {} left", other.GetActor().GetName() ) );
}

auto TriggerPad::Show( const std::string &message ) -> void {
    if ( mRenderer ) {
        mRenderer->SetEmissionColor( mInside > 0 ? LitColor : kBlack );
    }

    if ( mReadout ) {
        mReadout->SetValue( message );
    }
}
