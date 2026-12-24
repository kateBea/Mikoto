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

#include <glm/gtc/constants.hpp>

#include <Scene/Component.hh>
#include <Scene/WaterSurface.hh>
#include <Scene/World.hh>

namespace mikoto::scene {
    // Gerstner crests move the surface at most steepness / frequency sideways: a few
    // contraction steps find the rest position well below a millimetre.
    static constexpr core::u32 kRestPositionSteps{ 4 };

    // FFT normals come from central differences half a sample of the finest cascade apart.
    static constexpr core::f32 kFftNormalStepSamples{ 0.5f };

    auto WaterSurfaceSnapshots::Publish( entt::entity entity, eastl::shared_ptr<const WaterFftSnapshot> snapshot ) const -> void {
        std::lock_guard lock{ mMutex };
        mSnapshots[entity] = eastl::move( snapshot );
    }

    auto WaterSurfaceSnapshots::Find( entt::entity entity ) const -> eastl::shared_ptr<const WaterFftSnapshot> {
        std::lock_guard lock{ mMutex };
        const auto found{ mSnapshots.find( entity ) };
        return found != mSnapshots.end() ? found->second : eastl::shared_ptr<const WaterFftSnapshot>{};
    }

    auto WaterSurfaceSnapshots::Clear() const -> void {
        std::lock_guard lock{ mMutex };
        mSnapshots.clear();
    }

    // Wraps a sample index into a periodic grid of the given size.
    MKT_NODISCARD static auto WrapSample( core::i32 index, core::i32 size ) -> core::i32 {
        return ( index % size + size ) % size;
    }

    // GetWaterFftDisplacementLevel on the CPU: bilinear and periodic, with the filtered level's
    // grid shifted by mTexelOffset so its samples sit at the centres of their footprints.
    MKT_NODISCARD static auto SampleFftCascade( const WaterFftSnapshot &snapshot, core::usize cascade, const core::float2 &uv ) -> core::float4 {
        const auto size{ static_cast<core::i32>( snapshot.mResolution ) };
        const core::float2 position{ glm::fract( uv ) * static_cast<core::f32>( size ) - snapshot.mTexelOffset };
        const core::float2 lower{ glm::floor( position ) };
        const core::float2 blend{ position - lower };
        const auto x0{ WrapSample( static_cast<core::i32>( lower.x ), size ) };
        const auto y0{ WrapSample( static_cast<core::i32>( lower.y ), size ) };
        const auto x1{ WrapSample( x0 + 1, size ) };
        const auto y1{ WrapSample( y0 + 1, size ) };
        const auto *grid{ snapshot.mDisplacement.data() + cascade * snapshot.mResolution * snapshot.mResolution };
        const auto at{ [&]( core::i32 x, core::i32 y ) -> core::float4 {
            return grid[static_cast<core::usize>( y ) * snapshot.mResolution + static_cast<core::usize>( x )];
        } };

        return glm::mix( glm::mix( at( x0, y0 ), at( x1, y0 ), blend.x ), glm::mix( at( x0, y1 ), at( x1, y1 ), blend.x ), blend.y );
    }

    // The FFT displacement at a rest position, and the foam there: every cascade at its own scale, summed.
    MKT_NODISCARD static auto SumFftDisplacement( const WaterFftSnapshot &snapshot, const core::float2 &rest ) -> core::float4 {
        core::float4 sum{};

        for ( core::usize cascade{}; cascade < snapshot.mCascades.size(); ++cascade ) {
            sum += SampleFftCascade( snapshot, cascade, rest * snapshot.mCascades[cascade].mInverseLength );
        }

        return sum;
    }

    // The displaced surface point of a rest position, in the water's local frame.
    MKT_NODISCARD static auto GetFftSurfacePoint( const WaterFftSnapshot &snapshot, const core::float2 &rest ) -> core::float3 {
        const auto displacement{ SumFftDisplacement( snapshot, rest ) };
        return { rest.x + displacement.x, displacement.y, rest.y + displacement.z };
    }

    MKT_NODISCARD static auto SampleFftSurface( const WaterFftSnapshot &snapshot, const core::float2 &target, core::float3 &normal, core::f32 &foam ) -> core::float3 {
        core::float2 rest{ target };

        // Choppy waves move points sideways: find the rest position whose displaced point lies
        // above the query, as for Gerstner waves.
        for ( core::u32 step{}; step < kRestPositionSteps; ++step ) {
            const auto displacement{ SumFftDisplacement( snapshot, rest ) };
            rest = target - core::float2{ displacement.x, displacement.z };
        }

        // Tangents by central differences of the displaced surface, over half a sample of
        // the finest cascade; normal = tangentZ × tangentX, as in SumWaves.
        core::f32 finest{};

        for ( const auto &cascade: snapshot.mCascades ) {
            finest = glm::max( finest, cascade.mInverseLength );
        }

        const auto step{ kFftNormalStepSamples / ( finest * static_cast<core::f32>( snapshot.mResolution ) ) };
        const auto tangentX{ GetFftSurfacePoint( snapshot, rest + core::float2{ step, 0.0f } ) - GetFftSurfacePoint( snapshot, rest - core::float2{ step, 0.0f } ) };
        const auto tangentZ{ GetFftSurfacePoint( snapshot, rest + core::float2{ 0.0f, step } ) - GetFftSurfacePoint( snapshot, rest - core::float2{ 0.0f, step } ) };
        normal = glm::normalize( glm::cross( tangentZ, tangentX ) );
        foam = glm::clamp( SumFftDisplacement( snapshot, rest ).w, 0.0f, 1.0f );

        return GetFftSurfacePoint( snapshot, rest );
    }

    struct WaveSum {
        core::float3 mOffset{};// Height in y, horizontal displacement in x and z.
        core::float3 mTangentX{ 1.0f, 0.0f, 0.0f };
        core::float3 mTangentZ{ 0.0f, 0.0f, 1.0f };
    };

    // The renderer's wave records ( WaterSimulationModule ) and EvaluateWater, on the CPU.
    MKT_NODISCARD static auto SumWaves( const WaterSimulationComponent &simulation, const core::float2 &rest ) -> WaveSum {
        WaveSum sum{};
        const auto &waves{ simulation.GetWaves() };
        const auto count{ static_cast<core::f32>( waves.size() ) };
        const bool gerstner{ simulation.GetType() == WaterSimulationType::eGerstner };

        for ( const auto &wave: waves ) {
            const float frequency{ glm::two_pi<float>() / wave.mWavelength };
            const float horizontal{ glm::min( wave.mAmplitude, simulation.GetSteepness() / ( frequency * count ) ) };
            const float offset{ static_cast<float>( std::remainder(
                wave.mPhaseOffset - static_cast<double>( frequency ) * wave.mSpeed * simulation.GetTime(), glm::two_pi<double>() ) ) };
            const float phase{ frequency * glm::dot( wave.mDirection, rest ) + offset };
            const float sine{ glm::sin( phase ) };
            const float cosine{ glm::cos( phase ) };

            sum.mOffset.y += wave.mAmplitude * sine;
            const float slope{ wave.mAmplitude * frequency * cosine };
            sum.mTangentX.y += wave.mDirection.x * slope;
            sum.mTangentZ.y += wave.mDirection.y * slope;

            if ( gerstner ) {
                sum.mOffset.x += horizontal * wave.mDirection.x * cosine;
                sum.mOffset.z += horizontal * wave.mDirection.y * cosine;
                const float compression{ horizontal * frequency * sine };
                sum.mTangentX.x -= compression * wave.mDirection.x * wave.mDirection.x;
                sum.mTangentX.z -= compression * wave.mDirection.x * wave.mDirection.y;
                sum.mTangentZ.x -= compression * wave.mDirection.y * wave.mDirection.x;
                sum.mTangentZ.z -= compression * wave.mDirection.y * wave.mDirection.y;
            }
        }

        return sum;
    }

    auto SampleWaterSurface( const WaterSimulationComponent &simulation, const core::float4x4 &world,
        const core::float3 &position, const WaterFftSnapshot *fft ) -> eastl::optional<WaterSurfaceSample> {
        const auto local{ core::float3{ glm::inverse( world ) * core::float4{ position, 1.0f } } };
        const core::float2 target{ local.x, local.z };
        const auto normalMatrix{ glm::transpose( glm::inverse( core::float3x3{ world } ) ) };

        if ( simulation.GetType() == WaterSimulationType::eFastFourierTransform ) {
            if ( !fft || fft->mCascades.empty() || fft->mResolution == 0 ||
                 fft->mDisplacement.size() != fft->mCascades.size() * fft->mResolution * fft->mResolution ) {
                return eastl::nullopt;
            }

            core::float3 normal{};
            core::f32 foam{};
            const auto surface{ SampleFftSurface( *fft, target, normal, foam ) };

            return WaterSurfaceSample{
                .mPoint = core::float3{ world * core::float4{ surface, 1.0f } },
                .mNormal = glm::normalize( normalMatrix * normal ),
                .mFoam = foam,
            };
        }

        core::float2 rest{ target };
        WaveSum sum{ SumWaves( simulation, rest ) };

        for ( core::u32 step{}; step < kRestPositionSteps; ++step ) {
            rest = target - core::float2{ sum.mOffset.x, sum.mOffset.z };
            sum = SumWaves( simulation, rest );
        }

        const core::float3 surface{ rest.x + sum.mOffset.x, sum.mOffset.y, rest.y + sum.mOffset.z };
        const auto normal{ glm::normalize( glm::cross( sum.mTangentZ, sum.mTangentX ) ) };

        return WaterSurfaceSample{
            .mPoint = core::float3{ world * core::float4{ surface, 1.0f } },
            .mNormal = glm::normalize( normalMatrix * normal ),
        };
    }

    // A river's surface: its course, the baked flow over it, and how the two slope.
    MKT_NODISCARD static auto SampleRiver( const RiverCourse &course, const RiverFlow *flow, const core::float3 &position ) -> eastl::optional<WaterSurfaceSample> {
        const auto place{ course.Find( position ) };

        if ( !place ) {
            return eastl::nullopt;
        }

        const auto &section{ place->mSection };
        WaterSurfaceSample sample{
            .mPoint = { position.x, section.mPosition.y, position.z },
            .mNormal = glm::normalize( glm::cross( section.mAcross, section.mAlong ) ),
            .mFlow = section.mAlong * section.mSpeed,
        };

        if ( flow ) {
            const auto across{ .5f + .5f * place->mOffset / ( section.mHalfWidth * RiverCourse::kOverhang ) };
            const auto cell{ flow->Sample( section.mDistance / glm::max( course.GetLength(), 1.0f ), across ) };
            sample.mPoint.y += cell.x;
            sample.mFlow = section.mAlong * cell.y + section.mAcross * cell.z;
            sample.mFoam = cell.w;
        }

        return sample;
    }

    auto SampleWater( const World &world, const entt::entity water, const core::float3 &position ) -> eastl::optional<WaterSurfaceSample> {
        const auto &registry{ world.GetRegistry() };
        const auto *surface{ registry.try_get<WaterRenderComponent>( water ) };
        const auto *transform{ registry.try_get<TransformComponent>( water ) };

        if ( !surface || !transform || surface->GetShape() == WaterShape::eCustom ) {
            return eastl::nullopt;
        }

        if ( surface->GetShape() == WaterShape::eRiver ) {
            const auto *river{ registry.try_get<RiverState>( water ) };
            const auto *component{ registry.try_get<RiverComponent>( water ) };
            return river && component ? SampleRiver( *river->mCourse, component->GetFlow().get(), position ) : eastl::nullopt;
        }

        const auto &matrix{ transform->GetWorldTransform() };
        const core::float3 local{ glm::inverse( matrix ) * core::float4{ position, 1.0f } };
        const auto size{ surface->GetPlaneDimensions() };
        const bool isOver{ surface->GetAppearance().mInfiniteOcean || ( local.x >= 0.0f && local.z >= 0.0f && local.x <= size.x && local.z <= size.y ) };

        if ( !isOver ) {
            return eastl::nullopt;
        }

        if ( const auto *simulation{ registry.try_get<WaterSimulationComponent>( water ) } ) {
            const auto fft{ world.GetWaterSurfaces().Find( water ) };

            if ( auto sample{ SampleWaterSurface( *simulation, matrix, position, fft.get() ) } ) {
                return sample;
            }
        }

        // Still water, or waves that haven't been read back yet: the plane.
        return WaterSurfaceSample{
            .mPoint = core::float3{ matrix * core::float4{ local.x, 0.0f, local.z, 1.0f } },
            .mNormal = glm::normalize( core::float3{ matrix[1] } ),
        };
    }

    auto SampleWater( const World &world, const core::float3 &position, const entt::entity body ) -> eastl::optional<WaterSurfaceSample> {
        eastl::optional<WaterSurfaceSample> nearest{};

        for ( const auto [entity, water, tag]: world.GetRegistry().view<WaterRenderComponent, TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto sample{ SampleWater( world, entity, position ) };
            const auto getDistance{ [&]( const WaterSurfaceSample &candidate ) { return glm::abs( candidate.mPoint.y - position.y ); } };

            if ( sample && getDistance( *sample ) <= water.GetAppearance().mMaximumDepth && ( !nearest || getDistance( *sample ) < getDistance( *nearest ) ) ) {
                nearest = sample;
            }
        }

        return nearest && !IsInDryArea( world, position, body ) ? nearest : eastl::nullopt;
    }
}// namespace mikoto::scene
