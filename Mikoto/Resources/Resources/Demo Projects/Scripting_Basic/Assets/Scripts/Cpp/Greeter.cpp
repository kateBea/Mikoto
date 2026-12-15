#include "Greeter.hh"

#include <format>

using namespace mikoto::script;

auto Greeter::Update() -> void {
    if ( !Input::GetKeyDown( Key::eN ) ) {
        return;
    }

    Debug::Log( std::format( "C++ says hello from {} at {:.1f} s", GetActor().GetName(), Time::GetElapsed() ) );
    Debug::LogWarning( "C++: a warning, in yellow" );
    Debug::LogError( "C++: an error, in red ( nothing is wrong )" );
}
