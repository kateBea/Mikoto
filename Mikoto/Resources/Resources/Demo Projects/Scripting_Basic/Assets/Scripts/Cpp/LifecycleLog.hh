#ifndef LIFECYCLE_LOG_HH
#define LIFECYCLE_LOG_HH

#include <optional>
#include <string>
#include <vector>

#include <MikotoScript.hh>

// Station 1: writes each lifecycle message on its Text as it runs ( Unity's order: Awake, OnEnable,
// Start, then FixedUpdate, Update and LateUpdate every frame ). Z disables the behaviour for two
// seconds, so OnDisable and OnEnable show too.
MKT_CLASS( RequireComponent = ( "Text" ) )
class LifecycleLog final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Awake() -> void override;
    auto OnEnable() -> void override;
    auto Start() -> void override;
    auto FixedUpdate() -> void override;
    auto Update() -> void override;
    auto LateUpdate() -> void override;
    auto OnDisable() -> void override;

private:
    auto PauseForAWhile() -> mikoto::script::Coroutine;
    auto Add( const std::string &message ) -> void;
    auto Show() -> void;

    std::optional<mikoto::script::Text> mText{};
    std::vector<std::string> mEvents{};
    int mUpdates{};
    int mFixedUpdates{};
    int mLateUpdates{};
};

#endif// LIFECYCLE_LOG_HH
