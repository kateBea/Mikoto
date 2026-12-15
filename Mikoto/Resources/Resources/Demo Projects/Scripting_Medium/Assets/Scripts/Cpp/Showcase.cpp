#include "Showcase.hh"

#include <array>
#include <cmath>
#include <format>

using namespace mikoto::script;

static constexpr Key kPlayKey{ Key::eL };

// The dances the key steps through, as the dancer's model names its clips.
static constexpr std::array kDances{ "Idle", "Walking", "Running", "Jump" };
static constexpr float kCrossFadeSeconds{ 0.3f };

// Two sines at unrelated rates make an uneven flicker around 80 % of the lamp's intensity.
static constexpr float kFlickerBase{ 0.8f };
static constexpr float kFlickerSlow{ 0.12f };
static constexpr float kFlickerSlowRate{ 7.3f };
static constexpr float kFlickerFast{ 0.08f };
static constexpr float kFlickerFastRate{ 17.9f };

template<typename T>
static auto FindComponent( const std::string &name ) -> std::optional<T> {
    const auto actor{ Actor::Find( name ) };
    return actor ? actor->GetComponent<T>() : std::nullopt;
}

auto Showcase::Start() -> void {
    mLamp = FindComponent<Light>( LampName );
    mDancer = FindComponent<Animator>( DancerName );
    mPuff = FindComponent<ParticleSystem>( EmitterName );
    mAudio = GetActor().GetComponent<AudioSource>();
    mHud = FindComponent<Canvas>( HudName );
    mBaseIntensity = mLamp ? mLamp->GetIntensity() : 0.0f;
}

auto Showcase::Update() -> void {
    const auto time{ static_cast<float>( Time::GetElapsed() ) };

    if ( mLamp ) {
        mLamp->SetIntensity( mBaseIntensity * ( kFlickerBase + kFlickerSlow * std::sin( time * kFlickerSlowRate ) + kFlickerFast * std::sin( time * kFlickerFastRate ) ) );
    }

    if ( !Input::GetKeyDown( kPlayKey ) ) {
        return;
    }

    ++mPresses;

    if ( mDancer ) {
        mDancer->CrossFade( kDances[static_cast<std::size_t>( mPresses ) % kDances.size()], kCrossFadeSeconds );
    }

    if ( mPuff ) {
        mPuff->Restart();
    }

    if ( mAudio && !Chime.IsEmpty() ) {
        mAudio->PlayClip( Chime.mPath );
    }

    if ( mHud ) {
        mHud->SetText( HudElement, std::format( "C++: {}", mPresses ) );
    }
}
