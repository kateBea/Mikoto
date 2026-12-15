#include "Fountain.hh"

#include <format>

using namespace mikoto::script;

static constexpr float kScatter{ 0.8f };
static constexpr float kSpawnHeight{ 0.6f };

auto Fountain::Start() -> void {
    if ( const auto child{ GetTransform().Find( "Ball template" ) } ) {
        mTemplate = child->GetActor();
        mTemplate->SetActive( false );
    }
    else {
        Debug::LogError( "Fountain: Ball template is missing" );
    }

    if ( const auto readout{ Actor::Find( ReadoutName ) } ) {
        mReadout = readout->GetComponent<Text>();
    }
}

auto Fountain::Update() -> void {
    if ( Input::GetKeyDown( Key::eX ) ) {
        for ( const auto &ball: mPool ) {
            Actor::Destroy( &ball );
        }

        mPool.clear();
        mNext = 0;
    }

    mUntilNext -= Time::GetDeltaTime();

    if ( mTemplate && mUntilNext <= 0.0f ) {
        mUntilNext = Interval;
        Throw();
    }

    if ( mReadout ) {
        mReadout->SetValue( std::format( "C++ pool: {}/{}\nmade {} in all", mPool.size(), PoolSize, mMade ) );
    }
}

auto Fountain::Throw() -> void {
    const auto position{ GetTransform().GetPosition() + kUp * kSpawnHeight };
    std::optional<Actor> ball{};

    if ( mPool.size() < static_cast<std::size_t>( PoolSize ) ) {
        ball = Actor::Instantiate( &*mTemplate, position, kIdentity );

        if ( !ball ) {
            return;
        }

        mPool.push_back( *ball );
        ++mMade;
    }
    else {
        // Reuse the oldest: no new actor.
        ball = mPool[mNext];
        mNext = ( mNext + 1 ) % mPool.size();

        if ( const auto transform{ ball->GetTransform() } ) {
            transform->SetPosition( position );
        }
    }

    ball->SetActive( true );
    std::uniform_real_distribution<float> scatter{ -kScatter, kScatter };

    if ( const auto body{ ball->GetComponent<Rigidbody>() } ) {
        body->SetVelocity( Vector3{ scatter( mRandom ), LaunchSpeed, scatter( mRandom ) } );
    }
}
