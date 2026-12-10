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
#include <Renderer/ForwardRenderer/Passes/TerrainGenerationModule.hh>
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
            if ( !material || material->GetDielectric().mTransmission <= 0 ) {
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
        TerrainGenerationModule &terrain, GeometryCullModule &geometryManagement, core::u32 capacity ) -> void {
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
            layer.mDrawCommands = graph.Create( FGBufferDescription{}
                .SetName( string::Format( "WaterRefraction_Draws_{}", index ) )
                .SetSizeBytes( sizeof( DrawIndexedIndirectCommand ) )
                .SetUsage( rhi::BufferUsageFlagsBits::IndirectDraw | rhi::BufferUsageFlagsBits::CopyDest ) );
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
            layer.mColor = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "WaterRefraction_Color_{}", index ) )
                .SetWidth( info.mWidth )
                .SetHeight( info.mHeight )
                .SetFormat( rhi::Format::eRGBA16_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::RenderTarget ) );
            layer.mDepth = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "WaterRefraction_Depth_{}", index ) )
                .SetWidth( info.mWidth )
                .SetHeight( info.mHeight )
                .SetFormat( rhi::Format::eD32 )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::DepthStencilTarget ) );
            info.mLayers.push_back( layer );
        }
        graph.RegisterPass(
            "WaterRefraction_PrepareDraws",
            FGPassType::eTransfer,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &geometry{ blackboard.Get<GeometryCullModuleInfo>() };
                // GeometryPrepareView builds this frame's packed instance IDs.
                // Follow it before filtering and sizing each capture's draw list.
                builder.UseResource( geometry.mUnculledIndirectBuffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                builder.UseResource( geometry.mGeometryBuffer, FGPipelineStage::eCopy, FGResourceAccess::eRead );
                for ( const auto &layer: blackboard.Get<WaterRefractionInfo>().mLayers ) {
                    builder.UseResource( layer.mDrawCommands, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }
            },
            [this, &geometryManagement]( CommandContext &context, core::Blackboard &blackboard ) {
                auto &info{ blackboard.Get<WaterRefractionInfo>() };
                // Match GetWaterRefractionCamera's 2x guard band. Main-camera
                // Hi-Z cannot reject hidden underwater receivers or overscan.
                constexpr core::f32 kGuardBand{ 2.0f };
                auto scale{ core::float4x4{ 1 } };
                scale[0][0] = 1.0f / kGuardBand;
                scale[1][1] = 1.0f / kGuardBand;
                const auto projection{ mCamera ? scale * mCamera->GetViewProjection() : core::float4x4{ 1 } };
                constexpr core::usize kMaximumCaptureDraws{ 1'000'000 };
                for ( core::u32 index{}; index < info.mLayers.size(); ++index ) {
                    auto &layer{ info.mLayers[index] };
                    layer.mDraws.clear();
                    if ( mCamera && index < mPlanes.size() ) {
                        core::u32 tested{};
                        core::u32 culled{};
                        if ( !geometryManagement.AppendViewDraws( projection, layer.mDraws,
                            kMaximumCaptureDraws, tested, culled, nullptr,
                            GeometryViewDrawOptions{ .mClipPlane = -mPlanes[index] } ) ) {
                            // Capacity limits never drop submerged receivers.
                            const auto original{ geometryManagement.GetMeshDrawCommands() };
                            if ( !original.empty() ) {
                                layer.mDraws.assign( original.data(), original.data() + original.size() );
                            }
                        }
                    }
                    // Replacement is CPU-only here. The following upload pass
                    // transitions and initializes the newly allocated storage.
                    context.EnsureBufferCapacity( layer.mDrawCommands,
                        glm::max( layer.mDraws.size(), core::usize{ 1 } ) * sizeof( DrawIndexedIndirectCommand ) );
                }
            } );
        graph.RegisterPass(
            "WaterRefraction_UploadPlanes",
            FGPassType::eTransfer,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                for ( const auto &layer: blackboard.Get<WaterRefractionInfo>().mLayers ) {
                    builder.UseResource( layer.mPlane, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                    builder.UseResource( layer.mDrawCommands, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                }
            },
            [this]( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &layers{ blackboard.Get<WaterRefractionInfo>().mLayers };
                for ( core::u32 index{}; index < layers.size(); ++index ) {
                    // A disappearing plane clips all geometry until an asynchronous
                    // graph rebuild releases the unused allocation.
                    const auto plane{ index < mPlanes.size() ? mPlanes[index] : core::float4{ 0, 0, 0, 1 } };
                    context.Copy( layers[index].mPlane, plane, 0 );
                    const auto &layer{ layers[index] };
                    if ( !layer.mDraws.empty() ) {
                        context.Copy( layer.mDrawCommands, 0, layer.mDraws.data(),
                            layer.mDraws.size() * sizeof( DrawIndexedIndirectCommand ) );
                    }
                }
            } );
        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "WaterRefraction_PrepareFrame" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "WaterRefractionFrame_Comp.slang", FGStageType::eCompute ) ) };
        graph.RegisterPass(
            "WaterRefraction_PrepareFrames",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                builder.UseResource( blackboard.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                for ( const auto &layer: blackboard.Get<WaterRefractionInfo>().mLayers ) {
                    builder.UseResource( layer.mPlane, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( layer.mFrame, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                }
            },
            [pipeline]( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &info{ blackboard.Get<WaterRefractionInfo>() };
                context.BindPipeline( pipeline );
                struct Parameters {
                    rhi::DeviceAddress mCamera{};
                    rhi::DeviceAddress mFrame{};
                    rhi::DeviceAddress mPlane{};
                    core::uint2 mDimensions{};
                } parameters{
                    .mCamera = context.GetDeviceBufferAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDimensions = { info.mWidth, info.mHeight },
                };
                for ( const auto &layer: info.mLayers ) {
                    parameters.mFrame = context.GetDeviceBufferAddress( layer.mFrame );
                    parameters.mPlane = context.GetDeviceBufferAddress( layer.mPlane );
                    context.PushConstants( parameters );
                    context.Dispatch( 1, 1, 1 );
                }
            } );
        for ( core::u32 index{}; index < info.mLayers.size(); ++index ) {
            geometry.RegisterWaterRefraction( graph, info.mLayers[index], index );
            terrain.RegisterWaterRefraction( graph, info.mLayers[index], index );
        }
    }
}
