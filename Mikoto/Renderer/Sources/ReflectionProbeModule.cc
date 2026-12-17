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

#include <algorithm>
#include <numbers>

#include <EASTL/sort.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/ReflectionProbeModule.hh>
#include <Renderer/ReflectionProbes/ReflectionProbeWorld.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ReflectionProbeComponent.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {

    // A sphere's volume is 4/3 pi r^3; a box's is the product of its full extents.
    static constexpr core::f32 kSphereVolumeFactor{ 4.0f / 3.0f * std::numbers::pi_v<core::f32> };
    static constexpr core::f32 kBoxVolumeFactor{ 8.0f };

    // A probe frame: the actor's rotation ( its scale removed ) and position. Rows map world to local.
    struct ProbeFrame {
        core::float4 mRows[3]{};
        core::float3 mScale{};
    };

    static auto MakeProbeFrame( const core::float4x4 &world ) -> ProbeFrame {
        ProbeFrame frame{};
        const core::float3 position{ world[3] };

        for ( core::u32 axis{}; axis < 3; ++axis ) {
            const core::float3 column{ world[axis] };
            frame.mScale[axis] = glm::length( column );

            const auto direction{ frame.mScale[axis] > 0.0f ? column / frame.mScale[axis] : core::float3{} };
            frame.mRows[axis] = core::float4{ direction, -glm::dot( direction, position ) };
        }

        return frame;
    }

    auto ReadReflectionProbes( FGTask &task, const FrameGraph &graph ) -> FGTask & {
        if ( const auto *probes{ graph.TryGetData<ReflectionProbeModuleInfo>() } ) {
            task.Reads( probes->mFrame ).Reads( probes->mRecords );
        }

        return task;
    }

    auto ReflectionProbeModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto ReflectionProbeModule::Gather( TransferContext &ctx ) -> void {
        MKT_BEGIN_PROFILER();

        mGathered.clear();
        mRecords.clear();

        auto *cubes{ mScene ? mScene->GetRenderState()->FindReflectionProbes() : nullptr };

        if ( !cubes ) {
            return;
        }

        const auto &registry{ mScene->GetRegistry() };

        for ( auto [entity, probe, transform, tag]: registry.view<scene::ReflectionProbeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto cube{ cubes->FindCube( static_cast<core::u64>( tag.GetGuid() ) ) };

            if ( !cube ) {
                continue;
            }

            const auto &world{ transform.GetWorldTransform() };
            const auto frame{ MakeProbeFrame( world ) };
            const auto largest{ std::max( frame.mScale.x, std::max( frame.mScale.y, frame.mScale.z ) ) };
            const bool sphere{ probe.mShape == scene::ReflectionProbeShape::eSphere };

            ReflectionProbeRecord record{
                .mInfluenceExtents = core::float4{ 0.5f * probe.mInfluenceSize * frame.mScale, probe.mInfluenceRadius * largest },
                .mProxyExtents = core::float4{ 0.5f * probe.mProxySize * frame.mScale, probe.mProxyRadius * largest },
                .mCapture = core::float4{ core::float3{ world * core::float4{ probe.mCaptureOffset, 1.0f } }, probe.mIntensity },
                .mCube = ctx.GetExternalSRV( cube ),
                .mMipCount = cube->GetMipLevelCount(),
                .mFlags = ( sphere ? kReflectionProbeSphereBit : 0u ) | ( probe.mBoxProjection ? kReflectionProbeBoxProjectionBit : 0u ),
                .mBlendDistance = probe.mBlendDistance,
            };

            // Proxy and influence share the actor's frame; only their sizes differ.
            for ( core::u32 row{}; row < 3; ++row ) {
                record.mInfluenceRows[row] = frame.mRows[row];
                record.mProxyRows[row] = frame.mRows[row];
            }

            const auto extents{ core::float3{ record.mInfluenceExtents } };
            const auto radius{ record.mInfluenceExtents.w };

            mGathered.push_back( Gathered{
                .mRecord = record,
                .mPriority = probe.mPriority,
                .mVolume = sphere ? kSphereVolumeFactor * radius * radius * radius : kBoxVolumeFactor * extents.x * extents.y * extents.z,
            } );
        }

        // Higher priority first; among equals the smaller volume, the more local probe.
        eastl::sort( mGathered.begin(), mGathered.end(), []( const Gathered &left, const Gathered &right ) {
            return left.mPriority != right.mPriority ? left.mPriority > right.mPriority : left.mVolume < right.mVolume;
        } );

        const auto count{ std::min( static_cast<core::u32>( mGathered.size() ), kMaxReflectionProbes ) };
        mRecords.reserve( count );

        for ( core::u32 index{}; index < count; ++index ) {
            mRecords.push_back( mGathered[index].mRecord );
        }
    }

    auto ReflectionProbeModule::RegisterResources( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        auto &info{ graph.GetOrCreate<ReflectionProbeModuleInfo>() };
        const auto buffer = [&]( const char *name, core::usize bytes ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        };

        info.mFrame = buffer( "ReflectionProbe_Frame", sizeof( ReflectionProbeFrame ) );
        info.mRecords = buffer( "ReflectionProbe_Records", sizeof( ReflectionProbeRecord ) );

        graph.AddTask( FGTask::Transfer( "ReflectionProbe_Upload" )
            .CopyDestination( info.mFrame )
            .CopyDestination( info.mRecords )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) -> void {
                const auto &data{ b.Get<ReflectionProbeModuleInfo>() };
                Gather( ctx );

                if ( !mRecords.empty() ) {
                    ( void )ctx.EnsureBufferCapacity( data.mRecords, mRecords.size() * sizeof( ReflectionProbeRecord ) );
                    ctx.UploadArray( data.mRecords, 0, mRecords );
                }

                ctx.UploadValue( data.mFrame, 0, ReflectionProbeFrame{
                    .mRecords = ctx.GetAddress( data.mRecords ),
                    .mCount = static_cast<core::u32>( mRecords.size() ),
                } );
            } ) );
    }
}// namespace mikoto::renderer
