#ifndef TRIGGER_PAD_HH
#define TRIGGER_PAD_HH

#include <MikotoScript.hh>

// Station 2: a trigger pad. Walk onto it: OnTriggerEnter lights it and names who came,
// OnTriggerExit puts it out ( triggers report overlaps instead of colliding ).
MKT_CLASS()
class TriggerPad final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto OnTriggerEnter( const mikoto::script::Collider &other ) -> void override;
    auto OnTriggerExit( const mikoto::script::Collider &other ) -> void override;

    MKT_PROPERTY()
    mikoto::script::Color LitColor{ 0.3f, 1.0f, 0.4f, 1.0f };

    MKT_PROPERTY()
    std::string ReadoutName{ "Pad readout / C++" };

private:
    auto Show( const std::string &message ) -> void;

    std::optional<mikoto::script::Renderer> mRenderer{};
    std::optional<mikoto::script::Text> mReadout{};
    int mInside{};
};

#endif// TRIGGER_PAD_HH
