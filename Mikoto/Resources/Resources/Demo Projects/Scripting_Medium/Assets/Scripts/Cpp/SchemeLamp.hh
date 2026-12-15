#ifndef SCHEME_LAMP_HH
#define SCHEME_LAMP_HH

#include <MikotoScript.hh>

#include "ColorScheme.hh"

// Station 7: lights its cube from a ColorScheme asset, picked in the Inspector. Two lamps run the
// same behaviour with different assets; every lamp that names the same file shares one copy.
MKT_CLASS( RequireComponent = ( "Renderer" ) )
class SchemeLamp final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    const ColorScheme *Scheme{};

private:
    std::optional<mikoto::script::Renderer> mRenderer{};
};

#endif// SCHEME_LAMP_HH
