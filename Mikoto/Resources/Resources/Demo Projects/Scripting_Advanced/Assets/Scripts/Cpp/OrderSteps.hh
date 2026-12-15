#ifndef ORDER_STEPS_HH
#define ORDER_STEPS_HH

#include <MikotoScript.hh>

// Station 1: three behaviours on one actor, added in the order Third, First, Second. Each Update
// writes its name to the readout; ExecutionOrder decides who runs first, whatever the order on
// the actor.

// Runs before the default ( -100 ): starts the line.
MKT_CLASS( ExecutionOrder = -100, DisallowMultiple )
class OrderFirst final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Awake() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    std::string ReadoutName{ "Order readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
};

// The default order ( 0 ).
MKT_CLASS( DisallowMultiple )
class OrderSecond final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Awake() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    std::string ReadoutName{ "Order readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
};

// Runs after the default ( 100 ): ends the line.
MKT_CLASS( ExecutionOrder = 100, DisallowMultiple )
class OrderThird final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Awake() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    std::string ReadoutName{ "Order readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
};

#endif// ORDER_STEPS_HH
