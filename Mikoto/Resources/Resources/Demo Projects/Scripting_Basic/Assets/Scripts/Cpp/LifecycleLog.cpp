#include "LifecycleLog.hh"

#include <format>

using namespace mikoto::script;

static constexpr float kDisabledSeconds{ 2.0f };

auto LifecycleLog::Awake() -> void {
    mText = GetActor().GetComponent<Text>();
    Add( "Awake" );
}

auto LifecycleLog::OnEnable() -> void {
    Add( "OnEnable" );
}

auto LifecycleLog::Start() -> void {
    Add( "Start" );
}

auto LifecycleLog::FixedUpdate() -> void {
    ++mFixedUpdates;
}

auto LifecycleLog::Update() -> void {
    ++mUpdates;

    // A coroutine keeps running while its behaviour is disabled, so it can enable it again.
    if ( Input::GetKeyDown( Key::eZ ) ) {
        StartCoroutine( *this, PauseForAWhile() );
    }
}

auto LifecycleLog::LateUpdate() -> void {
    ++mLateUpdates;
    Show();
}

auto LifecycleLog::OnDisable() -> void {
    Add( "OnDisable" );
    Show();
}

auto LifecycleLog::PauseForAWhile() -> Coroutine {
    SetEnabled( false );
    co_await WaitForSeconds{ kDisabledSeconds };
    SetEnabled( true );
}

auto LifecycleLog::Add( const std::string &message ) -> void {
    mEvents.push_back( std::format( "{}  ( frame {} )", message, Time::GetFrameCount() ) );
}

auto LifecycleLog::Show() -> void {
    if ( !mText ) {
        return;
    }

    std::string text{ "C++" };

    for ( const auto &event: mEvents ) {
        text += "\n" + event;
    }

    mText->SetValue( text + std::format( "\nFixedUpdate x{}\nUpdate x{}\nLateUpdate x{}", mFixedUpdates, mUpdates, mLateUpdates ) );
}
