#ifndef ACTION_METER_HH
#define ACTION_METER_HH

#include <MikotoScript.hh>

// Station 6: reads the project's input actions ( Project Settings > Input actions ) instead of
// keys: Horizontal and Vertical move the puck on its pad, Jump flashes it. The same actions work
// with the arrow keys, WASD or a gamepad.
MKT_CLASS()
class ActionMeter final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Tooltip = "Metres the puck goes from the pad's centre at full input." )
    float Reach{ 0.35f };

    MKT_PROPERTY()
    std::string ReadoutName{ "Actions readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
    mikoto::script::Vector3 mCentre{};
    float mJump{};
};

#endif// ACTION_METER_HH
