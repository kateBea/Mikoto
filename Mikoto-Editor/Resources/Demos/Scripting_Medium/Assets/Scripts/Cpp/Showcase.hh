#ifndef SHOWCASE_HH
#define SHOWCASE_HH

#include <MikotoScript.hh>

// Station 5: the engine components from a script. The lamp flickers ( Light ); L makes the dancer
// change dance ( Animator::CrossFade ), puffs the particles ( ParticleSystem::Restart ), plays the
// chime ( AudioSource::PlayClip ) and counts on the HUD ( Canvas::SetText ).
MKT_CLASS()
class Showcase final : public mikoto::script::Behaviour {
    MKT_GENERATED_BODY()

public:
    auto Start() -> void override;
    auto Update() -> void override;

    MKT_PROPERTY( Header = "Scene" )
    std::string LampName{ "Lamp / C++" };

    MKT_PROPERTY()
    std::string DancerName{ "Dancer / C++" };

    MKT_PROPERTY()
    std::string EmitterName{ "Puff / C++" };

    MKT_PROPERTY()
    std::string HudName{ "Station HUD" };

    MKT_PROPERTY()
    std::string HudElement{ "C++ count" };

    MKT_PROPERTY()
    mikoto::script::AudioClip Chime{};

private:
    std::optional<mikoto::script::Light> mLamp{};
    std::optional<mikoto::script::Animator> mDancer{};
    std::optional<mikoto::script::ParticleSystem> mPuff{};
    std::optional<mikoto::script::AudioSource> mAudio{};
    std::optional<mikoto::script::Canvas> mHud{};
    float mBaseIntensity{};
    int mPresses{};
};

#endif// SHOWCASE_HH
