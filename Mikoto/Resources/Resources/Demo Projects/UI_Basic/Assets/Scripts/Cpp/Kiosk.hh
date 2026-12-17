#ifndef KIOSK_HH
#define KIOSK_HH

#include <optional>

#include <MikotoScript.hh>

// A kiosk's panel, driven from C++: the same class as the C# and Lua kiosks.
MKT_CLASS()
class Kiosk final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

private:
    // Ten clicks light the +1 button up.
    static constexpr int kHotClicks{ 10 };

    std::optional<mikoto::script::UiDocument> mUi{};
    int mClicks{};
};

#endif// KIOSK_HH
