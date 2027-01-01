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

#include <EASTL/vector.h>

#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>
#include <Animation/Utility.hh>

#include <Core/Profiler.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Particles/ParticleSimulatorComponent.hh>
#include <Particles/ParticleWorldSystem.hh>

namespace mikoto::particles {

    auto ParticleWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eSimulation;
    }

    static auto GetMeshTriangles( const scene::Actor &actor ) -> core::usize {
        const auto *mesh{ actor.HasComponent<scene::MeshComponent>() ? actor.GetComponent<scene::MeshComponent>().GetMesh() : nullptr };
        return mesh ? mesh->GetCollisionIndices().size() / 3 : 0;
    }

    auto FindParticleMesh( const scene::World &world, const scene::Actor &owner, const ParticleSimulatorComponent &simulator ) -> const scene::Actor * {
        const auto *source{ simulator.GetMeshSource() != 0 ? world.FindByID( simulator.GetMeshSource() ) : &owner };

        if ( source == nullptr ) {
            return nullptr;
        }

        const scene::Actor *best{};
        core::usize most{};
        eastl::vector<const scene::Actor *> open{ source };

        while ( !open.empty() ) {
            const auto *actor{ open.back() };
            open.pop_back();

            if ( const auto triangles{ GetMeshTriangles( *actor ) }; triangles > most ) {
                most = triangles;
                best = actor;
            }

            if ( actor->HasComponent<scene::RelationComponent>() ) {
                for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
                    if ( const auto *found{ world.FindByID( child ) } ) {
                        open.push_back( found );
                    }
                }
            }
        }

        return best;
    }

    auto ParticleWorldSystem::GetTable( const asset::ModelHandle &model, const asset::MeshNode &mesh ) -> ParticleMeshTableHandle {
        auto &entry{ mTables[&mesh] };
        auto table{ entry.lock() };

        if ( !table ) {
            table = eastl::make_shared<const ParticleMeshTable>( model, mesh );
            entry = table;
        }

        return table;
    }

    auto ParticleWorldSystem::MakeMeshPose( const scene::World &world, const scene::Actor &owner, const ParticleSimulatorComponent &simulator, const core::float4x4 &emitter ) -> ParticleMeshPose {
        const auto *actor{ FindParticleMesh( world, owner, simulator ) };

        if ( actor == nullptr ) {
            return {};
        }

        const auto &component{ actor->GetComponent<scene::MeshComponent>() };
        const auto &mesh{ *component.GetMesh() };
        auto pose{ ParticleMeshPose::Create( GetTable( component.GetModel(), mesh ), actor->GetComponent<scene::TransformComponent>().GetWorldTransform(), emitter ) };

        if ( !pose.IsValid() || !pose.mTable->IsSkinned() || !actor->HasComponent<scene::SkinnedMeshRenderer>() ) {
            return pose;
        }

        // The palette the renderer skins this mesh with, from the same animator.
        if ( const auto *animator{ world.GetAnimation().Find( actor->GetComponent<scene::SkinnedMeshRenderer>().GetAnimatorID() ) } ) {
            const auto &binding{ mesh.GetSkinBinding() };
            const auto &joints{ animator->GetJointModelMatrices( binding.mRigIndex ) };
            pose.mPalette.assign( binding.mJoints.size(), core::float4x4{ 1.0f } );

            if ( joints.empty() || !animation::BuildSkinningPalette( binding, { joints.data(), joints.size() }, { pose.mPalette.data(), pose.mPalette.size() } ) ) {
                pose.mPalette.clear();
            }
        }

        return pose;
    }

    // Looks at places around the emitter or the camera, and keeps those where a crest breaks. The
    // water's own spray setting says how many of them throw drops.
    static auto FindCrests( const scene::World &world, const ParticleModule &module, const core::float4x4 &emitter, ParticleRandom &random ) -> eastl::vector<ParticleMeshPoint> {
        using P = WaterCrestParameters;
        static constexpr core::u32 kProbeCount{ 192 };

        const auto *camera{ module.GetBool( P::kFollowView ) ? world.GetMainCamera() : nullptr };
        const core::float3 center{ ( camera ? camera->GetComponent<scene::TransformComponent>().GetWorldTransform() : emitter )[3] };
        const auto toEmitter{ glm::inverse( emitter ) };
        eastl::vector<ParticleMeshPoint> crests{};

        for ( const auto [entity, water, simulation, tag]:
            world.GetRegistry().view<scene::WaterRenderComponent, scene::WaterSimulationComponent, scene::TagComponent>().each() ) {
            const core::f32 spray{ simulation.GetCurrentSettings().mSpray };

            if ( !tag.IsActive() || spray <= 0.0f ) {
                continue;
            }

            for ( core::u32 probe{}; probe < kProbeCount; ++probe ) {
                const core::f32 angle{ random.Next() * glm::two_pi<core::f32>() };
                const core::f32 distance{ module.GetFloat( P::kRadius ) * glm::sqrt( random.Next() ) };
                const auto sample{ scene::SampleWater( world, entity, center + core::float3{ glm::cos( angle ) * distance, 0.0f, glm::sin( angle ) * distance } ) };

                if ( sample && sample->mFoam >= module.GetFloat( P::kFoam ) && random.Next() < sample->mFoam * spray ) {
                    crests.push_back( {
                        .mPosition = core::float3{ toEmitter * core::float4{ sample->mPoint, 1.0f } },
                        .mNormal = glm::normalize( core::float3{ toEmitter * core::float4{ sample->mNormal, 0.0f } } ),
                    } );
                }
            }
        }

        return crests;
    }

    // Direct3D 11 and OpenGL draw what the processor moved. A server draws nothing, so nothing has to move there.
    static auto IsGpuAvailable() -> bool {
        const auto *rendering{ renderer::RenderSystem::GetPtr() };
        const auto *device{ rendering ? rendering->GetGpuDevice() : nullptr };
        return !device || device->IsGraphicsApi( renderer::rhi::GraphicsAPI::eNull ) ||
               device->IsFeatureSupported( renderer::rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables );
    }

    auto ParticleWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( frame.mState == scene::WorldState::eIdle ) {
            return;
        }

        const bool isGpuAvailable{ IsGpuAvailable() };
        std::erase_if( mTables, []( const auto &entry ) { return entry.second.expired(); } );

        // Script and animation transforms were published before this phase. Simulated bodies
        // still show last update's pose: their step is running alongside this phase.
        for ( auto [entity, simulator, transform, tag]:
            frame.mWorld.GetRegistry().view<ParticleSimulatorComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto &placement{ transform.GetWorldTransform() };
            simulator.SetGpuAvailable( isGpuAvailable );

            if ( simulator.UsesMesh() ) {
                const auto *owner{ frame.mWorld.FindByID( tag.GetGuid() ) };
                simulator.SetMeshPose( owner ? MakeMeshPose( frame.mWorld, *owner, simulator, placement ) : ParticleMeshPose{} );
            }

            else if ( const auto *module{ simulator.GetWaterCrests() } ) {
                simulator.SetMeshPose( { .mCrests = FindCrests( frame.mWorld, *module, placement, mRandom ) } );
            }

            simulator.Update( frame.mTime.mDelta, placement, tag.GetGuid() );
        }
    }
}// namespace mikoto::particles
