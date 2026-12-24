#ifndef TRAFFIC_LIGHT_HH
#define TRAFFIC_LIGHT_HH

#include <MikotoScript.hh>

// Station 3: a coroutine runs the lights in order, waiting between them ( WaitForSeconds ), and
// holds while P is down ( WaitWhile ). No timers in Update: C++20 coroutines with co_await.
MKT_CLASS()
class TrafficLight final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;

    MKT_PROPERTY()
    float GreenSeconds{ 2.0f };

    MKT_PROPERTY()
    float AmberSeconds{ 1.0f };

    MKT_PROPERTY()
    float RedSeconds{ 2.0f };

private:
    auto Cycle() -> mikoto::script::Coroutine;
    auto Light( const std::optional<mikoto::script::Renderer> &lamp, const char *name, int cycle, const mikoto::script::Color &color ) -> void;

    std::optional<mikoto::script::Renderer> mRed{};
    std::optional<mikoto::script::Renderer> mAmber{};
    std::optional<mikoto::script::Renderer> mGreen{};
    std::optional<mikoto::script::Text> mLabel{};
};

#endif// TRAFFIC_LIGHT_HH
