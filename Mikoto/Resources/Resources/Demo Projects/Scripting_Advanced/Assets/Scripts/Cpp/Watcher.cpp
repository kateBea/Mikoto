#include "Watcher.hh"

#include <format>

using namespace mikoto::script;

static auto Format( const Vector3 &value ) -> std::string {
    return std::format( "{:.1f} {:.1f} {:.1f}", value.mX, value.mY, value.mZ );
}

auto Watcher::Start() -> void {
    mMoon = GetTransform().Find( "Moon" );

    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }
}

auto Watcher::LateUpdate() -> void {
    const auto transform{ GetTransform() };

    if ( const auto target{ Target ? Target->GetTransform() : std::nullopt } ) {
        transform.LookAt( target->GetPosition() );
    }

    if ( !mMoon || !mReadout ) {
        return;
    }

    const auto local{ mMoon->GetLocalPosition() };
    mReadout->SetValue( std::format( "C++ moon\nlocal  {}\nworld  {}\nTransformPoint {}", Format( local ), Format( mMoon->GetPosition() ),
        Format( transform.TransformPoint( local ) ) ) );
}
