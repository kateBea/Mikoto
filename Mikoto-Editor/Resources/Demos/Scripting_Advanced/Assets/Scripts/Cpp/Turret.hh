#ifndef TURRET_HH
#define TURRET_HH

#include <MikotoScript.hh>

#include "TurretTuning.hh"

// The game ( C++ ): a turret that turns toward the target and fires bolts at it while it is in
// range. A bolt is a copy of the hidden "Bolt" child, a trigger that the player's PlayerHealth
// ( C# ) counts as a hit; bolts that miss are destroyed after BoltLife seconds.
MKT_CLASS()
class Turret final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    const TurretTuning *Tuning{};

    MKT_PROPERTY()
    std::optional<mikoto::script::Actor> Target{};

    MKT_PROPERTY( Tooltip = "Seconds before a bolt that missed is destroyed." )
    float BoltLife{ 3.0f };

private:
    auto Fire( const mikoto::script::Vector3 &target ) -> void;

    std::optional<mikoto::script::Actor> mBolt{};
    std::optional<mikoto::script::Transform> mHead{};
    float mCooldown{};
};

#endif// TURRET_HH
