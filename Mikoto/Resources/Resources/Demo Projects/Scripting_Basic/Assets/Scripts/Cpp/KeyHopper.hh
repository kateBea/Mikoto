#ifndef KEY_HOPPER_HH
#define KEY_HOPPER_HH

#include <optional>
#include <string>

#include <MikotoScript.hh>

// Station 3: hops while L is held and shows what Input reads: the key, the mouse position and the
// left mouse button.
MKT_CLASS()
class KeyHopper final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Tooltip = "The Text actor that shows the input." )
    std::string ReadoutName{ "Input readout / C++" };

    MKT_PROPERTY( Tooltip = "Metres per second of the hop." )
    float HopSpeed{ 3.0f };

private:
    std::optional<mikoto::script::Text> mReadout{};
    mikoto::script::Vector3 mGround{};
    float mHeight{};
    float mVelocity{};
};

#endif// KEY_HOPPER_HH
