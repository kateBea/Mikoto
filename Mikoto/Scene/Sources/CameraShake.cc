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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Core/Profiler.hh>

#include <Scene/Camera.hh>
#include <Scene/CameraShake.hh>

namespace mikoto::scene {

    // Channels are numbered per layer for their noise and phases: location 0-2, rotation 3-5,
    // field of view 6; each layer takes the next block, so layers never share a stream.
    static constexpr core::u32 kChannelsPerLayer{ 8 };
    static constexpr core::u32 kRotationChannel{ kCameraShakeAxes };
    static constexpr core::u32 kFieldOfViewChannel{ 2 * kCameraShakeAxes };

    // A u32 hash with good avalanche ( Chris Wellons' lowbias32 ).
    // https://nullprogram.com/blog/2018/07/31/
    MKT_NODISCARD static auto Hash( core::u32 value ) -> core::u32 {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        value ^= value >> 16;
        return value;
    }

    // A value in [-1, 1] fixed by the seed, the channel and the step.
    MKT_NODISCARD static auto RandomSigned( core::u32 seed, core::u32 channel, core::i64 step ) -> core::f32 {
        constexpr core::f32 kToUnit{ 1.0f / 4294967295.0f };
        const auto bits{ Hash( seed ^ Hash( channel * 0x9e3779b9u ^ Hash( static_cast<core::u32>( step ) ) ) ) };
        return static_cast<core::f32>( bits ) * kToUnit * 2.0f - 1.0f;
    }

    // Perlin's smootherstep, 6t^5 - 15t^4 + 10t^3: flat at both ends, so joins don't kink.
    MKT_NODISCARD static auto Smootherstep( core::f32 t ) -> core::f32 {
        return t * t * t * ( t * ( t * 6.0f - 15.0f ) + 10.0f );
    }

    // Unreal's Perlin shake: random points Frequency times a second, eased into each other.
    MKT_NODISCARD static auto PerlinNoise( const CameraShakeChannel &channel, core::f64 time, core::u32 seed, core::u32 index ) -> core::f32 {
        if ( channel.mAmplitude == 0.0f ) {
            return 0.0f;
        }

        const auto x{ time * static_cast<core::f64>( channel.mFrequency ) };
        const auto step{ static_cast<core::i64>( std::floor( x ) ) };
        const auto t{ static_cast<core::f32>( x - static_cast<core::f64>( step ) ) };
        return channel.mAmplitude * glm::mix( RandomSigned( seed, index, step ), RandomSigned( seed, index, step + 1 ), Smootherstep( t ) );
    }

    // A sine of Frequency cycles a second, from a phase the seed picks:  A sin( 2 pi f t + phi ).
    MKT_NODISCARD static auto Wave( const CameraShakeChannel &channel, core::f64 time, core::u32 seed, core::u32 index ) -> core::f32 {
        if ( channel.mAmplitude == 0.0f ) {
            return 0.0f;
        }

        const auto phase{ static_cast<core::f64>( RandomSigned( seed, index, 0 ) ) * glm::pi<core::f64>() };
        return channel.mAmplitude * static_cast<core::f32>( std::sin( glm::two_pi<core::f64>() * static_cast<core::f64>( channel.mFrequency ) * time + phase ) );
    }

    // Keys blended linearly in time; past the last key the motion loops.
    MKT_NODISCARD static auto Keyframes( const eastl::vector<CameraShakeKey> &keys, core::f64 time ) -> CameraShakeOffset {
        if ( keys.empty() ) {
            return {};
        }

        const auto toOffset{ []( const CameraShakeKey &key ) {
            return CameraShakeOffset{ .mLocation = key.mLocation, .mRotation = key.mRotation, .mFieldOfView = key.mFieldOfView };
        } };

        const auto length{ static_cast<core::f64>( keys.back().mTime ) };

        if ( keys.size() == 1 || length <= 0.0 ) {
            return toOffset( keys.front() );
        }

        const auto local{ static_cast<core::f32>( std::fmod( time, length ) ) };
        const auto next{ eastl::find_if( keys.begin(), keys.end(), [local]( const CameraShakeKey &key ) { return key.mTime > local; } ) };

        if ( next == keys.begin() ) {
            return toOffset( keys.front() );
        }

        if ( next == keys.end() ) {
            return toOffset( keys.back() );
        }

        const auto &a{ *( next - 1 ) };
        const auto &b{ *next };
        const auto span{ b.mTime - a.mTime };
        const auto t{ span > 0.0f ? ( local - a.mTime ) / span : 1.0f };

        return CameraShakeOffset{
            .mLocation = glm::mix( a.mLocation, b.mLocation, t ),
            .mRotation = glm::mix( a.mRotation, b.mRotation, t ),
            .mFieldOfView = glm::mix( a.mFieldOfView, b.mFieldOfView, t ),
        };
    }

    MKT_NODISCARD static auto EvaluateLayer( const CameraShakeLayer &layer, core::f64 time, core::u32 seed, core::u32 base ) -> CameraShakeOffset {
        if ( layer.mPattern == CameraShakePattern::eKeyframes ) {
            return Keyframes( layer.mKeys, time );
        }

        const auto sample{ layer.mPattern == CameraShakePattern::eWave ? &Wave : &PerlinNoise };
        CameraShakeOffset offset{};

        for ( core::u32 axis{}; axis < kCameraShakeAxes; ++axis ) {
            offset.mLocation[axis] = sample( layer.mLocation[axis], time, seed, base + axis );
            offset.mRotation[axis] = sample( layer.mRotation[axis], time, seed, base + kRotationChannel + axis );
        }

        offset.mFieldOfView = sample( layer.mFieldOfView, time, seed, base + kFieldOfViewChannel );
        return offset;
    }

    auto CameraShake::Sanitize() -> void {
        mDuration = glm::max( mDuration, 0.0f );
        mBlendIn = glm::max( mBlendIn, 0.0f );
        mBlendOut = glm::max( mBlendOut, 0.0f );

        for ( auto &layer: mLayers ) {
            if ( static_cast<core::u32>( layer.mPattern ) >= static_cast<core::u32>( CameraShakePattern::eCount ) ) {
                layer.mPattern = CameraShakePattern::ePerlinNoise;
            }

            for ( auto *channels: { &layer.mLocation, &layer.mRotation } ) {
                for ( auto &channel: *channels ) {
                    channel.mFrequency = glm::max( channel.mFrequency, 0.0f );
                }
            }

            layer.mFieldOfView.mFrequency = glm::max( layer.mFieldOfView.mFrequency, 0.0f );

            for ( auto &key: layer.mKeys ) {
                key.mTime = glm::max( key.mTime, 0.0f );
            }

            eastl::stable_sort( layer.mKeys.begin(), layer.mKeys.end(), []( const CameraShakeKey &a, const CameraShakeKey &b ) { return a.mTime < b.mTime; } );
        }
    }

    auto CameraShakeOffset::operator+=( const CameraShakeOffset &other ) -> CameraShakeOffset & {
        mLocation += other.mLocation;
        mRotation += other.mRotation;
        mFieldOfView += other.mFieldOfView;
        return *this;
    }

    auto CameraShakeOffset::operator*( core::f32 scale ) const -> CameraShakeOffset {
        return { .mLocation = mLocation * scale, .mRotation = mRotation * scale, .mFieldOfView = mFieldOfView * scale };
    }

    auto CameraShakeOffset::IsZero() const -> bool {
        return mLocation == core::float3{} && mRotation == core::float3{} && mFieldOfView == 0.0f;
    }

    auto MakeDefaultCameraShake() -> CameraShake {
        CameraShakeLayer layer{};
        layer.mLocation = { { { 0.04f, 14.0f }, { 0.04f, 14.0f }, { 0.0f, 14.0f } } };
        layer.mRotation = { { { 1.2f, 12.0f }, { 1.2f, 12.0f }, { 0.8f, 10.0f } } };
        return CameraShake{ .mLayers = { layer }, .mDuration = 0.6f, .mBlendIn = 0.05f, .mBlendOut = 0.35f };
    }

    // A shaken field of view stays a usable lens.
    static constexpr core::f32 kMinShakenFieldOfView{ 1.0f };
    static constexpr core::f32 kMaxShakenFieldOfView{ 170.0f };

    // The fade in from the start and out to the end:  min( t / in, ( end - t ) / out ), eased.
    MKT_NODISCARD static auto Envelope( const CameraShake &shake, core::f64 time, core::f64 stopAt ) -> core::f32 {
        auto weight{ shake.mBlendIn > 0.0f ? glm::clamp( static_cast<core::f32>( time ) / shake.mBlendIn, 0.0f, 1.0f ) : 1.0f };

        for ( const auto end: { shake.mDuration > 0.0f ? static_cast<core::f64>( shake.mDuration ) : -1.0, stopAt } ) {
            if ( end < 0.0 ) {
                continue;
            }

            const auto left{ static_cast<core::f32>( end - time ) };
            weight = glm::min( weight, shake.mBlendOut > 0.0f ? glm::clamp( left / shake.mBlendOut, 0.0f, 1.0f ) : ( left > 0.0f ? 1.0f : 0.0f ) );
        }

        return Smootherstep( weight );
    }

    auto EvaluateCameraShake( const CameraShake &shake, core::f64 time, core::u32 seed ) -> CameraShakeOffset {
        CameraShakeOffset offset{};

        for ( core::u32 index{}; index < shake.mLayers.size(); ++index ) {
            offset += EvaluateLayer( shake.mLayers[index], time, seed, index * kChannelsPerLayer );
        }

        return offset * Envelope( shake, time, -1.0 );
    }

    // Moved along its own axes, then turned: yaw about up, pitch about right, roll about the view
    // axis ( local -Z ), so a positive roll leans the view right like the spring arm's.
    auto ApplyCameraShake( const core::float4x4 &pose, const CameraShakeOffset &offset ) -> core::float4x4 {
        if ( offset.IsZero() ) {
            return pose;
        }

        const auto rotation{ glm::angleAxis( glm::radians( offset.mRotation.y ), core::float3{ 0.0f, 1.0f, 0.0f } ) *
                             glm::angleAxis( glm::radians( offset.mRotation.x ), core::float3{ 1.0f, 0.0f, 0.0f } ) *
                             glm::angleAxis( glm::radians( offset.mRotation.z ), core::float3{ 0.0f, 0.0f, -1.0f } ) };
        return glm::translate( pose, offset.mLocation ) * glm::mat4_cast( rotation );
    }

    auto ApplyCameraShake( Camera &camera, const core::float4x4 &pose, const CameraShakeOffset &offset ) -> void {
        camera.SetRenderPose( ApplyCameraShake( pose, offset ) );

        if ( offset.mFieldOfView != 0.0f && !camera.IsOrthographic() ) {
            camera.SetFieldOfView( glm::clamp( camera.GetFOV() + offset.mFieldOfView, kMinShakenFieldOfView, kMaxShakenFieldOfView ) );
        }
    }

    auto CameraShakePlayer::Play( const CameraShake &shake, core::f32 scale, core::u64 source ) -> void {
        auto copy{ shake };
        copy.Sanitize();
        mInstances.push_back( Instance{ .mShake = eastl::move( copy ), .mScale = scale, .mSource = source, .mSeed = Hash( mNextSeed++ ) } );
    }

    auto CameraShakePlayer::Stop( core::u64 source, bool immediately ) -> void {
        for ( auto &instance: mInstances ) {
            if ( instance.mSource == source ) {
                instance.mStopRequested = true;
                instance.mScale = immediately ? 0.0f : instance.mScale;
            }
        }
    }

    auto CameraShakePlayer::StopAll( bool immediately ) -> void {
        for ( auto &instance: mInstances ) {
            instance.mStopRequested = true;
            instance.mScale = immediately ? 0.0f : instance.mScale;
        }
    }

    auto CameraShakePlayer::IsPlaying( core::u64 source ) const -> bool {
        return eastl::any_of( mInstances.begin(), mInstances.end(), [source]( const Instance &instance ) { return instance.mSource == source; } );
    }

    auto CameraShakePlayer::GetCount() const -> core::usize {
        return mInstances.size();
    }

    auto CameraShakePlayer::Update( core::f64 now, const Attenuation &attenuation ) -> void {
        MKT_BEGIN_PROFILER();
        mOffset = {};

        for ( auto &instance: mInstances ) {
            if ( instance.mStart < 0.0 ) {
                instance.mStart = now;
            }

            const auto time{ now - instance.mStart };

            // A stop fades out over the blend out from where the shake is now.
            if ( instance.mStopRequested && instance.mStopAt < 0.0 ) {
                instance.mStopAt = time + static_cast<core::f64>( instance.mShake.mBlendOut );
            }
        }

        // Finished: past the duration, past a requested stop, or stopped at once ( scale 0 ).
        mInstances.erase( eastl::remove_if( mInstances.begin(), mInstances.end(),
                              [now]( const Instance &instance ) {
                                  const auto time{ now - instance.mStart };
                                  const bool ended{ instance.mShake.mDuration > 0.0f && time >= static_cast<core::f64>( instance.mShake.mDuration ) };
                                  return ended || ( instance.mStopAt >= 0.0 && time >= instance.mStopAt ) || instance.mScale == 0.0f;
                              } ),
            mInstances.end() );

        for ( const auto &instance: mInstances ) {
            const auto time{ now - instance.mStart };
            const auto reach{ instance.mSource != 0 && attenuation ? attenuation( instance.mSource ) : 1.0f };

            if ( reach <= 0.0f ) {
                continue;
            }

            CameraShakeOffset offset{};

            for ( core::u32 index{}; index < instance.mShake.mLayers.size(); ++index ) {
                offset += EvaluateLayer( instance.mShake.mLayers[index], time, instance.mSeed, index * kChannelsPerLayer );
            }

            mOffset += offset * ( Envelope( instance.mShake, time, instance.mStopAt ) * instance.mScale * reach );
        }
    }

    auto CameraShakePlayer::GetOffset() const -> const CameraShakeOffset & {
        return mOffset;
    }

    auto CameraShakePlayer::Clear() -> void {
        mInstances.clear();
        mOffset = {};
    }
}// namespace mikoto::scene
