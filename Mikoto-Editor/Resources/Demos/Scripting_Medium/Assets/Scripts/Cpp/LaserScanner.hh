#ifndef LASER_SCANNER_HH
#define LASER_SCANNER_HH

#include <MikotoScript.hh>

// Station 2: sweeps from side to side and casts a ray along its forward axis ( Physics::Raycast ).
// The beam stretches to what it hits and the marker sits on the hit point.
MKT_CLASS()
class LaserScanner final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Tooltip = "Degrees to each side of the start." )
    float SweepDegrees{ 35.0f };

    MKT_PROPERTY( Tooltip = "Sweeps per second." )
    float SweepSpeed{ 0.25f };

    MKT_PROPERTY()
    float MaxDistance{ 12.0f };

    MKT_PROPERTY( Header = "Scene" )
    std::string BeamName{ "Laser beam / C++" };

    MKT_PROPERTY()
    std::string MarkerName{ "Laser hit / C++" };

    MKT_PROPERTY()
    std::string ReadoutName{ "Laser readout / C++" };

private:
    std::optional<mikoto::script::Transform> mBeam{};
    std::optional<mikoto::script::Transform> mMarker{};
    std::optional<mikoto::script::Text> mReadout{};
    float mStartYaw{};
};

#endif// LASER_SCANNER_HH
