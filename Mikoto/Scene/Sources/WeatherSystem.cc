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


#include <cmath>

#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Systems/WeatherSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace core;

    static constexpr f32 kSecondsPerHour{ 3'600.0f };
    static constexpr f32 kSkyDistance{ 500.0f }; // what is farther up keeps no rain away

    // What a surface holds, in millimetres of water: a film until it is wet, hollows until they are full.
    static constexpr f32 kWaterFilm{ 0.3f };
    static constexpr f32 kPuddleDepth{ 8.0f };
    static constexpr f32 kPuddleDrying{ 4.0f };// times longer than a street
    static constexpr f32 kWarmDrying{ 0.04f }; // faster per degree above 15

    // A millimetre of water is about a centimetre of fresh snow. It melts by 4 mm of water a day and degree.
    // https://en.wikipedia.org/wiki/Degree_day
    static constexpr f32 kSnowPerWater{ 0.01f };
    static constexpr f32 kMeltPerHourAndDegree{ 4.0f / 24.0f * kSnowPerWater };

    // Metres per second. Atlas, Srivastava and Sekhon 1973 for drops of the mean size of a shower; flakes float.
    static constexpr f32 kRainSpeed{ 7.0f };
    static constexpr f32 kSnowSpeed{ 1.3f };

    // Lightning: in the middle of its light it is as bright as a clear day on the ground.
    static constexpr f32 kStrikeHeight{ 400.0f };
    static constexpr f32 kStrikeNearest{ 300.0f };
    static constexpr f32 kStrikeFarthest{ 2'500.0f };
    static constexpr f32 kStrikeRange{ 6'000.0f };
    static constexpr f32 kStrikeLumens{ 2.0e10f };
    static constexpr float3 kStrikeColor{ 0.72f, 0.82f, 1.0f };
    static constexpr f64 kStrikeSeconds{ 0.45 };

    // A strike is a few strokes within half a second.
    static auto GetStrikeBrightness( const f64 seconds ) -> f32 {
        const auto stroke{ [seconds]( const f64 begin, const f64 length, const f32 strength ) {
            return seconds >= begin ? strength * static_cast<f32>( std::exp( -( seconds - begin ) / length ) ) : 0.0f;
        } };
        return stroke( 0.0, 0.04, 1.0f ) + stroke( 0.09, 0.03, 0.6f ) + stroke( 0.2, 0.07, 0.8f );
    }

    auto IsSheltered( const World &world, const float3 &position ) -> bool {
        const auto *physics{ world.GetPhysics() };
        const auto &fall{ world.GetWeather().GetFallVelocity() };

        if ( !physics || glm::length( fall ) <= 0.0f ) {
            return false;
        }

        return physics->CastRay( physics::RayCast{ position, -glm::normalize( fall ) * kSkyDistance }, true ).HasHit();
    }

    static auto ChangeGround( const WeatherComponent &weather, const WeatherState &state, WeatherGround &ground, const f32 seconds ) -> void {
        const auto hours{ seconds * weather.mGroundSpeed / kSecondsPerHour };
        const auto snow{ state.mPrecipitation * state.GetSnowShare() * hours };
        const auto rain{ state.mPrecipitation * hours - snow };
        const auto melted{ glm::min( glm::max( state.mTemperature, 0.0f ) * kMeltPerHourAndDegree * hours, ground.mSnowDepth ) };
        const auto water{ rain + melted / kSnowPerWater };

        ground.mSnowDepth = glm::max( ground.mSnowDepth + snow * kSnowPerWater - melted, 0.0f );

        // Nothing dries while it rains, or below snow.
        const auto isDrying{ state.mPrecipitation <= 0.0f && ground.mSnowDepth <= 0.0f };
        const auto warmth{ glm::max( 1.0f + kWarmDrying * ( state.mTemperature - 15.0f ), 0.1f ) };
        const auto dried{ isDrying ? hours * 60.0f * warmth / weather.mDryingMinutes : 0.0f };
        ground.mPuddles = glm::clamp( ground.mPuddles + water / kPuddleDepth - dried / kPuddleDrying, 0.0f, 1.0f );
        ground.mWetness = glm::clamp( ground.mWetness + water / kWaterFilm - dried, 0.0f, 1.0f );
    }

    auto WeatherSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eSimulation;
    }

    auto WeatherSystem::OnStateChanged( World &world, const WorldState previous, const WorldState next ) -> void {
        mSecondsToStrike = -1.0f;
        mFlash = 0;

        if ( previous != WorldState::eIdle && next != WorldState::eIdle ) {
            return;
        }

        for ( auto [entity, weather]: world.GetRegistry().view<WeatherComponent>().each() ) {
            weather.mTransition = {};
            weather.mLiveGround = weather.mGround;
        }
    }

    auto WeatherSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        const bool isPlaying{ frame.mState != WorldState::eIdle };
        const auto delta{ frame.mTime.mDelta };

        struct Entry {
            i32 mPriority{};
            u64 mActor{};
            WeatherZone mZone{};
        };

        eastl::vector<Entry> entries{};

        for ( auto [entity, tag, transform, weather]: world.GetRegistry().view<TagComponent, TransformComponent, WeatherComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            auto &transition{ weather.mTransition };
            transition.mPassed = glm::min( transition.mPassed + delta, transition.mSeconds );
            const auto share{ transition.mSeconds > 0.0f ? transition.mPassed / transition.mSeconds : 1.0f };
            const auto state{ Mix( transition.mFrom, weather.mState, glm::smoothstep( 0.0f, 1.0f, share ) ) };

            if ( !isPlaying ) {
                weather.mLiveGround = weather.mGround;
            }
            else if ( weather.mChangesGround ) {
                ChangeGround( weather, state, weather.mLiveGround, delta );
            }

            // Boxes keep their metres: the actor's scale goes into their size.
            const auto &pose{ transform.GetWorldTransform() };
            const float3 scale{ glm::length( float3{ pose[0] } ), glm::length( float3{ pose[1] } ), glm::length( float3{ pose[2] } ) };
            const auto rigid{ pose * glm::scale( float4x4{ 1.0f }, 1.0f / glm::max( scale, float3{ 1e-6f } ) ) };

            entries.push_back( {
                .mPriority = weather.mIsEverywhere ? std::numeric_limits<i32>::min() : weather.mPriority,
                .mActor = tag.GetGuid(),
                .mZone = {
                    .mIsEverywhere = weather.mIsEverywhere,
                    .mWorldToBox = glm::inverse( rigid ),
                    .mHalfSize = 0.5f * weather.mSize * scale,
                    .mBlendDistance = weather.mBlendDistance,
                    .mState = state,
                    .mGround = weather.mLiveGround,
                },
            } );
        }

        eastl::sort( entries.begin(), entries.end(), []( const Entry &a, const Entry &b ) {
            return a.mPriority != b.mPriority ? a.mPriority < b.mPriority : a.mActor < b.mActor;
        } );

        eastl::vector<WeatherZone> zones{};

        for ( const auto &entry: entries ) {
            zones.push_back( entry.mZone );
        }

        auto &weather{ world.GetWeather() };
        weather.SetZones( eastl::move( zones ) );

        const auto *camera{ world.GetMainCamera() };
        const auto place{ camera ? float3{ camera->GetComponent<TransformComponent>().GetWorldTransform()[3] } : float3{ 0.0f } };
        const auto here{ weather.GetStateAt( place ) };
        const auto speed{ glm::mix( kRainSpeed, kSnowSpeed, here.GetSnowShare() ) };
        weather.SetFallVelocity( world.GetWindField().SamplePrevailing( place ) + float3{ 0.0f, -speed, 0.0f } );

        if ( isPlaying ) {
            UpdateLightning( frame, here.mLightningPerMinute );
        }
    }

    auto WeatherSystem::UpdateLightning( WorldFrame &frame, const f32 perMinute ) -> void {
        auto &world{ frame.mWorld };
        auto &weather{ world.GetWeather() };
        const auto now{ frame.mTime.mPreviewTime };
        const auto since{ now - weather.GetStrike().mTime };
        auto *flash{ mFlash != 0 ? world.FindByID( mFlash ) : nullptr };

        // The lamp lives as long as the strike.
        if ( flash ) {
            if ( since > kStrikeSeconds ) {
                world.RemoveActor( mFlash );
                mFlash = 0;
            }
            else {
                flash->GetComponent<LightComponent>().Get<graphics::PointLight>().SetIntensity( kStrikeLumens * GetStrikeBrightness( since ) );
            }
        }

        if ( perMinute <= 0.0f ) {
            mSecondsToStrike = -1.0f;
            return;
        }

        std::uniform_real_distribution<f32> random{ 0.0f, 1.0f };

        // Strikes know nothing of each other: the time between two of them falls off exponentially.
        if ( mSecondsToStrike < 0.0f ) {
            mSecondsToStrike = -std::log( 1.0f - 0.99f * random( mRandom ) ) * 60.0f / perMinute;
        }

        mSecondsToStrike -= frame.mTime.mDelta;

        if ( mSecondsToStrike > 0.0f || mFlash != 0 ) {
            return;
        }

        mSecondsToStrike = -1.0f;
        const auto *camera{ world.GetMainCamera() };
        const auto place{ camera ? float3{ camera->GetComponent<TransformComponent>().GetWorldTransform()[3] } : float3{ 0.0f } };
        const auto angle{ random( mRandom ) * glm::two_pi<f32>() };
        const auto distance{ glm::mix( kStrikeNearest, kStrikeFarthest, random( mRandom ) ) };
        const LightningStrike strike{
            .mPosition = place + float3{ std::cos( angle ) * distance, kStrikeHeight, std::sin( angle ) * distance },
            .mTime = now,
        };
        weather.SetStrike( strike );

        auto *actor{ world.CreateActor( "Lightning" ) };
        actor->GetComponent<TransformComponent>().SetTranslation( strike.mPosition );
        auto &light{ actor->AddComponent<LightComponent>() };
        light.SetActiveType( graphics::LightType::ePoint );
        auto &point{ light.Get<graphics::PointLight>() };
        point.SetColor( kStrikeColor );
        point.SetRadius( kStrikeRange );
        point.SetIntensity( kStrikeLumens * GetStrikeBrightness( 0.0 ) );
        point.SetIsShadowCaster( true );
        mFlash = actor->GetComponent<TagComponent>().GetGuid();

        // Clouds with bolts of their own flash with it.
        for ( auto [entity, tag, cloud]: world.GetRegistry().view<TagComponent, CloudComponent>().each() ) {
            if ( tag.IsActive() && cloud.GetLightning().mEnabled ) {
                cloud.TriggerLightning( frame.mTime.mSimulationTime );
            }
        }
    }
}// namespace mikoto::scene
