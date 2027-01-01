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

#include <limits>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/ActorCreation.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/MeshResidency.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    using std::chrono::steady_clock;

    // How many meshes a frame looks at, and how many get their model or lose it.
    static constexpr u32 kMeshesPerFrame{ 4'096 };

    // A record is only compared with the number of the walk.
    static constexpr usize kRecordsPerFrame{ 65'536 };

    // Every batch has its turn once in this time.
    static constexpr std::chrono::milliseconds kReviewInterval{ 250 };

    // Models stay this long after nothing needs them; textures do the same by themselves.
    static constexpr std::chrono::seconds kReleaseDelay{ 10 };

    // Views of closed or hidden panels stop rendering.
    static constexpr std::chrono::seconds kViewTimeout{ 2 };

    // Of a mesh that isn't shown: out of range for every view.
    static constexpr f32 kHiddenRadius{ -std::numeric_limits<f32>::infinity() };

    // The local bounds as a conservative sphere in the world.
    static auto GetSphere( const MeshComponent &mesh, const TransformComponent &transform ) -> float4 {
        const auto &world{ transform.GetWorldTransform() };
        const auto &localExtent{ mesh.GetStreamingExtent() };
        const float3 center{ world * float4{ mesh.GetStreamingCenter(), 1.0f } };

        // Absolute basis vectors account for rotation and non-uniform scale.
        const float3 worldExtent{
            glm::abs( float3{ world[0] } ) * localExtent.x +
            glm::abs( float3{ world[1] } ) * localExtent.y +
            glm::abs( float3{ world[2] } ) * localExtent.z
        };

        return { center, glm::length( worldExtent ) };
    }

    auto MeshResidency::UpdateView( const void *owner, const Camera &camera, bool retainDistant ) -> void {
        MKT_BEGIN_PROFILER();

        auto view{ eastl::find_if( mViews.begin(), mViews.end(),
            [owner]( const View &candidate ) {
                return candidate.mOwner == owner;
            } ) };

        if ( view == mViews.end() ) {
            mViews.emplace_back();
            view = mViews.end() - 1;
        }

        // Keep some margin beyond the far plane to avoid dropping meshes at the
        // visible boundary. Views that retain distant geometry bypass this range.
        constexpr f32 rangeMargin{ 1.25f };
        const f32 range{ retainDistant ? std::numeric_limits<f32>::max() : camera.GetFarPlane() * rangeMargin };

        view->mOwner = owner;
        view->mPosition = camera.GetPosition();
        view->mRange = range;
        view->mLastSeen = steady_clock::now();
    }

    auto MeshResidency::Clear() -> void {
        // Where views look from doesn't depend on the actors.
        auto views{ eastl::move( mViews ) };
        *this = MeshResidency{};
        mViews = eastl::move( views );
    }

    auto MeshResidency::Update( World &world ) -> void {
        MKT_BEGIN_PROFILER();

        // A frame that took long must not pass for a time in which nothing was needed.
        const auto now{ steady_clock::now() };
        const auto elapsed{ eastl::min<Duration>( now - mLastUpdate, kReviewInterval ) };
        mLastUpdate = now;
        mTime += elapsed;

        eastl::erase_if( mViews, [now]( const View &view ) {
            return now - view.mLastSeen > kViewTimeout;
        } );

        QueueChanges( *world.GetGeometryChanges() );
        Walk( world );
        ProcessChanges( world );
        ReviewBatches( elapsed );
        ApplyModels( world );

        mSinceReview += elapsed;

        if ( mSinceReview >= kReviewInterval ) {
            mSinceReview = {};
            ReviewAreaLights( world );
            ReleaseModels( world.GetActorCreation() );
        }
    }

    // =================================================
    // What changed
    // =================================================

    auto MeshResidency::QueueChanges( const GeometryChanges &changes ) -> void {
        bool reset{};
        const auto pending{ changes.GetChangesSince( mCursor, reset ) };

        for ( const auto &change: pending ) {
            Queue( change.mEntity );
        }

        mCursor = changes.GetRevision();

        if ( reset ) {
            StartWalk();
        }
    }

    auto MeshResidency::Queue( const entt::entity entity ) -> void {
        const auto index{ entt::to_entity( entity ) };

        if ( index >= mQueuedFlags.size() ) {
            mQueuedFlags.resize( usize{ index } + 1, entt::null );
        }

        if ( mQueuedFlags[index] != entity ) {
            mQueuedFlags[index] = entity;
            mQueue.push_back( entity );
            ++mQueuedCount;
        }
    }

    auto MeshResidency::ProcessChanges( World &world ) -> void {
        for ( u32 count{}; count < kMeshesPerFrame && !mQueue.empty(); ++count ) {
            const auto entity{ mQueue.front() };
            mQueue.pop_front();
            ++mProcessedCount;

            if ( auto &flag{ mQueuedFlags[entt::to_entity( entity )] }; flag == entity ) {
                flag = entt::null;
            }

            Look( world, entity );
        }
    }

    // More changed than the journal keeps, or nothing is known yet. Worlds in which that happens every
    // frame are walked again and again, each walk to its end.
    auto MeshResidency::StartWalk() -> void {
        if ( mWalkStage != WalkStage::eDone ) {
            mWalksAgain = true;
            return;
        }

        ++mWalk;
        mHasWalked = false;
        mWalkStage = WalkStage::eMeshes;
        mWalkPlace = std::numeric_limits<usize>::max();
    }

    auto MeshResidency::Walk( World &world ) -> void {
        if ( mWalkStage == WalkStage::eMeshes ) {
            // From the back: what fills the place of a removed mesh comes from there and was looked at.
            // New meshes go there too, and have their own change.
            const auto &meshes{ world.GetRegistry().storage<MeshComponent>() };
            mWalkPlace = eastl::min<usize>( mWalkPlace, meshes.size() );

            for ( u32 count{}; count < kMeshesPerFrame && mWalkPlace > 0; ++count ) {
                --mWalkPlace;
                Look( world, meshes.data()[mWalkPlace] );
            }

            if ( mWalkPlace == 0 ) {
                mWalkStage = WalkStage::eRecords;
            }
        }
        else if ( mWalkStage == WalkStage::eRecords ) {
            const auto end{ eastl::min( mWalkPlace + kRecordsPerFrame, mRecords.size() ) };

            for ( ; mWalkPlace < end; ++mWalkPlace ) {
                if ( auto &record{ mRecords[mWalkPlace] }; record.mBatch != kNone && record.mWalk != mWalk ) {
                    RemoveMesh( record );
                }
            }

            if ( mWalkPlace >= mRecords.size() ) {
                mWalkStage = WalkStage::eDone;
                mHasWalked = true;

                if ( mWalksAgain ) {
                    mWalksAgain = false;
                    StartWalk();
                    mHasWalked = true;
                }
            }
        }
    }

    // =================================================
    // Batches and models
    // =================================================

    auto MeshResidency::Look( const World &world, const entt::entity entity ) -> void {
        const auto &registry{ world.GetRegistry() };
        const auto index{ entt::to_entity( entity ) };
        const bool isMesh{ registry.valid( entity ) && registry.all_of<MeshComponent, TransformComponent, TagComponent>( entity ) };

        // Another actor may have had the same index.
        if ( index < mRecords.size() && mRecords[index].mBatch != kNone ) {
            auto &record{ mRecords[index] };
            const bool isSame{ mBatches[record.mBatch].mMeshes[record.mPlace] == entity };

            if ( isSame != isMesh ) {
                RemoveMesh( record );
            }
        }

        if ( !isMesh ) {
            return;
        }

        const auto &[mesh, transform, tag]{ registry.get<MeshComponent, TransformComponent, TagComponent>( entity ) };
        const auto *component{ registry.try_get<MaterialComponent>( entity ) };
        static const material::MaterialHandle kNoMaterial{};
        const auto &material{ component ? component->GetMaterialReference() : kNoMaterial };

        if ( index >= mRecords.size() ) {
            mRecords.resize( usize{ index } + 1 );
        }

        auto &record{ mRecords[index] };

        // Mostly it stays where it is.
        const auto isInBatch{ [&]( const Batch &batch ) {
            return batch.mMaterial == material &&
                   ( batch.mModel == kNone ? mesh.GetModelPath().IsEmpty() : mModels[batch.mModel].mPath == mesh.GetModelPath() );
        } };

        if ( record.mBatch != kNone && !isInBatch( mBatches[record.mBatch] ) ) {
            RemoveMesh( record );
        }

        if ( record.mBatch == kNone ) {
            AddMesh( entity, FindBatch( FindModel( mesh.GetModelPath() ), material ) );
        }

        auto &batch{ mBatches[record.mBatch] };
        batch.mSpheres[record.mPlace] = GetSphere( mesh, transform );

        if ( !tag.IsActive() ) {
            batch.mSpheres[record.mPlace].w = kHiddenRadius;
        }

        // Physics and animation need their data wherever the actor is, hidden ones too.
        const bool isPinned{ registry.any_of<MeshColliderComponent, RigidBodyComponent, SkinnedMeshRenderer, MorphedMeshComponent>( entity ) };
        batch.mPinnedCount += as<u32>( isPinned ) - as<u32>( record.mIsPinned );
        record.mIsPinned = isPinned;
        record.mWalk = mWalk;

        const auto *model{ mesh.GetModelReference().GetPtr() };

        if ( batch.mModel != kNone && model ) {
            auto &demand{ mModels[batch.mModel] };
            demand.mIsKept |= mesh.HasArmature();

            // Whoever gave it a model wanted it loaded. That counts as a need like any other.
            if ( record.mModel != model ) {
                demand.mModel = mesh.GetModelReference();
                demand.mLastNeeded = mTime;
                demand.mIsWanted = true;
            }
        }

        NoteModel( record, model );
        SettleModel( batch.mModel );
    }

    auto MeshResidency::AddMesh( const entt::entity entity, const u32 batch ) -> void {
        auto &target{ mBatches[batch] };

        auto &record{ mRecords[entt::to_entity( entity )] };
        record.mBatch = batch;
        record.mPlace = as<u32>( target.mMeshes.size() );

        target.mMeshes.push_back( entity );
        target.mSpheres.emplace_back();

        if ( target.mModel != kNone ) {
            ++mModels[target.mModel].mMeshCount;
        }
    }

    auto MeshResidency::RemoveMesh( Record &record ) -> void {
        NoteModel( record, nullptr );

        const auto index{ record.mBatch };
        auto &batch{ mBatches[index] };
        batch.mPinnedCount -= as<u32>( record.mIsPinned );

        // The last one takes its place.
        const auto last{ batch.mMeshes.back() };
        batch.mMeshes[record.mPlace] = last;
        batch.mSpheres[record.mPlace] = batch.mSpheres.back();
        mRecords[entt::to_entity( last )].mPlace = record.mPlace;
        batch.mMeshes.pop_back();
        batch.mSpheres.pop_back();
        record = {};

        const auto model{ batch.mModel };

        if ( model != kNone ) {
            --mModels[model].mMeshCount;
        }

        if ( batch.mMeshes.empty() ) {
            RemoveBatch( index );
        }

        SettleModel( model );
    }

    auto MeshResidency::NoteModel( Record &record, const asset::Model *model ) -> void {
        if ( record.mModel == model ) {
            return;
        }

        const auto demand{ mBatches[record.mBatch].mModel };

        if ( record.mModel ) {
            const auto held{ mHeldModels.find( record.mModel ) };

            if ( --held->second == 0 ) {
                mHeldModels.erase( held );
            }

            if ( demand != kNone ) {
                --mModels[demand].mHolderCount;
            }
        }

        if ( model ) {
            ++mHeldModels[model];

            if ( demand != kNone ) {
                ++mModels[demand].mHolderCount;
            }
        }

        record.mModel = model;
    }

    auto MeshResidency::FindBatch( const u32 model, const material::MaterialHandle &material ) -> u32 {
        const auto [found, isNew]{ mBatchIndices.try_emplace( std::pair{ model, static_cast<const material::IMaterial *>( material.GetPtr() ) } ) };

        if ( !isNew ) {
            return found->second;
        }

        if ( mFreeBatches.empty() ) {
            mFreeBatches.push_back( as<u32>( mBatches.size() ) );
            mBatches.emplace_back();
        }

        const auto index{ mFreeBatches.back() };
        mFreeBatches.pop_back();
        found->second = index;

        auto &batch{ mBatches[index] };
        batch.mModel = model;
        batch.mMaterial = material;
        batch.mSurface = dynamic_cast<material::SurfaceMaterial *>( batch.mMaterial.GetPtr() );

        if ( model != kNone ) {
            batch.mPlaceInModel = as<u32>( mModels[model].mBatches.size() );
            mModels[model].mBatches.push_back( index );
        }

        return index;
    }

    auto MeshResidency::FindModel( const filesystem::Path &path ) -> u32 {
        // Such as a mesh made by a script: nothing could load it again.
        if ( path.IsEmpty() ) {
            return kNone;
        }

        const auto [found, isNew]{ mModelIndices.try_emplace( path ) };

        if ( !isNew ) {
            return found->second;
        }

        if ( mFreeModels.empty() ) {
            mFreeModels.push_back( as<u32>( mModels.size() ) );
            mModels.emplace_back();
        }

        const auto index{ mFreeModels.back() };
        mFreeModels.pop_back();
        found->second = index;

        mModels[index].mPath = path;
        mModels[index].mLastNeeded = mTime;
        return index;
    }

    auto MeshResidency::RemoveBatch( const u32 index ) -> void {
        auto &batch{ mBatches[index] };
        mBatchIndices.erase( std::pair{ batch.mModel, static_cast<const material::IMaterial *>( batch.mMaterial.GetPtr() ) } );

        if ( batch.mModel != kNone ) {
            auto &batches{ mModels[batch.mModel].mBatches };
            mBatches[batches.back()].mPlaceInModel = batch.mPlaceInModel;
            batches[batch.mPlaceInModel] = batches.back();
            batches.pop_back();
        }

        batch = {};
        mFreeBatches.push_back( index );
    }

    auto MeshResidency::SettleModel( const u32 model ) -> void {
        if ( model != kNone && !mModels[model].mIsListed && !IsSettled( mModels[model] ) ) {
            mModels[model].mIsListed = true;
            mUnsettled.push_back( model );
        }
    }

    // One without meshes isn't settled until ApplyModels removed it.
    auto MeshResidency::IsSettled( const ModelDemand &model ) -> bool {
        return model.mMeshCount != 0 && model.mHolderCount == ( model.mIsWanted ? model.mMeshCount : 0 );
    }

    // =================================================
    // What is needed
    // =================================================

    auto MeshResidency::IsInRange( const float4 &sphere ) const -> bool {
        for ( const auto &view: mViews ) {
            if ( glm::distance( float3{ sphere }, view.mPosition ) <= view.mRange + sphere.w ) {
                return true;
            }
        }

        return false;
    }

    auto MeshResidency::IsNeeded( Batch &batch ) const -> bool {
        if ( mViews.empty() || batch.mPinnedCount != 0 ) {
            return true;
        }

        // Mostly the same mesh as last time.
        if ( batch.mNearest < batch.mSpheres.size() && IsInRange( batch.mSpheres[batch.mNearest] ) ) {
            return true;
        }

        for ( u32 index{}; index < batch.mSpheres.size(); ++index ) {
            if ( IsInRange( batch.mSpheres[index] ) ) {
                batch.mNearest = index;
                return true;
            }
        }

        return false;
    }

    auto MeshResidency::ReviewBatches( const Duration elapsed ) -> void {
        const auto share{ std::chrono::duration<f64>{ elapsed } / std::chrono::duration<f64>{ kReviewInterval } };
        mDueBatches += share * as<f64>( mBatches.size() );

        const auto count{ eastl::min( as<usize>( mDueBatches ), mBatches.size() ) };
        mDueBatches -= as<f64>( count );

        for ( usize reviewed{}; reviewed < count; ++reviewed ) {
            mNextBatch = mNextBatch < mBatches.size() ? mNextBatch : 0;
            auto &batch{ mBatches[mNextBatch++] };

            if ( !batch.mMeshes.empty() ) {
                ReviewBatch( batch );
            }
        }
    }

    auto MeshResidency::ReviewBatch( Batch &batch ) -> void {
        const bool isNeeded{ IsNeeded( batch ) };

        if ( batch.mSurface ) {
            batch.mSurface->UpdateTextureResidency( isNeeded );
        }

        if ( batch.mModel == kNone ) {
            return;
        }

        auto &model{ mModels[batch.mModel] };

        if ( isNeeded ) {
            model.mLastNeeded = mTime;
            model.mIsWanted = true;
        }
        else if ( mHasWalked && !model.mIsKept && mTime - model.mLastNeeded >= kReleaseDelay ) {
            model.mIsWanted = false;
            model.mModel.Reset();
            model.mRequest = {};
        }

        SettleModel( batch.mModel );
    }

    // An emitting rectangle can light visible receivers while its own
    // mesh is culled, or have a material without any visible mesh at all.
    auto MeshResidency::ReviewAreaLights( World &world ) -> void {
        auto &registry{ world.GetRegistry() };

        for ( auto [entity, light, tag]: registry.view<LightComponent, TagComponent>().each() ) {
            if ( !light.IsTypeActive( graphics::LightType::eAreaLight ) ) {
                continue;
            }

            const auto &area{ light.Get<graphics::AreaLight>() };
            const auto *selected{ world.FindByID( area.GetEmissionSourceEntityID() ) };
            const auto sourceEntity{ area.GetEmissionSourceEntityID() ? ( selected ? selected->Get() : entt::null ) : entity };
            const auto *source{ registry.try_get<MaterialComponent>( sourceEntity ) };

            if ( auto *surface{ source ? dynamic_cast<material::SurfaceMaterial *>( source->GetMaterial().GetPtr() ) : nullptr } ) {
                surface->UpdateTextureResidency( tag.IsActive() && area.GetShape() == graphics::AreaLightShape::eRectangle &&
                                                 area.IsMaterialEmissionEnabled() );
            }
        }
    }

    // =================================================
    // Loading and letting go
    // =================================================

    auto MeshResidency::ApplyModels( World &world ) -> void {
        auto budget{ kMeshesPerFrame };

        for ( usize index{}; index < mUnsettled.size() && budget != 0; ) {
            const auto place{ mUnsettled[index] };
            auto &model{ mModels[place] };

            if ( model.mMeshCount == 0 ) {
                mModelIndices.erase( model.mPath );
                model = {};
                mFreeModels.push_back( place );
            }
            else if ( !ApplyModel( world, model, budget ) ) {
                ++index;
                continue;
            }

            model.mIsListed = false;
            mUnsettled[index] = mUnsettled.back();
            mUnsettled.pop_back();
        }
    }

    auto MeshResidency::ApplyModel( World &world, ModelDemand &model, u32 &budget ) -> bool {
        if ( model.mIsWanted && !model.mModel ) {
            if ( model.mRequest.GetState() == asset::AssetState::eUnloaded ) {
                model.mRequest = asset::AssetRegistryService::Get()->Load<asset::Model>( asset::AssetRef<asset::Model>{ model.mPath } );
            }

            model.mModel = model.mRequest.GetIfReady();

            if ( !model.mModel ) {
                return false;
            }

            model.mRequest = {};
        }

        // Once through its meshes at most. Those that were missed have their turn in the next frame.
        auto &registry{ world.GetRegistry() };

        while ( budget != 0 && !IsSettled( model ) ) {
            if ( model.mNextBatch >= model.mBatches.size() ) {
                model.mNextBatch = 0;
                model.mNextMesh = 0;
                break;
            }

            const auto &batch{ mBatches[model.mBatches[model.mNextBatch]] };

            if ( model.mNextMesh >= batch.mMeshes.size() ) {
                ++model.mNextBatch;
                model.mNextMesh = 0;
                continue;
            }

            const auto entity{ batch.mMeshes[model.mNextMesh++] };
            --budget;

            // It may be gone or show something else by now, which the queue will tell.
            auto *mesh{ registry.valid( entity ) ? registry.try_get<MeshComponent>( entity ) : nullptr };

            if ( mesh && mesh->GetModelPath() == model.mPath && mesh->GetModelReference().IsEmpty() == model.mIsWanted ) {
                mesh->SetResidentModel( model.mModel );
                NoteModel( mRecords[entt::to_entity( entity )], model.mModel.GetPtr() );
            }
        }

        return IsSettled( model );
    }

    // What creates actors keeps the imported materials of a model, and with them the model. An actor that
    // wasn't looked at yet may have it, so everything that waited at that time goes first.
    auto MeshResidency::ReleaseModels( ActorCreation &creation ) -> void {
        if ( !mHasWalked ) {
            return;
        }

        creation.ReleaseModels( [this]( const asset::Model *model ) {
            if ( mHeldModels.contains( model ) ) {
                mUnheldModels.erase( model );
                return false;
            }

            if ( mUnheldModels.try_emplace( model, mQueuedCount ).first->second > mProcessedCount ) {
                return false;
            }

            mUnheldModels.erase( model );
            return true;
        } );
    }
}// namespace mikoto::scene
