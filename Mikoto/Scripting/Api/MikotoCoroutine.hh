//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.


#ifndef MIKOTO_SCRIPT_COROUTINE_HH
#define MIKOTO_SCRIPT_COROUTINE_HH

// Coroutines for native behaviours, with C++20 co_await ( Unity's coroutines; the C# and Lua
// sides are Coroutines.cs and LuaBehaviourRuntime.cc ):
//
//     auto Turret::Fire() -> mikoto::script::Coroutine {
//         for ( int shot{}; shot < 3; ++shot ) {
//             Shoot();
//             co_await mikoto::script::WaitForSeconds{ 0.5f };
//         }
//     }
//
//     StartCoroutine( *this, Fire() );
//
// A coroutine runs to its first co_await at once, then resumes when its wait is over: after
// Update for frames, time and conditions, after FixedUpdate, or at the end of the frame. It
// stops when it returns, when StopCoroutine names it, or when its behaviour is destroyed or its
// actor deactivated.
// https://en.cppreference.com/w/cpp/language/coroutines

#include <coroutine>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "MikotoScriptApi.g.hh"

namespace mikoto::script {

    /** Where a frame resumes coroutines; the engine's BehaviourTick, same numbers. */
    enum class CoroutineTick : std::uint32_t {
        eAfterUpdate,
        eAfterFixedUpdate,
        eEndOfFrame,
    };

    /** Whether a coroutine has finished; shared by its handles. */
    struct CoroutineState {
        bool mDone{};
    };

    /** What a suspended coroutine waits for. */
    struct CoroutineWait {
        /** What a coroutine waits for. */
        enum class Kind : std::uint8_t {
            eNextFrame,
            eSeconds,
            eRealtime,
            eFixedUpdate,
            eEndOfFrame,
            eUntil,
            eWhile,
            eCoroutine,
        };

        Kind mKind{ Kind::eNextFrame };

        /**
         * The frame the coroutine suspended in: what waits for Update resumes in a later frame,
         * as Unity's yield return null does.
         */
        std::uint32_t mFrame{};

        double mWake{};
        std::function<bool()> mCondition{};
        std::shared_ptr<CoroutineState> mOther{};

        auto IsReady( CoroutineTick tick ) const -> bool {
            const bool afterUpdate{ tick == CoroutineTick::eAfterUpdate };

            if ( afterUpdate && Time::GetFrameCount() <= mFrame ) {
                return false;
            }

            switch ( mKind ) {
                case Kind::eNextFrame: return afterUpdate;
                case Kind::eSeconds: return afterUpdate && Time::GetElapsed() >= mWake;
                case Kind::eRealtime: return afterUpdate && Time::GetUnscaledElapsed() >= mWake;
                case Kind::eFixedUpdate: return tick == CoroutineTick::eAfterFixedUpdate;
                case Kind::eEndOfFrame: return tick == CoroutineTick::eEndOfFrame;
                case Kind::eUntil: return afterUpdate && mCondition();
                case Kind::eWhile: return afterUpdate && !mCondition();
                case Kind::eCoroutine: return !mOther || mOther->mDone;
            }

            return afterUpdate;
        }
    };

    class Coroutine;
    class CoroutineHandle;

    /** The coroutine's frame: what it waits for, and who runs it. */
    struct CoroutinePromise {
        CoroutineWait mWait{};
        const Behaviour *mOwner{};
        std::exception_ptr mError{};

        auto get_return_object() -> Coroutine;

        auto initial_suspend() noexcept -> std::suspend_always {
            return {};
        }

        auto final_suspend() noexcept -> std::suspend_always {
            return {};
        }

        auto return_void() noexcept -> void {
        }

        auto unhandled_exception() noexcept -> void {
            mError = std::current_exception();
        }
    };

    /** A coroutine not yet started: what a coroutine function returns. StartCoroutine takes it. */
    class Coroutine {
    public:
        using promise_type = CoroutinePromise;
        using Handle = std::coroutine_handle<CoroutinePromise>;

        explicit Coroutine( Handle handle ) : mHandle{ handle } {
        }

        Coroutine( Coroutine &&other ) noexcept : mHandle{ std::exchange( other.mHandle, {} ) } {
        }

        Coroutine( const Coroutine & ) = delete;

        auto operator=( Coroutine &&other ) noexcept -> Coroutine & {
            if ( this != &other ) {
                Reset();
                mHandle = std::exchange( other.mHandle, {} );
            }

            return *this;
        }

        auto operator=( const Coroutine & ) -> Coroutine & = delete;

        /** co_await Child(): runs the child as a coroutine of the same behaviour and waits for it. */
        auto operator co_await() && noexcept;

        /** Gives up the frame to the scheduler. */
        auto Release() -> Handle {
            return std::exchange( mHandle, {} );
        }

        ~Coroutine() {
            Reset();
        }

    private:
        // [Internal usage]
        auto Reset() -> void {
            if ( mHandle ) {
                mHandle.destroy();
                mHandle = {};
            }
        }

    private:
        Handle mHandle{};
    };

    inline auto CoroutinePromise::get_return_object() -> Coroutine {
        return Coroutine{ Coroutine::Handle::from_promise( *this ) };
    }

    /** A started coroutine: StopCoroutine takes it, and co_await on it waits until it ends. */
    class CoroutineHandle {
    public:
        CoroutineHandle() = default;

        explicit CoroutineHandle( std::shared_ptr<CoroutineState> state ) : mState{ std::move( state ) } {
        }

        auto IsDone() const -> bool {
            return !mState || mState->mDone;
        }

        auto GetState() const -> const std::shared_ptr<CoroutineState> & {
            return mState;
        }

        auto await_ready() const noexcept -> bool {
            return IsDone();
        }

        auto await_suspend( Coroutine::Handle waiting ) const noexcept -> void {
            waiting.promise().mWait = { .mKind = CoroutineWait::Kind::eCoroutine, .mOther = mState };
        }

        auto await_resume() const noexcept -> void {
        }

    private:
        std::shared_ptr<CoroutineState> mState{};
    };

    /** Runs the module's coroutines; the engine ticks it through the module's entry point. */
    class CoroutineScheduler final {
    public:
        static auto Start( const Behaviour &owner, Coroutine routine ) -> CoroutineHandle {
            auto handle{ routine.Release() };

            if ( !handle ) {
                return {};
            }

            handle.promise().mOwner = &owner;
            auto state{ std::make_shared<CoroutineState>() };
            GetRoutines().push_back( { .mOwner = &owner, .mWorld = owner.GetReference().mWorld, .mHandle = handle, .mState = state } );

            // As in Unity, a coroutine runs until its first wait before StartCoroutine returns.
            Resume( GetRoutines().back() );
            Compact();
            return CoroutineHandle{ state };
        }

        static auto Stop( const CoroutineHandle &handle ) -> void {
            for ( auto &routine: GetRoutines() ) {
                if ( routine.mState == handle.GetState() ) {
                    Finish( routine );
                }
            }
        }

        static auto StopAll( const Behaviour &owner ) -> void {
            for ( auto &routine: GetRoutines() ) {
                if ( routine.mOwner == &owner ) {
                    Finish( routine );
                }
            }

            Compact();
        }

        /** Resumes @p world's coroutines due at @p tick; true when any ran. */
        static auto Tick( std::uint64_t world, CoroutineTick tick ) -> bool {
            bool ran{};

            // Index loop: a resumed coroutine can start others, which append.
            for ( std::size_t index{}; index < GetRoutines().size(); ++index ) {
                auto &routine{ GetRoutines()[index] };

                if ( routine.mState->mDone || routine.mWorld != world ) {
                    continue;
                }

                if ( !IsOwnerActive( routine ) ) {
                    Finish( routine );
                    continue;
                }

                if ( routine.mHandle.promise().mWait.IsReady( tick ) ) {
                    Resume( routine );
                    ran = true;
                }
            }

            Compact();
            return ran;
        }

    private:
        // [Internal types]
        struct Routine {
            const Behaviour *mOwner{};
            std::uint64_t mWorld{};
            Coroutine::Handle mHandle{};
            std::shared_ptr<CoroutineState> mState{};
        };

        friend class Coroutine;

    private:
        // [Internal usage]
        static auto GetRoutines() -> std::vector<Routine> & {
            static std::vector<Routine> routines{};
            return routines;
        }

        // How many coroutines are running right now ( one can start or stop others ): finished
        // frames are only destroyed when none is.
        static auto GetRunning() -> int & {
            static int running{};
            return running;
        }

        // A deactivated or destroyed actor's coroutines stop; disabling the behaviour does not.
        static auto IsOwnerActive( const Routine &routine ) -> bool {
            try {
                return routine.mOwner->GetActor().GetActiveInHierarchy();
            }
            catch ( const ScriptError & ) {
                return false;
            }
        }

        static auto Resume( Routine &routine ) -> void {
            // Copied: resuming can append routines and move the vector.
            const auto handle{ routine.mHandle };
            const auto state{ routine.mState };
            handle.promise().mWait = {};
            ++GetRunning();
            handle.resume();
            --GetRunning();

            if ( handle.promise().mError ) {
                try {
                    std::rethrow_exception( std::exchange( handle.promise().mError, {} ) );
                }
                catch ( const std::exception &error ) {
                    Debug::LogError( std::string{ "coroutine: " } + error.what() );
                }
                catch ( ... ) {
                    Debug::LogError( "coroutine: unknown error" );
                }

                state->mDone = true;
                return;
            }

            if ( handle.done() ) {
                state->mDone = true;
                return;
            }

            handle.promise().mWait.mFrame = Time::GetFrameCount();
        }

        static auto Finish( Routine &routine ) -> void {
            routine.mState->mDone = true;
        }

        static auto Compact() -> void {
            if ( GetRunning() > 0 ) {
                return;
            }

            auto &routines{ GetRoutines() };

            for ( std::size_t index{}; index < routines.size(); ) {
                if ( routines[index].mState->mDone ) {
                    routines[index].mHandle.destroy();
                    routines.erase( routines.begin() + static_cast<std::ptrdiff_t>( index ) );
                }
                else {
                    ++index;
                }
            }
        }
    };

    inline auto Coroutine::operator co_await() && noexcept {
        struct Awaiter {
            Coroutine mChild;
            std::shared_ptr<CoroutineState> mState{};

            auto await_ready() const noexcept -> bool {
                return false;
            }

            // The child starts now under the waiting coroutine's behaviour; the parent waits for it.
            auto await_suspend( Coroutine::Handle waiting ) -> bool {
                const auto *owner{ waiting.promise().mOwner };
                const auto handle{ owner ? CoroutineScheduler::Start( *owner, std::move( mChild ) ) : CoroutineHandle{} };

                if ( handle.IsDone() ) {
                    return false;
                }

                waiting.promise().mWait = { .mKind = CoroutineWait::Kind::eCoroutine, .mOther = handle.GetState() };
                return true;
            }

            auto await_resume() const noexcept -> void {
            }
        };

        return Awaiter{ std::move( *this ) };
    }

    /** The awaitables' shared shape: suspend and set the coroutine's wait. */
    template<typename Derived>
    struct CoroutineAwaitable {
        auto await_ready() const noexcept -> bool {
            return false;
        }

        auto await_suspend( Coroutine::Handle waiting ) const -> void {
            waiting.promise().mWait = static_cast<const Derived &>( *this ).MakeWait();
        }

        auto await_resume() const noexcept -> void {
        }
    };

    /** Waits one frame ( Unity's yield return null ). */
    struct NextFrame : CoroutineAwaitable<NextFrame> {
        auto MakeWait() const -> CoroutineWait {
            return {};
        }
    };

    /** Waits this many seconds of scaled time ( Time.Elapsed ). */
    struct WaitForSeconds : CoroutineAwaitable<WaitForSeconds> {
        float mSeconds{};

        explicit WaitForSeconds( float seconds ) : mSeconds{ seconds } {
        }

        auto MakeWait() const -> CoroutineWait {
            return { .mKind = CoroutineWait::Kind::eSeconds, .mWake = Time::GetElapsed() + mSeconds };
        }
    };

    /** Waits this many seconds of real time, whatever the time scale. */
    struct WaitForSecondsRealtime : CoroutineAwaitable<WaitForSecondsRealtime> {
        float mSeconds{};

        explicit WaitForSecondsRealtime( float seconds ) : mSeconds{ seconds } {
        }

        auto MakeWait() const -> CoroutineWait {
            return { .mKind = CoroutineWait::Kind::eRealtime, .mWake = Time::GetUnscaledElapsed() + mSeconds };
        }
    };

    /** Waits for the next physics step's FixedUpdate. */
    struct WaitForFixedUpdate : CoroutineAwaitable<WaitForFixedUpdate> {
        auto MakeWait() const -> CoroutineWait {
            return { .mKind = CoroutineWait::Kind::eFixedUpdate };
        }
    };

    /** Waits for the end of the frame, after LateUpdate. */
    struct WaitForEndOfFrame : CoroutineAwaitable<WaitForEndOfFrame> {
        auto MakeWait() const -> CoroutineWait {
            return { .mKind = CoroutineWait::Kind::eEndOfFrame };
        }
    };

    /** Waits until the condition holds, checked after each Update. */
    struct WaitUntil : CoroutineAwaitable<WaitUntil> {
        std::function<bool()> mCondition{};

        explicit WaitUntil( std::function<bool()> condition ) : mCondition{ std::move( condition ) } {
        }

        auto MakeWait() const -> CoroutineWait {
            return { .mKind = CoroutineWait::Kind::eUntil, .mCondition = mCondition };
        }
    };

    /** Waits while the condition holds, checked after each Update. */
    struct WaitWhile : CoroutineAwaitable<WaitWhile> {
        std::function<bool()> mCondition{};

        explicit WaitWhile( std::function<bool()> condition ) : mCondition{ std::move( condition ) } {
        }

        auto MakeWait() const -> CoroutineWait {
            return { .mKind = CoroutineWait::Kind::eWhile, .mCondition = mCondition };
        }
    };

    /** Starts @p routine as a coroutine of @p owner ( Unity's StartCoroutine ). */
    inline auto StartCoroutine( const Behaviour &owner, Coroutine routine ) -> CoroutineHandle {
        return CoroutineScheduler::Start( owner, std::move( routine ) );
    }

    inline auto StopCoroutine( const CoroutineHandle &handle ) -> void {
        CoroutineScheduler::Stop( handle );
    }

    inline auto StopAllCoroutines( const Behaviour &owner ) -> void {
        CoroutineScheduler::StopAll( owner );
    }

}// namespace mikoto::script

#endif// MIKOTO_SCRIPT_COROUTINE_HH
