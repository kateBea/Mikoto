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

#include <glm/gtc/matrix_transform.hpp>

#include <entt/entt.hpp>

#include <Scene/Component.hh>
#include <Scene/Wind.hh>

namespace mikoto::scene {

    // Every constant below has a twin in base/Wind_Helpers.slang; change both together.
    static constexpr core::f32 kMinWindSpeed{ 0.001f };
    static constexpr core::f32 kMinFalloff{ 0.001f };
    static constexpr core::f32 kMinGustSize{ 0.1f };
    static constexpr core::f32 kDetailOctaveScale{ 2.03f };// Second gust octave: about twice as fine,
    static constexpr core::f32 kDetailOctaveWeight{ 0.35f };// and a third as strong.
    static constexpr core::f32 kSideLift{ 0.15f };          // Turbulence leans slightly upward.
    static constexpr core::u32 kTurbulenceSeed{ 0x9E3779B9u };// Decorrelates sway from gusts.
    static constexpr core::f32 kUnitFromHash{ 1.0f / 16777216.0f };

    // An area's volume maps to the unit cube or sphere; its wind reaches half of it, from the
    // centre ( CPU only: Reaches has no shader twin ).
    static constexpr core::f32 kAreaHalfExtent{ 0.5f };

    // Authoring limits applied when components become area records.
    static constexpr core::f32 kMaxGustRate{ 4.0f };
    static constexpr core::f32 kMaxGustSize{ 1000.0f };
    static constexpr core::f32 kMaxTurbulence{ 20.0f };
    static constexpr core::f32 kMinAreaExtent{ 0.001f };
    static constexpr core::f32 kMinDeterminant{ 1e-9f };

    // PCG-style 3D integer hash (Jarzynski and Olano, "Hash Functions for GPU Rendering",
    // JCGT 2020), returning the top 24 bits as a value in [0, 1).
    MKT_NODISCARD static auto Hash01( core::uint3 v ) -> core::f32 {
        v = v * 1664525u + 1013904223u;
        v.x += v.y * v.z;
        v.y += v.z * v.x;
        v.z += v.x * v.y;
        v ^= v >> 16u;
        v.x += v.y * v.z;
        v.y += v.z * v.x;
        v.z += v.x * v.y;

        return static_cast<core::f32>( v.x >> 8u ) * kUnitFromHash;
    }

    // Value noise on the lattice ( x, z, t ) with quintic fades, in [0, 1].
    MKT_NODISCARD static auto ValueNoise( const core::float3 &p, const core::u32 seed ) -> core::f32 {
        const core::float3 cell{ glm::floor( p ) };
        const core::float3 f{ p - cell };
        const core::float3 u{ f * f * f * ( f * ( f * 6.0f - 15.0f ) + 10.0f ) };
        const core::uint3 base{ core::uint3{ glm::ivec3{ cell } } + core::uint3{ seed, 0u, 0u } };

        const auto corner{ [&]( const core::u32 x, const core::u32 y, const core::u32 z ) {
            return Hash01( base + core::uint3{ x, y, z } );
        } };

        const core::f32 x00{ glm::mix( corner( 0, 0, 0 ), corner( 1, 0, 0 ), u.x ) };
        const core::f32 x10{ glm::mix( corner( 0, 1, 0 ), corner( 1, 1, 0 ), u.x ) };
        const core::f32 x01{ glm::mix( corner( 0, 0, 1 ), corner( 1, 0, 1 ), u.x ) };
        const core::f32 x11{ glm::mix( corner( 0, 1, 1 ), corner( 1, 1, 1 ), u.x ) };

        return glm::mix( glm::mix( x00, x10, u.y ), glm::mix( x01, x11, u.y ), u.z );
    }

    // Two octaves of value noise, recentred to [-1, 1].
    MKT_NODISCARD static auto GustNoise( const core::float3 &p, const core::u32 seed ) -> core::f32 {
        const core::f32 broad{ ValueNoise( p, seed ) };
        const core::f32 detail{ ValueNoise( p * kDetailOctaveScale, seed + 1u ) };

        return ( broad + detail * kDetailOctaveWeight ) / ( 1.0f + kDetailOctaveWeight ) * 2.0f - 1.0f;
    }

    // One area at p and time t. With v its velocity, d = v / |v|, s a side vector across d,
    // L the gust size and f the evolution rate, gusts are noise scrolled downwind:
    //
    //   q = ( ( p.xz - v.xz t ) / L, f t )
    //   g = max( 0, 1 + a_gust N( q ) ),   l = N( q, seed' )
    //   wind = w ( v g + s l a_turbulence )
    //
    // Bounded areas fade in by w = smoothstep( 0, falloff, 1 - 2 |local| ).
    MKT_NODISCARD static auto SampleArea( const WindAreaData &area, const core::float3 &position, const core::f32 time ) -> core::float3 {
        core::f32 weight{ 1.0f };

        if ( area.mControl.x != static_cast<core::u32>( WindAreaShape::eDirectional ) ) {
            const core::float3 local{ area.mWorldToLocal * core::float4{ position, 1.0f } };
            const bool sphere{ area.mControl.x == static_cast<core::u32>( WindAreaShape::eSphere ) };
            const core::f32 distance{ 2.0f * ( sphere ? glm::length( local ) : glm::max( glm::abs( local.x ), glm::max( glm::abs( local.y ), glm::abs( local.z ) ) ) ) };

            if ( distance >= 1.0f ) {
                return {};
            }

            weight = glm::smoothstep( 0.0f, glm::max( area.mVelocityFalloff.w, kMinFalloff ), 1.0f - distance );
        }

        const core::float3 velocity{ area.mVelocityFalloff };
        const core::f32 speed{ glm::length( velocity ) };
        const core::float3 direction{ speed > kMinWindSpeed ? velocity / speed : core::float3{ 1.0f, 0.0f, 0.0f } };
        const core::float3 side{ glm::normalize( core::float3{ -direction.z, kSideLift, direction.x } ) };

        const core::float2 scrolled{ ( core::float2{ position.x, position.z } - core::float2{ velocity.x, velocity.z } * time ) / glm::max( area.mGusts.z, kMinGustSize ) };
        const core::float3 q{ scrolled.x, scrolled.y, time * area.mGusts.y };

        const core::f32 gust{ glm::max( 0.0f, 1.0f + area.mGusts.x * GustNoise( q, area.mControl.y ) ) };
        const core::f32 lateral{ GustNoise( q, area.mControl.y ^ kTurbulenceSeed ) };

        return ( velocity * gust + side * lateral * area.mGusts.w ) * weight;
    }

    // One emitter, with r the distance to its centre, R its radius and envelope
    // e = ( 1 - age / duration )^2 so it dies away smoothly:
    //
    //   radial:      ( p - c ) / r  S k e
    //   vortex:      ( a x ( p - c ) ) / |a x ( p - c )|  S k e
    //   directional: a S k e,   with k = ( 1 - r / R )^2 inside the radius.
    MKT_NODISCARD static auto SampleEmitter( const WindEmitterData &emitter, const core::float3 &position ) -> core::float3 {
        const core::float3 offset{ position - core::float3{ emitter.mPositionRadius } };
        const core::f32 distance{ glm::length( offset ) };
        const core::f32 radius{ emitter.mPositionRadius.w };

        if ( distance >= radius || emitter.mTiming.y <= 0.0f ) {
            return {};
        }

        const core::f32 reach{ 1.0f - distance / radius };
        const core::f32 life{ glm::clamp( 1.0f - emitter.mTiming.x / emitter.mTiming.y, 0.0f, 1.0f ) };
        const core::f32 speed{ emitter.mDirectionStrength.w * reach * reach * life * life };
        const core::float3 axis{ emitter.mDirectionStrength };

        switch ( static_cast<WindEmitterKind>( emitter.mControl.x ) ) {
            case WindEmitterKind::eRadial:
                return distance > kMinWindSpeed ? offset / distance * speed : core::float3{};

            case WindEmitterKind::eVortex: {
                const core::float3 swirl{ glm::cross( axis, offset ) };
                const core::f32 length{ glm::length( swirl ) };

                return length > kMinWindSpeed ? swirl / length * speed : core::float3{};
            }

            case WindEmitterKind::eDirectional:
                return axis * speed;
        }

        return {};
    }

    auto WindField::SetAreas( eastl::vector<WindAreaData> areas ) -> void {
        mAreas = eastl::move( areas );

        if ( mAreas.size() > kMaxWindAreas ) {
            mAreas.resize( kMaxWindAreas );
        }
    }

    auto WindField::AddEmitter( const WindEmitter &emitter ) -> void {
        const core::f32 length{ glm::length( emitter.mDirection ) };

        const WindEmitterData record{
            .mPositionRadius = { emitter.mPosition, glm::max( emitter.mRadius, kMinGustSize ) },
            .mDirectionStrength = { length > kMinWindSpeed ? emitter.mDirection / length : core::float3{ 0.0f, 1.0f, 0.0f }, emitter.mStrength },
            .mTiming = { 0.0f, glm::max( emitter.mDuration, kMinFalloff ), 0.0f, 0.0f },
            .mControl = { static_cast<core::u32>( emitter.mKind ), 0u, 0u, 0u },
        };

        if ( mEmitters.size() < kMaxWindEmitters ) {
            mEmitters.push_back( record );

            return;
        }

        const auto oldest{ eastl::max_element( mEmitters.begin(), mEmitters.end(), []( const auto &a, const auto &b ) {
            return a.mTiming.x < b.mTiming.x;
        } ) };

        *oldest = record;
    }

    auto WindField::Advance( const core::f32 time, const core::f32 delta ) -> void {
        mTime = time;

        for ( auto &emitter: mEmitters ) {
            emitter.mTiming.x += delta;
        }

        eastl::erase_if( mEmitters, []( const WindEmitterData &emitter ) {
            return emitter.mTiming.x >= emitter.mTiming.y;
        } );
    }

    auto WindField::Clear() -> void {
        mTime = 0.0f;
        mAreas.clear();
        mEmitters.clear();
    }

    auto WindField::Sample( const core::float3 &position ) const -> core::float3 {
        return Sample( position, mTime );
    }

    auto WindField::Sample( const core::float3 &position, const core::f32 time ) const -> core::float3 {
        core::float3 result{};

        for ( const auto &area: mAreas ) {
            result += SampleArea( area, position, time );
        }

        for ( const auto &emitter: mEmitters ) {
            result += SampleEmitter( emitter, position );
        }

        return result;
    }

    auto WindField::Reaches( const core::float3 &boundsMin, const core::float3 &boundsMax ) const -> bool {
        const core::float3 center{ ( boundsMin + boundsMax ) * 0.5f };
        const core::float3 halfSize{ ( boundsMax - boundsMin ) * 0.5f };

        for ( const auto &area: mAreas ) {
            if ( area.mControl.x == static_cast<core::u32>( WindAreaShape::eDirectional ) ) {
                return true;
            }

            // The box in the area's space: an affine map M takes it to a parallelepiped around
            // M c, bounded by |M| h ( the sum of each column's absolute value times that half size ).
            const core::float3 localCenter{ area.mWorldToLocal * core::float4{ center, 1.0f } };
            core::float3 localHalfSize{};

            for ( core::i32 column{}; column < 3; ++column ) {
                localHalfSize += glm::abs( core::float3{ area.mWorldToLocal[column] } ) * halfSize[column];
            }

            // Its nearest point to the area's centre, per axis; the area blows inside half the
            // unit cube or sphere ( SampleArea fades out at 2 |local| = 1 ).
            const core::float3 nearest{ glm::max( glm::abs( localCenter ) - localHalfSize, core::float3{ 0.0f } ) };
            const bool sphere{ area.mControl.x == static_cast<core::u32>( WindAreaShape::eSphere ) };
            const core::f32 distance{ sphere ? glm::length( nearest ) : glm::max( nearest.x, glm::max( nearest.y, nearest.z ) ) };

            if ( distance < kAreaHalfExtent ) {
                return true;
            }
        }

        for ( const auto &emitter: mEmitters ) {
            const core::float3 position{ emitter.mPositionRadius };
            const core::float3 nearest{ glm::clamp( position, boundsMin, boundsMax ) };

            if ( emitter.mTiming.y > 0.0f && glm::distance( nearest, position ) < emitter.mPositionRadius.w ) {
                return true;
            }
        }

        return false;
    }

    auto WindField::SamplePrevailing( const core::float3 &position ) const -> core::float3 {
        core::float3 result{};

        for ( const auto &area: mAreas ) {
            core::f32 weight{ 1.0f };

            if ( area.mControl.x != static_cast<core::u32>( WindAreaShape::eDirectional ) ) {
                const core::float3 local{ area.mWorldToLocal * core::float4{ position, 1.0f } };
                const bool sphere{ area.mControl.x == static_cast<core::u32>( WindAreaShape::eSphere ) };
                const core::f32 distance{ 2.0f * ( sphere ? glm::length( local ) : glm::max( glm::abs( local.x ), glm::max( glm::abs( local.y ), glm::abs( local.z ) ) ) ) };

                if ( distance >= 1.0f ) {
                    continue;
                }

                weight = glm::smoothstep( 0.0f, glm::max( area.mVelocityFalloff.w, kMinFalloff ), 1.0f - distance );
            }

            result += core::float3{ area.mVelocityFalloff } * weight;
        }

        return result;
    }

    auto WindField::GetTime() const -> core::f32 {
        return mTime;
    }

    auto WindField::GetHeader() const -> WindFieldHeader {
        return WindFieldHeader{
            .mTime = mTime,
            .mAreaCount = static_cast<core::u32>( mAreas.size() ),
            .mEmitterCount = static_cast<core::u32>( mEmitters.size() ),
        };
    }

    auto WindField::GetAreas() const -> const eastl::vector<WindAreaData> & {
        return mAreas;
    }

    auto WindField::GetEmitters() const -> const eastl::vector<WindEmitterData> & {
        return mEmitters;
    }

    auto WindField::IsCalm() const -> bool {
        return mAreas.empty() && mEmitters.empty();
    }

    auto CollectWindAreas( const entt::registry &registry ) -> eastl::vector<WindAreaData> {
        eastl::vector<entt::entity> entities{};

        for ( const auto entity: registry.view<WindAreaComponent, TransformComponent, TagComponent>() ) {
            if ( registry.get<TagComponent>( entity ).IsActive() && registry.get<WindAreaComponent>( entity ).IsEnabled() ) {
                entities.push_back( entity );
            }
        }

        // Stable order, so the area limit always keeps the same areas.
        eastl::sort( entities.begin(), entities.end(), [&]( auto a, auto b ) {
            return registry.get<TagComponent>( a ).GetGuid() < registry.get<TagComponent>( b ).GetGuid();
        } );

        eastl::vector<WindAreaData> areas{};

        for ( const auto entity: entities ) {
            if ( areas.size() == kMaxWindAreas ) {
                break;
            }

            const auto &source{ registry.get<WindAreaComponent>( entity ) };
            const auto transform{ registry.get<TransformComponent>( entity ).GetWorldTransform() };
            const auto volume{ glm::scale( transform, glm::max( source.GetDimensions(), core::float3{ kMinAreaExtent } ) ) };
            const core::f32 determinant{ glm::determinant( volume ) };

            if ( !std::isfinite( determinant ) || glm::abs( determinant ) < kMinDeterminant ) {
                continue;
            }

            // Rotate the authored velocity with the actor but keep its authored speed.
            core::float3 velocity{ glm::mat3{ transform } * source.GetVelocity() };
            const core::f32 transformedSpeed{ glm::length( velocity ) };

            if ( !std::isfinite( transformedSpeed ) ) {
                continue;
            }

            if ( transformedSpeed > kMinWindSpeed ) {
                velocity *= glm::length( source.GetVelocity() ) / transformedSpeed;
            }

            areas.push_back( WindAreaData{
                .mWorldToLocal = glm::inverse( volume ),
                .mVelocityFalloff = { velocity, glm::clamp( source.GetFalloff(), 0.0f, 1.0f ) },
                .mGusts = { glm::clamp( source.GetGustStrength(), 0.0f, 1.0f ), glm::clamp( source.GetGustFrequency(), 0.0f, kMaxGustRate ),
                    glm::clamp( source.GetGustWavelength(), kMinGustSize, kMaxGustSize ), glm::clamp( source.GetTurbulence(), 0.0f, kMaxTurbulence ) },
                .mControl = { static_cast<core::u32>( source.GetShape() ), source.GetSeed(), 0u, 0u },
            } );
        }

        return areas;
    }

    auto WindAreaComponent::SetShape( WindAreaShape value ) -> void {
        mShape = value;
    }

    auto WindAreaComponent::SetVelocity( const core::float3 &value ) -> void {
        mVelocity = value;
    }

    auto WindAreaComponent::SetDimensions( const core::float3 &value ) -> void {
        mDimensions = value;
    }

    auto WindAreaComponent::SetFalloff( core::f32 value ) -> void {
        mFalloff = value;
    }

    auto WindAreaComponent::SetGustStrength( core::f32 value ) -> void {
        mGustStrength = value;
    }

    auto WindAreaComponent::SetGustFrequency( core::f32 value ) -> void {
        mGustFrequency = value;
    }

    auto WindAreaComponent::SetGustWavelength( core::f32 value ) -> void {
        mGustWavelength = value;
    }

    auto WindAreaComponent::SetTurbulence( core::f32 value ) -> void {
        mTurbulence = value;
    }

    auto WindAreaComponent::SetSeed( core::u32 value ) -> void {
        mSeed = value;
    }

    auto WindAreaComponent::SetEnabled( bool value ) -> void {
        mEnabled = value;
    }

    auto WindAreaComponent::GetShape() const -> WindAreaShape {
        return mShape;
    }

    auto WindAreaComponent::GetVelocity() const -> const core::float3 & {
        return mVelocity;
    }

    auto WindAreaComponent::GetDimensions() const -> const core::float3 & {
        return mDimensions;
    }

    auto WindAreaComponent::GetFalloff() const -> core::f32 {
        return mFalloff;
    }

    auto WindAreaComponent::GetGustStrength() const -> core::f32 {
        return mGustStrength;
    }

    auto WindAreaComponent::GetGustFrequency() const -> core::f32 {
        return mGustFrequency;
    }

    auto WindAreaComponent::GetGustWavelength() const -> core::f32 {
        return mGustWavelength;
    }

    auto WindAreaComponent::GetTurbulence() const -> core::f32 {
        return mTurbulence;
    }

    auto WindAreaComponent::GetSeed() const -> core::u32 {
        return mSeed;
    }

    auto WindAreaComponent::IsEnabled() const -> bool {
        return mEnabled;
    }

}// namespace mikoto::scene
