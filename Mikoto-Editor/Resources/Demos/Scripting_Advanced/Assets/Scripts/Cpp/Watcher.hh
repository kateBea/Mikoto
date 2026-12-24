#ifndef WATCHER_HH
#define WATCHER_HH

#include <MikotoScript.hh>

// Station 2: the head turns to face the target ( Transform::LookAt ), and its child moon turns
// with it. The readout shows the moon in its parent's space ( GetLocalPosition ) and in the world
// ( GetPosition ), and TransformPoint turning one into the other.
MKT_CLASS()
class Watcher final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto LateUpdate() -> void override;

    MKT_PROPERTY( Tooltip = "What the head looks at: drag the player here." )
    std::optional<mikoto::script::Actor> Target{};

    MKT_PROPERTY()
    std::string ReadoutName{ "Watcher readout / C++" };

private:
    std::optional<mikoto::script::Transform> mMoon{};
    std::optional<mikoto::script::Text> mReadout{};
};

#endif// WATCHER_HH
