#ifndef PULSE_HH
#define PULSE_HH

#include <optional>
#include <string>

#include <MikotoScript.hh>

// Station 5: its properties show in the Inspector. Select the cube during Play and edit them: the
// cube follows at once.
MKT_CLASS( RequireComponent = ( "Renderer" ) )
class Pulse final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Category = "Look" )
    mikoto::script::Color Tint{ 0.15f, 0.75f, 0.65f, 1.0f };

    MKT_PROPERTY( Tooltip = "Text shown above the cube." )
    std::string Label{ "C++" };

    MKT_PROPERTY( Category = "Motion", Range = ( 0, 10 ) )
    float Speed{ 2.0f };

    MKT_PROPERTY( Range = ( 0, 0.5 ) )
    float Amplitude{ 0.2f };

    MKT_PROPERTY()
    bool Glow{ true };

private:
    std::optional<mikoto::script::Renderer> mRenderer{};
    std::optional<mikoto::script::Text> mLabel{};
    mikoto::script::Vector3 mScale{};
};

#endif// PULSE_HH
