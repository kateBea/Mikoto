#ifndef FIELD_ZOO_HH
#define FIELD_ZOO_HH

#include <vector>

#include <MikotoScript.hh>

#include "Watcher.hh"

MKT_ENUM()
enum class Mood { Calm, Curious, Bold };

// Station 5: one field of every kind the Inspector draws, as MKT_PROPERTY members. Select the cube
// during Play and change them: the readout follows.
MKT_CLASS()
class FieldZoo final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Header = "Values" )
    bool Toggle{ true };

    MKT_PROPERTY( Range = ( 0, 10 ) )
    int Count{ 3 };

    MKT_PROPERTY( ClampMin = 0 )
    float Speed{ 1.5f };

    MKT_PROPERTY( Multiline = 2 )
    std::string Note{ "Fields in C++:\nMKT_PROPERTY members" };

    MKT_PROPERTY()
    mikoto::script::Vector2 Size{ 1.0f, 2.0f };

    MKT_PROPERTY()
    mikoto::script::Vector3 Offset{ 0.0f, 0.5f, 0.0f };

    MKT_PROPERTY()
    mikoto::script::Color Tint{ 0.15f, 0.75f, 0.65f, 1.0f };

    MKT_PROPERTY()
    Mood Feeling{ Mood::Curious };

    MKT_PROPERTY( Header = "References", Tooltip = "Any actor in the scene." )
    std::optional<mikoto::script::Actor> Friend{};

    MKT_PROPERTY( Tooltip = "A component of an actor." )
    std::optional<mikoto::script::Light> Lamp{};

    MKT_PROPERTY( Tooltip = "A behaviour of an actor." )
    Watcher *Buddy{};

    MKT_PROPERTY( Tooltip = "A file of the project." )
    mikoto::script::Texture Icon{};

    MKT_PROPERTY( Header = "Lists" )
    std::vector<float> Steps{ 0.5f, 1.0f, 2.0f };

    MKT_PROPERTY()
    std::vector<std::string> Names{ "Ada", "Grace" };

    MKT_PROPERTY( HideInInspector )
    int Hidden{ 42 };

    MKT_PROPERTY()
    std::string ReadoutName{ "Fields readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
    std::optional<mikoto::script::Renderer> mRenderer{};
};

#endif// FIELD_ZOO_HH
