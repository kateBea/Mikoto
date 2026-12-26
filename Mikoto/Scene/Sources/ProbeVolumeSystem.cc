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

#include <filesystem>

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <glm/ext/vector_int3_sized.hpp>
#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ProbeVolumes/ProbeVolumeScene.hh>
#include <Renderer/Rhi/GpuDevice.hh>

#include <Scene/Component.hh>
#include <Scene/Components/ProbeVolumeComponent.hh>
#include <Scene/Systems/ProbeVolumeSystem.hh>
#include <Scene/World.hh>

#include <Threading/TaskService.hh>

namespace mikoto::scene {

    static constexpr core::cstr kBakeFolderSuffix{ ".probes" };
    static constexpr core::cstr kBakeExtension{ ".mktprobes" };
    // Raised when probes are placed or traced in another way, so that older files are baked again.
    static constexpr core::u32 kBakeVersion{ 1 };
    static constexpr core::f64 kStampUnitsPerMetre{ 1000.0 };
    static constexpr core::usize kTriangleCorners{ 3 };

    // The file is the actor's; its stamp says which place and settings it was baked with, in millimetres and
    // counted from the world's origin wherever that is now.
    static auto GetBakeFile( const World &world, const core::u64 volume, const renderer::ProbeVolumeDescription &description ) -> renderer::ProbeVolumeFile {
        const auto &scene{ world.GetSourcePath() };

        if ( scene.IsEmpty() ) {
            return {};
        }

        auto folder{ scene.GetPathTyped<std::filesystem::path>() };
        folder.replace_filename( folder.filename().string() + kBakeFolderSuffix );
        const auto round{ []( const core::double3 &value ) {
            return glm::i64vec3{ glm::round( value * kStampUnitsPerMetre ) };
        } };
        const auto corner{ round( world.GetOrigin() + core::double3{ description.mCorner } ) };
        const auto size{ round( core::double3{ description.mSize } ) };
        const auto across{ round( core::double3{ description.mAxes[0] } ) };
        const auto up{ round( core::double3{ description.mAxes[1] } ) };

        return {
            .mPath = filesystem::Path{ folder / ( std::to_string( volume ) + kBakeExtension ) },
            .mStamp = string::Format( "{} {} {} {} {} {} {} {} {} {} {} {} {} {} {}", kBakeVersion, corner.x, corner.y, corner.z, size.x, size.y, size.z,
                across.x, across.y, across.z, up.x, up.y, up.z, description.mSpacing, description.mLevels ),
        };
    }

    auto ProbeVolumeSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::ePublish;
    }

    auto ProbeVolumeSystem::Detach( World & ) -> void {
        mVolumes.clear();
    }

    auto ProbeVolumeSystem::CanBake() -> bool {
        const auto *rendering{ renderer::RenderSystem::GetPtr() };
        const auto *device{ rendering ? rendering->GetGpuDevice() : nullptr };

        if ( !device ) {
            return false;
        }

        for ( const auto feature: { renderer::rhi::GpuFeatureSupportFlagsBits::RayTracingPipelines, renderer::rhi::GpuFeatureSupportFlagsBits::RayQueries } ) {
            if ( !device->IsFeatureSupported( feature ) || !device->IsFeatureRequested( feature ) ) {
                return false;
            }
        }

        return true;
    }

    auto ProbeVolumeSystem::Bake( World &world, const core::u64 volume, const renderer::ProbeVolumeDescription &description, renderer::ProbeVolumeFile file ) -> void {
        MKT_BEGIN_PROFILER();

        struct Placed {
            renderer::MeshRenderDataHandle mMesh{};
            core::float4x4 mToVolume{};
        };

        const auto toVolume{ glm::inverse( core::float4x4{ core::float4{ description.mAxes[0], 0.0f }, core::float4{ description.mAxes[1], 0.0f },
            core::float4{ description.mAxes[2], 0.0f }, core::float4{ description.mCorner, 1.0f } } ) };
        eastl::vector<Placed> meshes{};

        for ( const auto [entity, tag, transform, mesh]: world.GetRegistry().view<TagComponent, TransformComponent, MeshComponent>().each() ) {
            if ( tag.IsActive() && mesh.HasMesh() && mesh.GetMesh()->GetRenderData() ) {
                meshes.push_back( { .mMesh = mesh.GetMesh()->GetRenderData(), .mToVolume = toVolume * transform.GetWorldTransform() } );
            }
        }

        auto &probes{ world.GetRenderState()->GetExtension<renderer::ProbeVolumeWorld>() };
        probes.SetState( volume, renderer::ProbeVolumeState::eBaking );

        // A large scene has many triangles: a worker looks where they are.
        threading::TaskService::Get()->ExecuteWorkerTask(
            [state = world.GetRenderState(), volume, description, file = eastl::move( file ), meshes = eastl::move( meshes )]() {
                renderer::ProbeLayoutBuilder builder{ description };

                for ( const auto &[mesh, toVolume]: meshes ) {
                    const auto positions{ mesh->GetPositions() };
                    const auto indices{ mesh->GetIndices() };

                    for ( core::usize index{}; index + kTriangleCorners <= indices.size(); index += kTriangleCorners ) {
                        eastl::array<core::float3, kTriangleCorners> corners{};

                        for ( core::usize corner{}; corner < kTriangleCorners; ++corner ) {
                            corners[corner] = core::float3{ toVolume * core::float4{ positions[indices[index + corner]], 1.0f } };
                        }

                        builder.AddTriangle( corners[0], corners[1], corners[2] );
                    }
                }

                auto request{ eastl::make_shared<renderer::ProbeVolumeBakeRequest>( renderer::ProbeVolumeBakeRequest{
                    .mVolume = volume,
                    .mDescription = description,
                    .mFile = file,
                    .mLayout = builder.Build(),
                } ) };

                threading::TaskService::Get()->PushMainThreadTask( [state, request]() mutable {
                    // Another one may have begun, or the volume may be gone.
                    if ( auto &probes{ state->GetExtension<renderer::ProbeVolumeWorld>() };
                         probes.GetState( request->mVolume ) == renderer::ProbeVolumeState::eBaking ) {
                        probes.Bake( eastl::move( *request ) );
                    }
                } );
            } );
    }

    auto ProbeVolumeSystem::Update( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto view{ world.GetRegistry().view<ProbeVolumeComponent, TransformComponent, TagComponent>() };
        eastl::vector<core::u64> live{};

        for ( auto [entity, volume, transform, tag]: view.each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto id{ static_cast<core::u64>( tag.GetGuid() ) };
            live.push_back( id );

            const auto description{ renderer::GetProbeVolumeDescription( volume, transform.GetWorldTransform() ) };
            auto file{ GetBakeFile( world, id, description ) };
            auto &probes{ world.GetRenderState()->GetExtension<renderer::ProbeVolumeWorld>() };
            auto &state{ mVolumes[id] };

            if ( volume.mBakeRequests != state.mBakeRequests ) {
                state.mBakeRequests = volume.mBakeRequests;

                if ( !file.mPath.IsEmpty() && CanBake() ) {
                    state.mStamp = file.mStamp;
                    Bake( world, id, description, eastl::move( file ) );
                    continue;
                }
            }

            // A volume that is dragged around is looked for again only where it comes to rest on new numbers.
            if ( state.mStamp == file.mStamp ) {
                continue;
            }

            state.mStamp = file.mStamp;

            if ( !probes.Load( id, file ) ) {
                const bool exists{ !file.mPath.IsEmpty() && file.mPath.Exists() };
                probes.SetState( id, exists ? renderer::ProbeVolumeState::eOutOfDate : renderer::ProbeVolumeState::eMissing );
            }
        }

        if ( auto *probes{ world.GetRenderState()->FindExtension<renderer::ProbeVolumeWorld>() } ) {
            probes->Retain( live );
        }

        std::erase_if( mVolumes, [&live]( const auto &entry ) {
            return eastl::find( live.begin(), live.end(), entry.first ) == live.end();
        } );
    }
}// namespace mikoto::scene
