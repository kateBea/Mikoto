#ifndef BOUNCER_HH
#define BOUNCER_HH

#include <MikotoScript.hh>

// Station 2: a dynamic crate. V throws it up with an impulse ( Rigidbody::AddForce ); each
// landing flashes it and shows how hard it hit ( OnCollisionEnter ).
MKT_CLASS( RequireComponent = ( "Rigidbody" ) )
class Bouncer final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;
    auto OnCollisionEnter( const mikoto::script::Collision &collision ) -> void override;

    MKT_PROPERTY( Tooltip = "Newton-seconds upward." )
    float Impulse{ 6.0f };

    MKT_PROPERTY()
    std::string ReadoutName{ "Crate readout / C++" };

private:
    std::optional<mikoto::script::Rigidbody> mBody{};
    std::optional<mikoto::script::Renderer> mRenderer{};
    std::optional<mikoto::script::Text> mReadout{};
    float mFlash{};
    int mLandings{};
};

#endif// BOUNCER_HH
