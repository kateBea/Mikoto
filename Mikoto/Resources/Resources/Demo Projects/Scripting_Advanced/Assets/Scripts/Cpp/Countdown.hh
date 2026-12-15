#ifndef COUNTDOWN_HH
#define COUNTDOWN_HH

#include <MikotoScript.hh>

// Station 4: G counts down in a C++20 coroutine ( co_await WaitForSeconds ). Pressing G again
// stops the running one ( StopCoroutine ) and starts a new one. After "Go!" it waits for H
// ( WaitUntil ).
MKT_CLASS()
class Countdown final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    int From{ 3 };

    MKT_PROPERTY()
    std::string ReadoutName{ "Countdown readout / C++" };

private:
    auto Run() -> mikoto::script::Coroutine;
    auto Show( const std::string &text ) -> void;

    std::optional<mikoto::script::Text> mReadout{};
    std::optional<mikoto::script::CoroutineHandle> mRoutine{};
};

#endif// COUNTDOWN_HH
