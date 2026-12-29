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

#include <Core/String.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/ForwardRenderer/Passes/WaterRefractionModule.hh>

#include <Scene/World.hh>
#include <Scene/Camera.hh>

namespace mikoto::renderer {
    // Camera follows the plane at its natural alignment, matching the shader's
    // WaterRefractionFrame. No presentation or editor state belongs in this data.
    struct alignas( 16 ) WaterRefractionFrame {
        core::float4 mPlane{};
        CameraData mCamera{};
    };

    static auto SameWaterPlane( const core::float4 &left, const core::float4 &right ) -> bool {
        constexpr core::f32 kPlaneTolerance{ .0001f };
        return glm::all( glm::lessThanEqual( glm::abs( left - right ), core::float4{ kPlaneTolerance } ) );
    }

    WaterRefractionModule::WaterRefractionModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto WaterRefractionModule::GetPlane( const core::float4x4 &world ) -> core::float4 {
        const auto up{ glm::normalize( core::float3{ world[1] } ) };
        return { up, -glm::dot( up, core::float3{ world[3] } ) };
    }

    auto WaterRefractionModule::GetPlanes( const scene::World *world ) -> WaterRefractionPlanes {
        WaterRefractionPlanes planes{};
        if ( !world ) {
            return planes;
        }
        for ( const auto [entity, water, tag, transform]:
            world->GetRegistry().view<scene::WaterRenderComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
            if ( !tag.IsActive() || water.GetShape() != scene::WaterShape::ePlane || !water.GetAppearance().mScreenSpaceRefractionEnabled ) {
                continue;
            }
            const auto material{ water.GetMaterial() };
            if ( !material || material->GetOpenPbr().mTransmission.mWeight <= 0 ) {
                continue;
            }
            const auto plane{ GetPlane( transform.GetWorldTransform() ) };
            if ( eastl::none_of( planes.begin(), planes.end(), [&]( const auto &existing ) {
                return SameWaterPlane( existing, plane );
            } ) ) {
                planes.push_back( plane );
            }
        }
        return planes;
    }

    auto WaterRefractionModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto WaterRefractionModule::SetLodError( core::f32 pixels ) -> void {
        mLodError = pixels;
    }

    auto WaterRefractionModule::SetResolutionScale( core::f32 scale ) -> void {
        mResolutionScale = glm::clamp( scale, .25f, 1.0f );
    }

    auto WaterRefractionModule::SetWorld( const scene::World *world ) -> void {
        mPlanes = GetPlanes( world );
    }

    auto WaterRefractionModule::GetLayerIndex( const core::float4x4 &world ) const -> core::u32 {
        const auto plane{ GetPlane( world ) };
        for ( core::u32 index{}; index < mPlanes.size(); ++index ) {
            if ( SameWaterPlane( plane, mPlanes[index] ) ) {
                return index;
            }
        }
        return 0xffffffffu;
    }

    auto WaterRefractionModule::RegisterPasses( FrameGraph &graph, GeometryShadingModule &geometry,
        TerrainModule &terrain, core::u32 capacity ) -> void {
        auto &info{ graph.GetOrCreate<WaterRefractionInfo>() };
        if ( capacity == 0 ) {
            return;
        }
        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
        // A 2x guard band retains half-resolution detail relative to the capture.
        // A half-size capture uses one quarter
        // of the pixels; its view transform and underwater clip remain unchanged.
        info.mWidth = glm::max( 1u, core::as<core::u32>( width * mResolutionScale ) );
        info.mHeight = glm::max( 1u, core::as<core::u32>( height * mResolutionScale ) );
        for ( core::u32 index{}; index < capacity; ++index ) {
            WaterRefractionLayer layer{};
            layer.mWidth = info.mWidth;
            layer.mHeight = info.mHeight;
            layer.mView = index;
            layer.mPlane = graph.Create( FGBufferDescription{}
                .SetName( string::Format( "WaterRefraction_Plane_{}", index ) )
                .SetSizeBytes( sizeof( core::float4 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
            layer.mFrame = graph.Create( FGBufferDescription{}
                .SetName( string::Format( "WaterRefraction_Frame_{}", index ) )
                .SetSizeBytes( sizeof( WaterRefractionFrame ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
            // Each capture is cleared by the mesh pass, extended by terrain and read by
            // the water surface in the same frame, so it aliases other per-frame memory.
            layer.mColor = graph.CreateTransient( FGTextureDescription{}
                .SetName( string::Format( "WaterRefraction_Color_{}", index ) )
                .SetWidth( info.mWidth )
                .SetHeight( info.mHeight )
                .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::RenderTarget ) );
            layer.mDepth = graph.CreateTransient( FGTextureDescription{}
                .SetName( string::Format( "WaterRefraction_Depth_{}", index ) )
                .SetWidth( info.mWidth )
                .SetHeight( info.mHeight )
                .SetFormat( rhi::Format::eD32 )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::DepthStencilTarget ) );
            info.mLayers.push_back( layer );
        }
        // Each capture culls the camera draw table on the GPU: its guard-banded frustum, clipped
        // below its water plane. Main-camera Hi-Z cannot reject hidden underwater receivers or
        // overscan, so these views use the frustum and plane only.
        mViews.Register( graph, "WaterRefraction_Views", kPassGroup, capacity, GeometryDrawSet::eCamera );
        mViews.SetViewSource( [this, capacity, width = info.mWidth, height = info.mHeight]( eastl::vector<GeometryCullView> &views ) {
            auto scale{ core::float4x4{ 1 } };
            scale[0][0] = 1.0f / kWaterRefractionGuardBand;
            scale[1][1] = 1.0f / kWaterRefractionGuardBand;
            const auto projection{ mCamera ? scale * mCamera->GetViewProjection() : core::float4x4{ 1 } };

            // A disappearing plane clips all geometry until an asynchronous graph rebuild
            // releases the unused capture.
            for ( core::u32 index{}; index < capacity; ++index ) {
                const auto clip{ mCamera && index < mPlanes.size() ? -mPlanes[index] : core::float4{ 0, 0, 0, -1 } };
                auto &view{ views.emplace_back( MakeGeometryCullView( projection, mLodError > 0.0f ? kGeometryCullLodBit : 0u, &clip ) ) };
                view.mWidth = width;
                view.mHeight = height;
                view.mLodError = mLodError;
            }
        } );
        info.mViews = &mViews;

        {
            auto task{ FGTask::Transfer( "WaterRefraction_UploadPlanes", kPassGroup ) };

            for ( const auto &layer: graph.GetData<WaterRefractionInfo>().mLayers ) {
                task.CopyDestination( layer.mPlane );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &context, core::Blackboard &blackboard ) {
                const auto &layers{ blackboard.Get<WaterRefractionInfo>().mLayers };
                for ( core::u32 index{}; index < layers.size(); ++index ) {
                    // A disappearing plane clips all geometry until an asynchronous
                    // graph rebuild releases the unused allocation.
                    const auto plane{ index < mPlanes.size() ? mPlanes[index] : core::float4{ 0, 0, 0, 1 } };
                    context.UploadValue( layers[index].mPlane, 0, plane );
                }
            } ) );
        }
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "WaterRefraction_PrepareFrame" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterRefractionFrame_Comp.slang", FGStageType::eCompute ) ) };
        {
            auto task{ FGTask::Compute( "WaterRefraction_PrepareFrames", kPassGroup ) };

            task.Reads( graph.GetData<CameraModuleInfo>().mCameraData );

            for ( const auto &layer: graph.GetData<WaterRefractionInfo>().mLayers ) {
                task.Reads( layer.mPlane )
                    .Writes( layer.mFrame );
            }

            graph.AddTask( task.Executes( [pipeline]( ComputeContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<WaterRefractionInfo>() };
                context.Bind( pipeline );
                struct Parameters {
                    rhi::DeviceAddress mCamera{};
                    rhi::DeviceAddress mFrame{};
                    rhi::DeviceAddress mPlane{};
                    core::uint2 mDimensions{};
                } parameters{
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDimensions = { info.mWidth, info.mHeight },
                };
                for ( const auto &layer: info.mLayers ) {
                    parameters.mFrame = context.GetAddress( layer.mFrame );
                    parameters.mPlane = context.GetAddress( layer.mPlane );
                    context.SetParameters( parameters );
                    context.Dispatch( 1, 1, 1 );
                }
            } ) );
        }
        for ( core::u32 index{}; index < info.mLayers.size(); ++index ) {
            geometry.RegisterWaterRefraction( graph, info.mLayers[index], index );
            terrain.RegisterWaterRefraction( graph, info.mLayers[index], index );
        }
    }
}
