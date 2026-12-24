#ifndef HOT_RELOAD_HH
#define HOT_RELOAD_HH

#include <MikotoScript.hh>

// Station 6: edit this module during Play ( change Message's default below, or the colour in
// HotReload.cpp ) and save. The editor rebuilds the module with CMake in the background, loads
// the new one and re-creates the behaviours with their fields, so Count goes on from where it was.
MKT_CLASS()
class HotReload final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY()
    std::string Message{ "Edit HotReload.cpp during Play" };

    MKT_PROPERTY( Tooltip = "Counts seconds; kept across reloads." )
    int Count{};

    MKT_PROPERTY()
    std::string ReadoutName{ "Reload readout / C++" };

private:
    std::optional<mikoto::script::Text> mReadout{};
    std::optional<mikoto::script::Renderer> mRenderer{};
    float mSecond{};
};

#endif// HOT_RELOAD_HH
