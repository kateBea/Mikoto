#ifndef GREETER_HH
#define GREETER_HH

#include <MikotoScript.hh>

// Station 4: N writes to the Console at each level ( Debug::Log, LogWarning, LogError ).
MKT_CLASS()
class Greeter final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Update() -> void override;
};

#endif// GREETER_HH
