#include "TrafficLight.hh"

#include <array>
#include <format>

using namespace mikoto::script;

static constexpr Color kOff{ 0.02f, 0.02f, 0.02f, 1.0f };
static constexpr Color kGreen{ 0.1f, 1.0f, 0.2f, 1.0f };
static constexpr Color kAmber{ 1.0f, 0.6f, 0.05f, 1.0f };
static constexpr Color kRed{ 1.0f, 0.1f, 0.05f, 1.0f };

// A lit lamp glows this many times its colour.
static constexpr float kLitGlow{ 3.0f };

template<typename T>
static auto FindChild( const Transform &parent, std::string_view name ) -> std::optional<T> {
    const auto child{ parent.Find( name ) };
    return child ? child->GetActor().GetComponent<T>() : std::nullopt;
}

auto TrafficLight::Start() -> void {
    const auto transform{ GetTransform() };
    mRed = FindChild<Renderer>( transform, "Red" );
    mAmber = FindChild<Renderer>( transform, "Amber" );
    mGreen = FindChild<Renderer>( transform, "Green" );
    mLabel = FindChild<Text>( transform, "Label" );
    StartCoroutine( *this, Cycle() );
}

auto TrafficLight::Cycle() -> Coroutine {
    for ( int cycle{ 1 };; ++cycle ) {
        Light( mGreen, "green", cycle, kGreen );
        co_await WaitForSeconds{ GreenSeconds };

        Light( mAmber, "amber", cycle, kAmber );
        co_await WaitForSeconds{ AmberSeconds };

        Light( mRed, "red", cycle, kRed );
        co_await WaitForSeconds{ RedSeconds };

        // Holding P keeps the light red until it is let go.
        co_await WaitWhile{ [] { return Input::GetKey( Key::eP ); } };
    }
}

auto TrafficLight::Light( const std::optional<Renderer> &lamp, const char *name, int cycle, const Color &color ) -> void {
    for ( const auto *each: std::array{ &mRed, &mAmber, &mGreen } ) {
        if ( *each ) {
            ( *each )->SetEmissionColor( each == &lamp ? color * kLitGlow : kOff );
        }
    }

    if ( mLabel ) {
        mLabel->SetValue( std::format( "C++\ncycle {}: {}", cycle, name ) );
    }
}
