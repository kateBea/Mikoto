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
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Threading/TaskService.hh>

#include <Assets/AssetRegistryService.hh>

#include <Renderer/Core/GeometryTypes.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/ForwardRenderer/Passes/FarGroveWorld.hh>

#include <Scene/Camera.hh>
#include <Scene/GameView.hh>
#include <Scene/World.hh>
#include <Scene/WorldPartition.hh>

namespace mikoto::renderer {
    using namespace mikoto::core;

    static constexpr f32 kFadeSeconds{ 0.5f };       // a card stays that long over the meshes that replace it
    static constexpr f32 kFarFade{ 0.05f };          // of the distance where cards end
    static constexpr usize kPictureBudget{ 256ull << 20 };
    static constexpr u32 kLoadsAtOnce{ 2 };
    static constexpr u64 kFramesUnwanted{ 120 };     // before a picture may go

    // A grove's picture takes over where its texels are this many lines tall, and is all there a quarter farther.
    static constexpr f32 kLinesPerTexel{ 1.5f };
    static constexpr f32 kPictureFade{ 1.25f };

    FarGroveWorld::FarGroveWorld( WorldRenderState & ) {
    }

    static auto HasImpostor( const filesystem::Path &model ) -> bool {
        std::error_code error{};
        return std::filesystem::is_regular_file( asset::Impostor::GetPath( model ).GetPathTyped<std::filesystem::path>(), error );
    }

    auto FarGroveWorld::Reset( const scene::World &world ) -> void {
        const auto &partition{ world.GetPartition() };
        const auto &groves{ partition.GetFarGroves() };

        mGrovesRevision = partition.GetFarGrovesRevision();
        mReadyModels = 0;
        mPictureBytes = 0;
        mLoadsUnderway = 0;
        mModels.clear();
        mGroves.clear();
        mCards.clear();
        mPictures.clear();
        ++mRevision;

        // Only models with pictures: the others aren't shown, and would be loaded for nothing.
        for ( const auto &path: groves.mModels ) {
            mModels.push_back( HasImpostor( path ) ? asset::AssetRegistryService::Get()->Load<asset::Model>( asset::AssetRef<asset::Model>{ path } )
                                                   : asset::AssetHandle<asset::Model>{} );
        }

        mGroves.resize( groves.mGroves.size() );

        for ( usize index{}; index < mGroves.size(); ++index ) {
            mGroves[index].mIsLoaded = partition.IsCellLoaded( groves.mGroves[index].mCell );
        }

        BuildCards( groves );
    }

    // The card of a model whose mesh stands at @p mesh, as GeometryWorld::UpdateImpostor places it.
    static auto PlaceCard( const scene::FarMesh &mesh, const asset::MeshNode &node, const float4 &sphere ) -> FarCardRecord {
        const auto &rows{ mesh.mPlace };
        const auto place{ glm::transpose( float4x4{ rows[0], rows[1], rows[2], float4{ 0.0f, 0.0f, 0.0f, 1.0f } } ) };
        const auto model{ place * glm::inverse( node.GetTransform() ) };
        const float3 lengths{ glm::length( float3{ model[0] } ), glm::length( float3{ model[1] } ), glm::length( float3{ model[2] } ) };
        const auto rotation{ glm::quat_cast( float3x3{ float3{ model[0] } / lengths.x, float3{ model[1] } / lengths.y, float3{ model[2] } / lengths.z } ) };

        return FarCardRecord{
            .mCenter = float3{ model * float4{ float3{ sphere }, 1.0f } },
            .mRadius = sphere.w * glm::max( lengths.x, glm::max( lengths.y, lengths.z ) ),
            .mRotation = { rotation.x, rotation.y, rotation.z, rotation.w },
        };
    }

    auto FarGroveWorld::BuildCards( const scene::FarGroves &groves ) -> void {
        MKT_BEGIN_PROFILER();

        // The groves' own pictures keep their places in front.
        mCards.resize( mGroves.size() );
        eastl::vector<asset::ModelHandle> models{};
        eastl::vector<u32> pictures{};

        for ( const auto &request: mModels ) {
            auto model{ request.GetIfReady() };
            u32 picture{};

            if ( model && model->GetImpostor() ) {
                const auto found{ eastl::find( mPictures.begin(), mPictures.end(), model->GetImpostor() ) };
                picture = as<u32>( found - mPictures.begin() );

                if ( found == mPictures.end() ) {
                    mPictures.push_back( model->GetImpostor() );
                }
            }
            else {
                model = {};
            }

            models.push_back( eastl::move( model ) );
            pictures.push_back( picture );
        }

        for ( u32 index{}; index < mGroves.size(); ++index ) {
            auto &grove{ mGroves[index] };
            grove.mFirstCard = as<u32>( mCards.size() );
            grove.mReach = 0.0f;

            for ( const auto &mesh: groves.mGroves[index].mMeshes ) {
                const auto &model{ models[mesh.mModel] };

                // One mesh of a model brings the card along for all of them.
                if ( !model || mesh.mMeshIndex >= model->GetMeshNodeCount() || mesh.mMeshIndex != model->GetImpostorCarrier() ) {
                    continue;
                }

                auto card{ PlaceCard( mesh, model->GetMeshNode( mesh.mMeshIndex ), model->GetImpostor()->GetSphere() ) };
                card.mPicture = pictures[mesh.mModel];
                card.mGrove = index;
                grove.mReach = glm::max( grove.mReach, glm::length( card.mCenter ) + card.mRadius );
                mCards.push_back( card );
            }

            grove.mCardCount = as<u32>( mCards.size() ) - grove.mFirstCard;
        }

        ++mRevision;
    }

    auto FarGroveWorld::Update( const scene::World &world ) -> void {
        MKT_BEGIN_PROFILER();

        const auto &partition{ world.GetPartition() };
        ++mFrame;

        if ( mGrovesRevision != partition.GetFarGrovesRevision() ) {
            Reset( world );
        }

        if ( mGroves.empty() ) {
            return;
        }

        const auto ready{ as<usize>( eastl::count_if( mModels.begin(), mModels.end(), []( const auto &request ) {
            return static_cast<bool>( request.GetIfReady() );
        } ) ) };

        if ( ready != mReadyModels ) {
            mReadyModels = ready;
            BuildCards( partition.GetFarGroves() );
        }

        const auto &groves{ partition.GetFarGroves().mGroves };

        for ( usize index{}; index < mGroves.size(); ++index ) {
            auto &grove{ mGroves[index] };
            const auto isLoaded{ partition.IsCellLoaded( groves[index].mCell ) };

            if ( isLoaded && !grove.mIsLoaded ) {
                grove.mLoadedSince = Clock::now();
            }

            grove.mIsLoaded = isLoaded;
        }

        TakePictures();
    }

    auto FarGroveWorld::TakePictures() -> void {
        for ( u32 index{}; index < mGroves.size(); ++index ) {
            auto &grove{ mGroves[index] };

            if ( !grove.mLoad || !grove.mLoad->mIsDone.load( std::memory_order_acquire ) ) {
                continue;
            }

            const auto picture{ eastl::exchange( grove.mLoad, {} )->mPicture };
            --mLoadsUnderway;
            grove.mIsMissing = !picture;

            if ( !picture ) {
                continue;
            }

            auto place{ eastl::find( mPictures.begin(), mPictures.end(), asset::ImpostorHandle{} ) };

            if ( place == mPictures.end() ) {
                mPictures.push_back();
                place = mPictures.end() - 1;
            }

            *place = picture;
            mPictureBytes += picture->GetMemoryBytes();
            grove.mHasPicture = true;

            const auto sphere{ picture->GetSphere() };
            mCards[index] = FarCardRecord{
                .mCenter = float3{ sphere },
                .mRadius = sphere.w,
                .mRotation = { 0.0f, 0.0f, 0.0f, 1.0f },
                .mPicture = as<u32>( place - mPictures.begin() ),
                .mGrove = index,
            };
            ++mRevision;
        }
    }

    auto FarGroveWorld::DropPicture( const u32 grove ) -> void {
        auto &picture{ mPictures[mCards[grove].mPicture] };
        mPictureBytes -= picture->GetMemoryBytes();
        picture = {};
        mGroves[grove].mHasPicture = false;
    }

    // The nearest first: far ones look alike as single cards.
    auto FarGroveWorld::RequestPictures( const scene::World &world, eastl::vector<Wish> &wishes ) -> void {
        eastl::sort( wishes.begin(), wishes.end(), []( const Wish &a, const Wish &b ) {
            return a.mDistance < b.mDistance;
        } );

        const auto &partition{ world.GetPartition() };

        for ( const auto &wish: wishes ) {
            auto &grove{ mGroves[wish.mGrove] };

            if ( mLoadsUnderway >= kLoadsAtOnce ) {
                break;
            }

            if ( grove.mHasPicture || grove.mIsMissing || grove.mLoad ) {
                continue;
            }

            if ( mPictureBytes >= kPictureBudget ) {
                const auto oldest{ eastl::min_element( mGroves.begin(), mGroves.end(), []( const Grove &a, const Grove &b ) {
                    return ( a.mHasPicture ? a.mLastWanted : ~u64{} ) < ( b.mHasPicture ? b.mLastWanted : ~u64{} );
                } ) };

                if ( oldest->mLastWanted + kFramesUnwanted > mFrame ) {
                    break;
                }

                DropPicture( as<u32>( oldest - mGroves.begin() ) );
            }

            grove.mLoad = eastl::make_shared<PictureLoad>();
            ++mLoadsUnderway;

            const auto path{ scene::FarGroves::GetPicturePath( partition.GetFarDirectory(), partition.GetFarGroves().mGroves[wish.mGrove] ) };
            threading::TaskService::Get()->ExecuteWorkerTask( [load = grove.mLoad, path] {
                try {
                    if ( HasImpostor( path ) ) {
                        load->mPicture = asset::Impostor::Load( path );
                    }

                    if ( load->mPicture ) {
                        load->mPicture->CreateTextures( *RenderSystem::Get()->GetGpuDevice() );
                    }
                } catch ( const std::exception &exception ) {
                    load->mPicture = {};
                    MKT_CORE_LOGGER_ERROR( "Picture of a grove, {}: {}", path.GetC_Str(), exception.what() );
                }

                load->mIsDone.store( true, std::memory_order_release );
            } );
        }
    }

    auto FarGroveWorld::Choose( const scene::World &world, const scene::Camera &camera, const f32 lines, FarGroveView &view ) -> void {
        MKT_BEGIN_PROFILER();

        view.mEntries.clear();
        view.mOrigins.clear();

        const auto &partition{ world.GetPartition() };
        const auto &groves{ partition.GetFarGroves().mGroves };
        const auto farthest{ as<f32>( partition.GetSettings().mFarRadius ) };
        const auto now{ Clock::now() };
        const auto perMeter{ camera.GetProjection()[1][1] * lines };// at a distance of one meter, for a sphere's radius

        struct Shown {
            f32 mDistance{};
            u32 mGrove{};
            f32 mPlants{};
            f32 mPicture{};
        };

        eastl::vector<Shown> shown{};
        eastl::vector<Wish> wishes{};
        view.mOrigins.reserve( mGroves.size() );

        for ( u32 index{}; index < mGroves.size(); ++index ) {
            auto &grove{ mGroves[index] };
            const float3 origin{ groves[index].mOrigin - world.GetOrigin() };
            view.mOrigins.push_back( float4{ origin, 0.0f } );

            const std::chrono::duration<f32> loaded{ now - grove.mLoadedSince };
            const auto there{ grove.mIsLoaded ? 1.0f - loaded.count() / kFadeSeconds : 1.0f };
            const auto distance{ glm::length( origin - camera.GetPosition() ) };
            const auto fade{ glm::min( there, ( farthest - distance ) / glm::max( farthest * kFarFade, 1.0f ) ) };

            if ( fade <= 0.0f || ( grove.mCardCount == 0 && !grove.mHasPicture && grove.mIsMissing ) ) {
                continue;
            }

            // Until it has its picture, half a grove's size is a guess for how large that would be.
            static constexpr u32 kPictureTexels{ scene::FarGroves::kPictureResolution };
            const auto radius{ grove.mHasPicture ? mCards[index].mRadius : glm::max( grove.mReach, as<f32>( scene::FarGroves::kGroveSize * 0.5 ) ) };
            const auto height{ radius * perMeter / glm::max( distance, radius ) };
            const auto limit{ as<f32>( kPictureTexels ) * kLinesPerTexel };
            const auto pictured{ glm::clamp( ( limit * kPictureFade - height ) / ( limit * ( kPictureFade - 1.0f ) ), 0.0f, 1.0f ) };

            if ( pictured > 0.0f ) {
                grove.mLastWanted = mFrame;
                wishes.push_back( { .mDistance = distance, .mGrove = index } );
            }

            math::Bounds bounds{};
            const float3 reach{ grove.mHasPicture ? glm::max( grove.mReach, glm::length( mCards[index].mCenter ) + radius ) : grove.mReach };
            bounds.Include( origin - reach );
            bounds.Include( origin + reach );

            if ( !scene::IsInView( camera, bounds ) ) {
                continue;
            }

            // Both show while one fades in, or there would be holes.
            const auto picture{ grove.mHasPicture ? pictured : 0.0f };
            shown.push_back( {
                .mDistance = distance,
                .mGrove = index,
                .mPlants = picture < 1.0f ? glm::min( fade, 1.0f ) : 0.0f,
                .mPicture = glm::min( fade, picture ),
            } );
        }

        RequestPictures( world, wishes );

        eastl::sort( shown.begin(), shown.end(), []( const Shown &a, const Shown &b ) {
            return a.mDistance < b.mDistance;
        } );

        const auto toEntry{ []( const u32 card, const f32 share ) {
            return card | as<u32>( share * as<f32>( kGeometryImpostorFadeSteps - 1 ) ) << kGeometryDrawLodShift;
        } };

        for ( const auto &item: shown ) {
            const auto &grove{ mGroves[item.mGrove] };

            if ( item.mPicture > 0.0f ) {
                view.mEntries.push_back( toEntry( item.mGrove, item.mPicture ) );
            }

            if ( item.mPlants > 0.0f ) {
                for ( u32 card{}; card < grove.mCardCount; ++card ) {
                    view.mEntries.push_back( toEntry( grove.mFirstCard + card, item.mPlants ) );
                }
            }
        }
    }

    auto FarGroveWorld::IsEmpty() const -> bool {
        return mGroves.empty();
    }

    auto FarGroveWorld::GetCards() const -> const eastl::vector<FarCardRecord> & {
        return mCards;
    }

    auto FarGroveWorld::GetPictures() const -> const eastl::vector<asset::ImpostorHandle> & {
        return mPictures;
    }

    auto FarGroveWorld::GetRevision() const -> u64 {
        return mRevision;
    }
}
