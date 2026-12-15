#ifndef TIME_CONTROL_HH
#define TIME_CONTROL_HH

#include <MikotoScript.hh>

// Station 3: U sets the game's time scale to Scale and back to 1. Scaled time ( DeltaTime,
// Elapsed, FixedUpdate, coroutine waits ) slows down; unscaled time does not.
MKT_CLASS()
class TimeControl final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto FixedUpdate() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Range = ( 0.05, 1 ) )
    float Scale{ 0.1f };

    MKT_PROPERTY()
    std::string ReadoutName{ "Time readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
    int mFixedSteps{};
    int mFixedPerSecond{};
    float mWindow{};
};

#endif// TIME_CONTROL_HH
