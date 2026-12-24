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

#include <EASTL/algorithm.h>

#include <Application/BackgroundTasks.hh>
#include <Application/EditorState.hh>
#include <Application/RiverBake.hh>
#include <Application/SceneUndo.hh>
#include <Application/TerrainPaths.hh>
#include <Application/TerrainTools.hh>
#include <Application/WaterTools.hh>

#include <Logging/Logger.hh>
#include <Core/String.hh>

#include <Particles/ParticleEffect.hh>
#include <Particles/ParticleEmitterPreset.hh>
#include <Particles/ParticleSimulatorComponent.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // A river that drops at least this steeply falls: metres down for each metre along.
    static constexpr f32 kFallSteepness{ .5f };
    static constexpr f32 kLowestFall{ 1.0f };// Metres.

    // The river's bed reaches this much below the water that stands in it, and its banks slope up to the
    // ground over this many of its widths.
    static constexpr f32 kBedMargin{ .1f };
    static constexpr f32 kBankShare{ .75f };

    static constexpr const char *kFlowFolder{ "Rivers" };

    static auto GetID( const scene::Actor &actor ) -> u64 {
        return static_cast<u64>( actor.GetComponent<scene::TagComponent>().GetGuid() );
    }

    static auto GetBakeKey( const u64 river ) -> eastl::string {
        return string::Format( "river_bake_{}", river );
    }

    static auto MakeCourse( const scene::Actor &river ) -> scene::RiverCourse {
        return scene::RiverCourse{ river.GetComponent<scene::SplineComponent>(), river.GetComponent<scene::RiverComponent>().GetSettings(),
            river.GetComponent<scene::TransformComponent>().GetWorldTransform() };
    }

    // White drops that are thrown up, fall back and thin out.
    static auto MakeSprayPreset() -> particles::ParticleEmitterPreset {
        particles::ParticleEmitterPreset preset{};
        preset.mMaxParticles = 6000;
        preset.mEmissionRate = 1500.0f;
        preset.mLifetime = 1.2f;
        preset.mLifetimeVariation = .5f;
        preset.mSpeed = 3.0f;
        preset.mSpeedVariation = 1.5f;
        preset.mConeAngle = 45.0f;
        preset.mAcceleration = { 0.0f, -6.0f, 0.0f };
        preset.mDrag = .8f;
        preset.mStartSize = .12f;
        preset.mEndSize = .7f;
        preset.mStartColor = { .92f, .96f, 1.0f, .5f };
        preset.mEndColor = { .92f, .96f, 1.0f, 0.0f };
        return preset;
    }

    static auto AddEffect( EditorState &state, scene::Actor &parent, const core::cstr nameKey, const particles::ParticleEmitterDescription &description,
        const float3 &position ) -> void {
        auto *actor{ state.mActiveScene->CreateActor( &parent, MKT_LOC( nameKey ) ) };

        if ( !actor ) {
            return;
        }

        const auto toParent{ glm::inverse( parent.GetComponent<scene::TransformComponent>().GetWorldTransform() ) };
        actor->GetComponent<scene::TransformComponent>().SetTransform( toParent * glm::translate( float4x4{ 1.0f }, position ) );
        actor->AddComponent<particles::ParticleSimulatorComponent>().SetEffect(
            particles::ParticleEffectHandle::New( eastl::vector{ particles::ParticleEmitterHandle::New( description ) } ) );
        RecordCreatedActor( state, *actor );
    }

    auto AddSeaSpray( EditorState &state, scene::Actor &water ) -> void {
        auto description{ MakeSprayPreset().ToDescription() };

        // Born on the crests instead of around the emitter, and thrown the way the water faces there.
        for ( auto &module: description.GetStack( particles::ParticleStage::eParticleSpawn ) ) {
            if ( module.mType == particles::ParticleModuleType::eShapeLocation ) {
                module = particles::ParticleModule::Create( particles::ParticleModuleType::eWaterCrests );
            }
            else if ( module.mType == particles::ParticleModuleType::eInitialVelocity ) {
                module.SetValue( particles::InitialVelocityParameters::kMode, float4{ static_cast<f32>( particles::ParticleVelocityMode::eNormal ), 0, 0, 0 } );
            }
        }

        const float3 position{ water.GetComponent<scene::TransformComponent>().GetWorldTransform()[3] };
        AddEffect( state, water, "water_spray_actor", description, position );
    }

    auto FindFalls( const scene::RiverCourse &course ) -> eastl::vector<scene::RiverSection> {
        eastl::vector<scene::RiverSection> falls{};
        f32 drop{};

        for ( usize index{ 1 }; index < course.GetSections().size(); ++index ) {
            const auto &before{ course.GetSections()[index - 1] };
            const auto &section{ course.GetSections()[index] };
            const f32 down{ before.mPosition.y - section.mPosition.y };
            const f32 along{ glm::distance( float2{ before.mPosition.x, before.mPosition.z }, float2{ section.mPosition.x, section.mPosition.z } ) };

            if ( down > kFallSteepness * along ) {
                drop += down;
                continue;
            }

            if ( drop >= kLowestFall ) {
                falls.push_back( before );
            }

            drop = 0.0f;
        }

        return falls;
    }

    auto AddFallMist( EditorState &state, scene::Actor &river ) -> void {
        for ( const auto &fall: FindFalls( MakeCourse( river ) ) ) {
            auto preset{ MakeSprayPreset() };
            preset.mMaxParticles = 1200;
            preset.mEmissionRate = 220.0f;
            preset.mLifetime = 2.5f;
            preset.mSpeed = 2.5f;
            preset.mAcceleration = { 0.0f, -1.2f, 0.0f };
            preset.mRadius = fall.mHalfWidth;
            preset.mStartSize = .5f;
            preset.mEndSize = 3.0f;
            preset.mStartColor.w = .22f;
            AddEffect( state, river, "river_mist_actor", preset.ToDescription(), fall.mPosition );
        }
    }

    // The terrain under a place of the world, or null.
    static auto FindTerrain( scene::World &world, const float3 &place ) -> scene::Actor * {
        for ( const auto [entity, landscape, transform, tag]:
            world.GetRegistry().view<scene::LandscapeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto description{ landscape.GetWorldDescription() };
            const float3 local{ glm::inverse( transform.GetWorldTransform() ) * float4{ place, 1.0f } };
            const auto uv{ ( float2{ local.x, local.z } - description.mOrigin ) / description.GetWorldSize() };

            if ( tag.IsActive() && uv.x >= 0.0f && uv.y >= 0.0f && uv.x <= 1.0f && uv.y <= 1.0f ) {
                return world.FindByID( tag.GetGuid() );
            }
        }

        return nullptr;
    }

    auto CarveRiverBed( EditorState &state, scene::Actor &river ) -> void {
        const auto course{ MakeCourse( river ) };
        auto *terrain{ course.GetSections().empty() ? nullptr : FindTerrain( *state.mActiveScene, course.GetSections().front().mPosition ) };

        if ( !terrain ) {
            MKT_CORE_LOGGER_WARN( "{}", MKT_LOC( "river_no_terrain" ).c_str() );
            return;
        }

        auto &landscape{ terrain->GetComponent<scene::LandscapeComponent>() };
        const auto &settings{ river.GetComponent<scene::RiverComponent>().GetSettings() };
        auto before{ CaptureTerrain( landscape ) };
        auto layers{ landscape.GetEditLayers() };
        auto layer{ eastl::find_if( layers.begin(), layers.end(), [&]( const renderer::TerrainEditLayer &candidate ) {
            return candidate.mKind == renderer::TerrainEditLayerKind::ePath && candidate.mSpline == GetID( river );
        } ) };

        if ( layer == layers.end() ) {
            layers.push_back( {
                .mName = river.GetComponent<scene::TagComponent>().GetTag(),
                .mKind = renderer::TerrainEditLayerKind::ePath,
                .mSpline = GetID( river ),
            } );
            layer = layers.end() - 1;
        }

        layer->mWidth = settings.mWidth;
        layer->mDepth = settings.mDepth + kBedMargin;
        layer->mFalloff = settings.mWidth * kBankShare;
        landscape.SetEditLayers( eastl::move( layers ) );
        ComposeTerrain( *state.mActiveScene, *terrain );
        state.mUndo.Push( state, MKT_LOC( "undo_carve_river" ), eastl::make_unique<TerrainEditCommand>( GetID( *terrain ), eastl::move( before ), CaptureTerrain( landscape ) ) );
        state.mHasUnsavedChanges = true;
    }

    auto IsBakingRiver( const BackgroundTasks &tasks, const scene::Actor &river ) -> bool {
        return tasks.IsRunning( GetBakeKey( GetID( river ) ) );
    }

    auto BakeRiver( EditorState &state, BackgroundTasks &tasks, scene::Actor &river ) -> void {
        const auto assets{ state.mCommands.mGetProjectAssets ? state.mCommands.mGetProjectAssets() : filesystem::Path{} };

        if ( assets.IsEmpty() ) {
            MKT_CORE_LOGGER_WARN( "{}", MKT_LOC( "river_bake_needs_project" ).c_str() );
            return;
        }

        auto course{ MakeCourse( river ) };
        auto ground{ MeasureRiverGround( *state.mActiveScene, course ) };

        if ( !ground.IsOpen( course ) ) {
            MKT_CORE_LOGGER_WARN( "{}", MKT_LOC( "river_bake_blocked" ).c_str() );
            return;
        }

        const auto id{ GetID( river ) };
        const auto folder{ assets.GetPathTyped<std::filesystem::path>() / kFlowFolder };
        const auto name{ string::Format( "River_{:x}{}", id, scene::RiverFlow::kExtension ) };
        const filesystem::Path file{ folder / name.c_str() };
        const auto settings{ river.GetComponent<scene::RiverComponent>().GetSettings() };
        const auto *world{ state.mActiveScene };

        const bool started{ tasks.Start( GetBakeKey( id ), MKT_LOC( "river_bake_running" ),
            [&state, world, id, folder, file, settings, course = eastl::move( course ), ground = eastl::move( ground )]( BackgroundTaskProgress &progress ) {
                static constexpr f32 kPercent{ 100.0f };
                progress.SetTotal( static_cast<usize>( kPercent ) );

                const auto flow{ SimulateRiver( course, ground, settings, [&]( const f32 share ) {
                    while ( static_cast<f32>( progress.GetCompleted() ) < glm::min( share, 1.0f ) * kPercent ) {
                        progress.Advance();
                    }

                    return !progress.IsCancelled();
                } ) };

                std::error_code error{};
                std::filesystem::create_directories( folder, error );
                const bool isSaved{ flow && scene::RiverFlow::Save( file, *flow ) };

                // Back on the main thread; the scene may be another one by now, or the river gone.
                return BackgroundTasks::Finisher{ [&state, world, id, file, isSaved, wasStopped = !flow]() {
                    auto *actor{ state.mActiveScene == world ? state.mActiveScene->FindByID( id ) : nullptr };

                    if ( wasStopped || !actor || !actor->HasComponent<scene::RiverComponent>() ) {
                        return;
                    }

                    if ( !isSaved ) {
                        MKT_CORE_LOGGER_ERROR( "Cannot write '{}'.", file.GetC_Str() );
                        return;
                    }

                    const ScopedActorEdit edit{ state, MKT_LOC( "undo_bake_river" ), eastl::span<const u64>{ &id, 1 } };
                    actor->GetComponent<scene::RiverComponent>().SetFlow( file );
                    state.mHasUnsavedChanges = true;
                } };
            } ) };

        if ( !started ) {
            MKT_CORE_LOGGER_WARN( "{}", MKT_LOC( "river_bake_running" ).c_str() );
        }
    }
}// namespace mikoto::editor
