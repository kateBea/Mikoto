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


#include <EASTL/algorithm.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>
#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Sequencer/Tweens.hh>

namespace mikoto::sequencer {

    using namespace mikoto::core;

    // How far eBack goes past its end: about a tenth of the way.
    static constexpr f32 kOvershoot{ 1.70158f };

    // Four arcs, each lower and shorter than the last ( Penner's bounce ).
    static auto Bounce( f32 share ) -> f32 {
        static constexpr f32 kSteepness{ 7.5625f };
        static constexpr f32 kLength{ 2.75f };

        if ( share < 1.0f / kLength ) {
            return kSteepness * share * share;
        }

        if ( share < 2.0f / kLength ) {
            share -= 1.5f / kLength;
            return kSteepness * share * share + 0.75f;
        }

        if ( share < 2.5f / kLength ) {
            share -= 2.25f / kLength;
            return kSteepness * share * share + 0.9375f;
        }

        share -= 2.625f / kLength;
        return kSteepness * share * share + 0.984375f;
    }

    auto Ease( const TweenEase ease, f32 share ) -> f32 {
        share = glm::clamp( share, 0.0f, 1.0f );
        const auto left{ 1.0f - share };

        switch ( ease ) {
            case TweenEase::eIn: return share * share * share;
            case TweenEase::eOut: return 1.0f - left * left * left;
            case TweenEase::eInOut: return share < 0.5f ? 4.0f * share * share * share : 1.0f - 4.0f * left * left * left;
            case TweenEase::eBack: return 1.0f - left * left * ( ( kOvershoot + 1.0f ) * left - kOvershoot );
            case TweenEase::eBounce: return Bounce( share );
            case TweenEase::eElastic: {
                static constexpr f32 kDamping{ 10.0f };
                static constexpr f32 kSwings{ 10.0f };
                static constexpr f32 kPhase{ 0.75f };

                if ( share == 0.0f || share == 1.0f ) {
                    return share;
                }

                return glm::exp2( -kDamping * share ) * glm::sin( ( kSwings * share - kPhase ) * glm::two_pi<f32>() / 3.0f ) + 1.0f;
            }
            default: return share;
        }
    }

    static auto Read( const Tween &tween, scene::Actor &actor, TweenValue &value ) -> bool {
        const auto &transform{ actor.GetComponent<scene::TransformComponent>() };

        switch ( tween.mTarget ) {
            case TweenTarget::ePosition: value = { transform.GetTranslation(), 0.0 }; return true;
            case TweenTarget::eScale: value = { transform.GetScale(), 0.0f }; return true;
            case TweenTarget::eRotation: {
                const auto rotation{ transform.GetRotationQuat() };
                value = { rotation.x, rotation.y, rotation.z, rotation.w };
                return true;
            }
            default: break;
        }

        float4 channels{};

        if ( !TryRead( *tween.mProperty, actor, channels ) ) {
            return false;
        }

        value = TweenValue{ channels };
        return true;
    }

    static auto Write( const Tween &tween, scene::Actor &actor, const TweenValue &from, const f32 share ) -> void {
        auto &transform{ actor.GetComponent<scene::TransformComponent>() };
        const auto value{ glm::mix( from, tween.mTo, static_cast<f64>( share ) ) };

        switch ( tween.mTarget ) {
            case TweenTarget::ePosition: transform.SetTranslation( double3{ value } ); return;
            case TweenTarget::eScale: transform.SetScale( float3{ value } ); return;
            case TweenTarget::eRotation: {
                const auto toRotation{ []( const TweenValue &channels ) { return quat{ float4{ channels }.w, float4{ channels }.x, float4{ channels }.y, float4{ channels }.z }; } };
                transform.SetRotation( glm::normalize( glm::slerp( toRotation( from ), toRotation( tween.mTo ), share ) ) );
                return;
            }
            default: break;
        }

        // A switch waits for the end.
        ( void )TryWrite( *tween.mProperty, actor, tween.mProperty->IsContinuous() ? float4{ value } : float4{ share < 1.0f ? from : tween.mTo } );
    }

    auto Tweens::Start( const Tween &tween ) -> u32 {
        eastl::erase_if( mRunning, [&tween]( const Running &other ) {
            return other.mTween.mActor == tween.mActor && other.mTween.mTarget == tween.mTarget && other.mTween.mProperty == tween.mProperty;
        } );
        mRunning.push_back( {
            .mID = mNextID,
            .mTween = tween,
        } );

        return mNextID++;
    }

    auto Tweens::Stop( const u32 id ) -> void {
        eastl::erase_if( mRunning, [id]( const Running &running ) { return running.mID == id; } );
    }

    auto Tweens::StopActor( const u64 actor ) -> void {
        eastl::erase_if( mRunning, [actor]( const Running &running ) { return running.mTween.mActor == actor; } );
    }

    auto Tweens::Clear() -> void {
        mRunning.clear();
    }

    auto Tweens::IsRunning( const u32 id ) const -> bool {
        return eastl::any_of( mRunning.begin(), mRunning.end(), [id]( const Running &running ) { return running.mID == id; } );
    }

    auto Tweens::Update( scene::World &world, const f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        const scripting::ScriptContext::Scope scope{ world };

        eastl::erase_if( mRunning, [&]( Running &running ) {
            auto *actor{ world.FindByID( running.mTween.mActor ) };

            if ( !actor || ( !running.mStarted && !Read( running.mTween, *actor, running.mFrom ) ) ) {
                return true;
            }

            running.mStarted = true;
            running.mElapsed += seconds;
            const auto done{ running.mElapsed >= running.mTween.mSeconds };
            Write( running.mTween, *actor, running.mFrom, done ? 1.0f : Ease( running.mTween.mEase, running.mElapsed / running.mTween.mSeconds ) );

            return done;
        } );
    }

}// namespace mikoto::sequencer
