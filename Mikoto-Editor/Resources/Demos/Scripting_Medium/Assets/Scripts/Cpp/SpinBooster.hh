#ifndef SPIN_BOOSTER_HH
#define SPIN_BOOSTER_HH

#include <MikotoScript.hh>

#include "Spinner.hh"

// Station 1: a second behaviour on the Spinner's actor. While B is held it reaches its neighbour
// ( GetBehaviour<Spinner>, C#'s GetComponent<Spinner> ) and speeds it up, and lights the cube.
MKT_CLASS( RequireComponent = ( "Spinner" ) )
class SpinBooster final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Range = ( 1, 10 ) )
    float BoostFactor{ 4.0f };

    MKT_PROPERTY()
    mikoto::script::Color BoostGlow{ 1.0f, 0.6f, 0.2f, 1.0f };

private:
    Spinner *mSpinner{};
    std::optional<mikoto::script::Renderer> mRenderer{};
    float mNormalSpeed{};
};

#endif// SPIN_BOOSTER_HH
