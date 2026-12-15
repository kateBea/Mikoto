#ifndef SPINNER_HH
#define SPINNER_HH

#include <MikotoScript.hh>

// Station 1: turns about the up axis and bobs up and down, at speeds per second, so it moves the
// same at any frame rate ( Time::GetDeltaTime ).
MKT_CLASS()
class Spinner final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Tooltip = "Degrees per second about the up axis." )
    float DegreesPerSecond{ 90.0f };

    MKT_PROPERTY( Tooltip = "Metres up and down from where it started." )
    float BobHeight{ 0.25f };

    MKT_PROPERTY( Tooltip = "Bobs per second." )
    float BobFrequency{ 0.5f };

private:
    mikoto::script::Vector3 mStart{};
};

#endif// SPINNER_HH
