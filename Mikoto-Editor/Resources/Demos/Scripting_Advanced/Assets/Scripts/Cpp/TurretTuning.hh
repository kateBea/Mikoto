#ifndef TURRET_TUNING_HH
#define TURRET_TUNING_HH

#include <MikotoScript.hh>

// The game: how the turrets shoot, in a file of its own ( Assets/Data/Cpp ). Calm and Fierce are
// two of them; each Turret names one.
MKT_CLASS( Menu = "Turret tuning ( C++ )", FileName = "Turret tuning" )
class TurretTuning final : public mikoto::script::ScriptableAsset {
    MKT_GENERATED_BODY()

public:
    MKT_PROPERTY( Tooltip = "Seconds between bolts." )
    float FireInterval{ 1.5f };

    MKT_PROPERTY( Tooltip = "Metres per second." )
    float BoltSpeed{ 7.0f };

    MKT_PROPERTY( Tooltip = "Metres: the turret sleeps while the target is further." )
    float Range{ 12.0f };

    MKT_PROPERTY( Tooltip = "Degrees per second the head turns." )
    float TurnSpeed{ 120.0f };
};

#endif// TURRET_TUNING_HH
