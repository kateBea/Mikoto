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

#include <Core/Profiler.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeWorld.hh>

#include <Threading/TaskService.hh>

namespace mikoto::renderer {
    using namespace core;

    auto ProbeVolumeBake::GetProgress() const -> f32 {
        const auto probes{ static_cast<f32>( eastl::max<usize>( mPositions.size(), 1 ) ) };
        return ( static_cast<f32>( mRays ) + static_cast<f32>( mNextProbe ) / probes * static_cast<f32>( kProbeRaysPerFrame ) ) / static_cast<f32>( kProbeRays );
    }

    auto ProbeVolumeBake::IsTraced() const -> bool {
        return mRays >= kProbeRays;
    }

    ProbeVolumeWorld::ProbeVolumeWorld( WorldRenderState & ) {
    }

    auto ProbeVolumeWorld::Load( const u64 volume, const ProbeVolumeFile &file ) -> bool {
        MKT_BEGIN_PROFILER();

        auto baked{ ReadProbeVolume( file ) };

        if ( !baked ) {
            return false;
        }

        Publish( volume, eastl::move( *baked ) );
        SetState( volume, ProbeVolumeState::eSaved );
        return true;
    }

    auto ProbeVolumeWorld::Publish( const u64 volume, BakedProbeVolume baked ) -> void {
        auto &device{ *RenderSystem::Get().GetGpuDevice() };
        asset::TextureUploader uploads{ device };
        const auto textures{ CreateProbeVolumeTextures( device, uploads, baked ) };
        uploads.Submit();

        // The GPU Device has the texels now.
        baked.mIndex = {};
        baked.mColors = {};
        baked.mSky = {};
        baked.mValidity = {};
        mVolumes[volume] = Volume{
            .mBaked = eastl::move( baked ),
            .mTextures = textures,
            .mUpload = uploads.GetLastSubmission(),
        };
    }

    auto ProbeVolumeWorld::Bake( ProbeVolumeBakeRequest request ) -> void {
        eastl::erase_if( mBakes, [&request]( const ProbeVolumeBake &bake ) {
            return bake.mRequest.mVolume == request.mVolume;
        } );

        SetState( request.mVolume, ProbeVolumeState::eBaking );
        auto &bake{ mBakes.emplace_back() };
        bake.mPositions.reserve( request.mLayout.mProbes.size() );

        for ( usize probe{}; probe < request.mLayout.mProbes.size(); ++probe ) {
            bake.mPositions.push_back( float4{ request.mDescription.ToWorld( request.mLayout.GetPosition( probe ) ), 1.0f } );
        }

        bake.mRequest = eastl::move( request );
    }

    auto ProbeVolumeWorld::FinishBake( const eastl::span<const ProbeBakeSum> sums ) -> void {
        if ( mBakes.empty() ) {
            return;
        }

        auto request{ eastl::move( mBakes.front().mRequest ) };
        mBakes.pop_front();
        eastl::vector<ProbeBakeSum> found( sums.begin(), sums.end() );

        // Sorting the probes into textures and writing them takes a while: a worker does it.
        threading::TaskService::Get()->ExecuteWorkerTask( [alive = eastl::weak_ptr<bool>{ mAlive }, this, request = eastl::move( request ), found = eastl::move( found )]() {
            auto baked{ eastl::make_shared<BakedProbeVolume>( MakeProbeVolume( request.mLayout, found ) ) };
            const bool isSaved{ WriteProbeVolume( request.mFile, *baked ) };

            threading::TaskService::Get()->PushMainThreadTask( [alive, this, volume = request.mVolume, baked, isSaved]() {
                if ( !alive.lock() || GetState( volume ) != ProbeVolumeState::eBaking ) {
                    return;
                }

                Publish( volume, eastl::move( *baked ) );
                SetState( volume, isSaved ? ProbeVolumeState::eSaved : ProbeVolumeState::eMissing );
            } );
        } );
    }

    auto ProbeVolumeWorld::SetState( const u64 volume, const ProbeVolumeState state ) -> void {
        mStates[volume] = state;

        if ( state == ProbeVolumeState::eOutOfDate || state == ProbeVolumeState::eMissing ) {
            mVolumes.erase( volume );
        }
    }

    auto ProbeVolumeWorld::Retain( const eastl::span<const u64> volumes ) -> void {
        const auto isGone{ [&volumes]( const u64 volume ) {
            return eastl::find( volumes.begin(), volumes.end(), volume ) == volumes.end();
        } };

        std::erase_if( mVolumes, [&isGone]( const auto &entry ) {
            return isGone( entry.first );
        } );
        std::erase_if( mStates, [&isGone]( const auto &entry ) {
            return isGone( entry.first );
        } );
        eastl::erase_if( mBakes, [&isGone]( const ProbeVolumeBake &bake ) {
            return isGone( bake.mRequest.mVolume );
        } );
    }

    auto ProbeVolumeWorld::GetBake() -> ProbeVolumeBake * {
        return mBakes.empty() ? nullptr : &mBakes.front();
    }

    auto ProbeVolumeWorld::GetState( const u64 volume ) const -> ProbeVolumeState {
        const auto found{ mStates.find( volume ) };
        return found != mStates.end() ? found->second : ProbeVolumeState::eMissing;
    }

    auto ProbeVolumeWorld::Find( const u64 volume ) const -> const Volume * {
        const auto found{ mVolumes.find( volume ) };
        return found != mVolumes.end() && found->second.mUpload.IsReached() ? &found->second : nullptr;
    }
}// namespace mikoto::renderer
