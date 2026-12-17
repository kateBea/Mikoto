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

#include <Renderer/Core/WorldRenderState.hh>

#include <Scene/World.hh>

namespace mikoto::renderer {

    WorldRenderState::WorldRenderState( const scene::World *world ) {
        mGeometry.mGraphWorld = world;

        if ( world ) {
            auto &cache{ world->GetGeometryCache() };
            if ( !cache ) {
                cache = eastl::make_shared<SceneGeometryCache>();
            }
            mGeometry.mSharedCache = cache;
        }
    }

    WorldRenderState::~WorldRenderState() = default;

    auto WorldRenderState::Invalidate() -> void {
        mGeometry.Invalidate();
        mLights.mPreparedWorldRevision = ~core::u64{};
        if ( mRayTracing ) {
            mRayTracing->mPackedSceneHash = 0;
        }
        if ( mWater ) {
            mWater->Invalidate();
        }
        if ( mParticles ) {
            mParticles->Invalidate();
        }
        if ( mHair ) {
            mHair->Invalidate();
        }
        BumpRevision();
    }

    auto WorldRenderState::SynchronizeOrigin( const core::u64 revision ) -> void {
        if ( revision == mOriginRevision ) {
            return;
        }

        mOriginRevision = revision;

        // Transforms republish on their own; the light extraction and the packed ray-tracing
        // scene ( terrain, water and grass surfaces hold world-space vertices ) are redone.
        // GPU particles shift themselves.
        mLights.mPreparedWorldRevision = ~core::u64{};

        if ( mRayTracing ) {
            mRayTracing->mPackedSceneHash = 0;
        }

        BumpRevision();
    }

    auto WorldRenderState::GetWater() -> WaterWorld & {
        if ( !mWater ) {
            mWater = eastl::make_unique<WaterWorld>( mGeometry.mGraphWorld );
        }
        return *mWater;
    }

    auto WorldRenderState::GetGeometry() -> GeometryWorld & {
        return mGeometry;
    }

    auto WorldRenderState::GetGeometry() const -> const GeometryWorld & {
        return mGeometry;
    }

    auto WorldRenderState::GetLights() -> WorldLightData & {
        return mLights;
    }

    auto WorldRenderState::GetParticles() -> ParticleGpuWorld & {
        if ( !mParticles ) {
            mParticles = eastl::make_unique<ParticleGpuWorld>( mGeometry.mGraphWorld );
        }
        return *mParticles;
    }

    auto WorldRenderState::FindParticles() -> ParticleGpuWorld * {
        return mParticles.get();
    }

    auto WorldRenderState::GetHair() -> HairWorld & {
        if ( !mHair ) {
            mHair = eastl::make_unique<HairWorld>( mGeometry.mGraphWorld );
        }
        return *mHair;
    }

    auto WorldRenderState::FindHair() -> HairWorld * {
        return mHair.get();
    }

    auto WorldRenderState::GetReflectionProbes() -> ReflectionProbeWorld & {
        if ( !mReflectionProbes ) {
            mReflectionProbes = eastl::make_unique<ReflectionProbeWorld>();
            mReflectionProbes->RegisterWork( mGraph );
        }
        return *mReflectionProbes;
    }

    auto WorldRenderState::FindReflectionProbes() -> ReflectionProbeWorld * {
        return mReflectionProbes.get();
    }

    auto WorldRenderState::GetReflectionCaptureViews() -> ReflectionCaptureViews & {
        if ( !mReflectionCaptureViews ) {
            mReflectionCaptureViews = eastl::make_unique<ReflectionCaptureViews>();
        }

        return *mReflectionCaptureViews;
    }

    auto WorldRenderState::ReleaseReflectionCaptureViews() -> void {
        if ( mReflectionCaptureViews ) {
            mReflectionCaptureViews->Shutdown();
        }
    }

    auto WorldRenderState::GetRayTracing() -> WorldRayTracingData & {
        if ( !mRayTracing ) {
            mRayTracing.emplace();
        }
        return *mRayTracing;
    }
}// namespace mikoto::renderer
