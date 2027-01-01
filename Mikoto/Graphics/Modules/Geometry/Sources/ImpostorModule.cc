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
#include <mutex>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Assets/AssetRegistryService.hh>
#include <Assets/Impostor.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/GeometryTypes.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/ThumbnailRenderer.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Atmosphere/CloudsModule.hh>
#include <Graphics/Modules/Atmosphere/WeatherModule.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/ImpostorModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/Lighting/IndirectLightingModule.hh>
#include <Graphics/Modules/Lighting/ShadowMappingModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>
#include <Graphics/Modules/Surfaces/SurfaceModule.hh>

#include <Logging/Logger.hh>

#include <Scene/Camera.hh>
#include <Scene/GameView.hh>
#include <Scene/World.hh>
#include <Scene/WorldPartition.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;

    // =================================================
    // Taking the pictures
    // =================================================

    struct ImpostorBaker::Cooking {
        std::mutex mMutex{};
        asset::ImpostorPictures mPictures{};
        eastl::string mError{};
        bool mIsDone{};
    };

    ImpostorBaker::ImpostorBaker( rhi::IGpuDevice &device )
        : mDevice{ device } {
    }

    ImpostorBaker::~ImpostorBaker() = default;

    auto ImpostorBaker::Bake( asset::ModelHandle model, const asset::ImpostorDescription &description ) -> void {
        if ( model && !model->GetPath().IsEmpty() && !model->IsSkinned() ) {
            const auto path{ model->GetPath() };
            Bake( ImpostorSubject{ .mModel = eastl::move( model ), .mPath = path }, description );
        }
    }

    auto ImpostorBaker::Bake( ImpostorSubject subject, const asset::ImpostorDescription &description ) -> void {
        if ( IsBaking( subject.mPath ) ) {
            return;
        }

        if ( !mDevice.IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::BindlessDescriptorTables ) ) {
            mError = "Impostors need Vulkan or D3D12.";
            return;
        }

        auto job{ eastl::make_unique<Job>() };
        job->mSubject = eastl::move( subject );
        job->mDescription = description;
        RequestTextures( *job );
        mJobs.push_back( eastl::move( job ) );
        mError.clear();
    }

    // The materials' textures stream in on their own time; a picture taken before that would be gray.
    auto ImpostorBaker::RequestTextures( Job &job ) const -> void {
        const auto request{ [&]( const material::MapType type, const filesystem::Path &path ) {
            if ( !path.IsEmpty() ) {
                job.mTextures.push_back( asset::AssetRegistryService::Get()->Load<asset::Texture>( material::GetTextureLoad( type, path ) ) );
            }
        } };
        const auto &[model, materials, path]{ job.mSubject };

        for ( usize index{}; index < model->GetMeshNodeCount(); ++index ) {
            if ( index < materials.size() && materials[index] ) {
                for ( u32 type{}; type < as<u32>( material::MapType::eCount ); ++type ) {
                    request( as<material::MapType>( type ), materials[index]->GetTexturePath( as<material::MapType>( type ) ) );
                }

                continue;
            }

            for ( const auto &[texture, binding]: model->GetMeshNode( index ).GetProperties().mTextureBindings ) {
                if ( !binding.mTexture ) {
                    request( binding.mMapType, texture );
                }
            }
        }
    }

    auto ImpostorBaker::Draw( Job &job ) const -> void {
        static constexpr u32 kAnySize{ 16 };// the passes for thumbnails want one

        job.mPasses = eastl::make_unique<ThumbnailPasses>( job.mSubject.mModel, kAnySize, kAnySize );
        job.mPasses->SetMaterials( job.mSubject.mMaterials );
        job.mGraph = RenderSystem::Get()->CreateFrameGraph();
        job.mPasses->RegisterUpload( *job.mGraph );
        job.mPasses->RegisterImpostor( *job.mGraph, job.mDescription );
        job.mGraph->Compile();
        job.mPasses->Prepare( {}, {}, true );
        job.mGraph->RegisterReadback( [&job]( Blackboard &, const FGResources &resources ) {
            auto cooking{ eastl::make_shared<Cooking>() };
            cooking->mPictures = job.mPasses->ReadImpostor( resources );
            job.mCooking = eastl::move( cooking );
            job.mIsRead = true;
        } );
        job.mGraph->Execute( RenderSystem::Get()->GetFrameIndex() );
        job.mIsDrawn = true;
    }

    auto ImpostorBaker::Advance( Job &job, eastl::vector<filesystem::Path> &finished ) -> bool {
        const auto isLoading{ []( const auto &request ) {
            return !asset::AssetRegistryService::Get()->IsTextureSettled( request, asset::Texture::kWholeSize );
        } };

        if ( !job.mIsDrawn ) {
            if ( !eastl::any_of( job.mTextures.begin(), job.mTextures.end(), isLoading ) ) {
                Draw( job );
            }

            return false;
        }

        if ( !job.mIsRead ) {
            job.mGraph->ExecuteReadbacks();

            if ( job.mIsRead ) {
                threading::TaskService::Get()->ExecuteWorkerTask( [cooking = job.mCooking, path = job.mSubject.mPath] {
                    eastl::string error{};

                    try {
                        const auto impostor{ asset::Impostor::Cook( cooking->mPictures ) };

                        if ( !impostor->Save( path ) ) {
                            error = "Cannot write the file of its pictures.";
                        }
                    } catch ( const std::exception &exception ) {
                        error = exception.what();
                    }

                    const std::lock_guard lock{ cooking->mMutex };
                    cooking->mError = eastl::move( error );
                    cooking->mIsDone = true;
                } );
            }

            return false;
        }

        const std::lock_guard lock{ job.mCooking->mMutex };

        if ( !job.mCooking->mIsDone ) {
            return false;
        }

        if ( job.mCooking->mError.empty() ) {
            finished.push_back( job.mSubject.mPath );
        }
        else {
            mError = job.mCooking->mError;
            MKT_CORE_LOGGER_ERROR( "Impostor of {}: {}", job.mSubject.mPath.GetC_Str(), mError.c_str() );
        }

        return true;
    }

    auto ImpostorBaker::Update() -> eastl::vector<filesystem::Path> {
        MKT_BEGIN_PROFILER();
        eastl::vector<filesystem::Path> finished{};

        if ( mJobs.empty() ) {
            return finished;
        }

        bool isOver{};

        try {
            isOver = Advance( *mJobs.front(), finished );
        } catch ( const std::exception &exception ) {
            mError = exception.what();
            MKT_CORE_LOGGER_ERROR( "Impostor of {}: {}", mJobs.front()->mSubject.mPath.GetC_Str(), mError.c_str() );
            isOver = true;
        }

        if ( isOver ) {
            mJobs.erase( mJobs.begin() );
        }

        return finished;
    }

    auto ImpostorBaker::Cancel( const filesystem::Path &directory ) -> void {
        const eastl::string_view folder{ directory.GetC_Str() };

        // The first may be on the GPU Device; it finishes.
        for ( usize index{ mJobs.size() }; index-- > 1; ) {
            if ( eastl::string_view{ mJobs[index]->mSubject.mPath.GetC_Str() }.starts_with( folder ) ) {
                mJobs.erase( mJobs.begin() + index );
            }
        }
    }

    auto ImpostorBaker::IsIdle() const -> bool {
        return mJobs.empty();
    }

    auto ImpostorBaker::IsBaking( const filesystem::Path &path ) const -> bool {
        return eastl::any_of( mJobs.begin(), mJobs.end(), [&]( const auto &job ) {
            return job->mSubject.mPath == path;
        } );
    }

    auto ImpostorBaker::GetError() const -> const eastl::string & {
        return mError;
    }

    // The owner has waited for the device: a graph that is still in flight must not go.
    auto ImpostorBaker::Shutdown() -> void {
        mJobs.clear();
    }

    // =================================================
    // Cards
    // =================================================

    // =================================================
    // Groves far away
    // =================================================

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

    // =================================================
    // Cards
    // =================================================

    // Mirrors ImpostorRecord in base/ImpostorCard_Helpers.slang.
    struct ImpostorRecord {
        u32 mColor{};
        u32 mSurface{};
        u32 mGrid{};
        u32 mUpperHalfOnly{};
        u64 mRows{};
        u32 mViewResolution{};
        f32 mRoughness{};
    };

    ImpostorModule::ImpostorModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto ImpostorModule::Prepare( const ViewFrame &frame ) -> void {
        mScene = frame.mWorld;
        mFarGroves = nullptr;
        mFarView.mEntries.clear();

        // Path tracing draws what is far away from its meshes, too.
        if ( !mScene || !frame.mCamera || frame.mKey.mPathTracing || !mScene->GetPartition().IsBuilt() ) {
            return;
        }

        mFarGroves = MKT_ADDRESSOF( mScene->GetRenderState()->GetExtension<FarGroveWorld>() );
        mFarGroves->Update( *mScene );
        mFarGroves->Choose( *mScene, *frame.mCamera, as<f32>( rhi::InferDimensions( mResolution ).second ), mFarView );
    }

    auto ImpostorModule::SetGeometryManager( const GeometryModule &geometry ) -> void {
        mGeometry = MKT_ADDRESSOF( geometry );
    }

    auto ImpostorModule::HasSceneCards() const -> bool {
        return mScene && mGeometry && !mGeometry->GetImpostors().empty();
    }

    auto ImpostorModule::HasCards() const -> bool {
        return HasSceneCards() || !mFarView.mEntries.empty();
    }

    auto ImpostorModule::RegisterResources( FrameGraph &graph ) -> void {
        mUploadedRows.clear();
        mUploadedFarCards = 0;

        const auto createBuffer{ [&]( const cstr name, const usize bytes, const rhi::BufferUsageFlags usage = {} ) {
            return graph.Create( FGBufferDescription{}
                .SetName( name )
                .SetSizeBytes( bytes )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | usage )
                .SetHeapType( rhi::HeapType::eDeviceLocal ) );
        } };

        mRecords = createBuffer( "Impostor_Records", sizeof( ImpostorRecord ) );
        mRows = createBuffer( "Impostor_Rows", sizeof( u64 ) );
        mFarCards = createBuffer( "Impostor_FarCards", sizeof( FarCardRecord ) );
        mFarOrigins = createBuffer( "Impostor_FarOrigins", sizeof( float4 ) );
        mFarEntries = createBuffer( "Impostor_FarEntries", kGeometryImpostorHeaderBytes, rhi::BufferUsageFlagsBits::IndirectDraw );

        // The pixel shader names its mip; filtering between two of them needs a sampler that has them.
        static constexpr f32 kMips{ 16.0f };
        mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Impostor_Sampler" )
            .SetMipLevels( kMips )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        graph.AddTask( FGTask::Transfer( "Impostor_Upload", kPassGroup )
            .CopyDestination( mRecords )
            .CopyDestination( mRows )
            .CopyDestination( mFarCards )
            .CopyDestination( mFarOrigins )
            .CopyDestination( mFarEntries )
            .RunsWhen( [this] { return HasCards(); } )
            .Executes( [this]( TransferContext &context ) {
                Upload( context );
                UploadFarCards( context );
            } ) );
    }

    auto ImpostorModule::DeclareCardReads( FrameGraph &graph, FGTask &task ) const -> void {
        const auto &scene{ graph.GetData<GeometrySceneInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };
        const auto cards{ graph.GetData<GeometryViewInfo>().mImpostors };

        UseGeometryScene( task, scene, FGPipelineStage::eVertexShader );
        UseGeometryScene( task, scene, FGPipelineStage::ePixelShader );

        for ( const auto buffer: { mRecords, mRows, camera, cards, mFarCards, mFarOrigins, mFarEntries } ) {
            task.Reads( FGPipelineStage::eVertexShader, buffer );
        }

        task.IndirectArguments( cards )
            .IndirectArguments( mFarEntries )
            .Reads( mRecords )
            .Reads( mFarCards )
            .Reads( mFarOrigins )
            .Reads( camera );
    }

    auto ImpostorModule::DrawCards( RasterContext &context, const Blackboard &blackboard, ImpostorDrawParameters parameters ) const -> void {
        if ( HasSceneCards() ) {
            const auto cards{ blackboard.Get<GeometryViewInfo>().mImpostors };
            parameters.mEntries = context.GetAddress( cards );
            context.SetParameters( parameters );
            context.DrawIndirect( DrawIndirectState{}.SetBuffer( cards ).SetDrawCount( 1 ) );
        }

        if ( !mFarView.mEntries.empty() ) {
            parameters.mEntries = context.GetAddress( mFarEntries );
            parameters.mFarCards = context.GetAddress( mFarCards );
            parameters.mFarOrigins = context.GetAddress( mFarOrigins );
            parameters.mFarFirstPicture = as<u32>( mGeometry->GetImpostors().size() );
            context.SetParameters( parameters );
            context.DrawIndirect( DrawIndirectState{}.SetBuffer( mFarEntries ).SetDrawCount( 1 ) );
        }
    }

    auto ImpostorModule::RegisterSurface( FrameGraph &graph ) -> void {
        RegisterResources( graph );

        auto description{ FGPipelineDescription{}
            .SetName( "Impostor_Surface" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .PushShader( "ImpostorCard_Vert.slang", FGStageType::eVertex )
            .PushShader( "ImpostorSurface_Frag.slang", FGStageType::ePixel ) };
        AddSurfaceFormats( description );

        // No lines of a toon model behind the card, and no mesh in the visibility buffer.
        description.AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .AddColorFormat( rhi::Format::eRG32_UINT );
        const auto pipeline{ graph.Create( description ) };

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto &surface{ graph.GetData<SurfaceModuleInfo>() };

        auto task{ FGTask::Raster( "Impostor_Surface", kPassGroup ) };
        DeclareCardReads( graph, task );
        ReadWeather( task, graph );
        DrawIntoSurface( task, graph );

        graph.AddTask( task
            .ColorAttachment( prepass.mGBufferContourTarget )
            .ColorAttachment( prepass.mVisibilityTarget )
            .DepthAttachment( prepass.mPrepassDepthTarget )
            .Writes( FGPipelineStage::ePixelShader, surface.mLayers )
            .Writes( FGPipelineStage::ePixelShader, surface.mLayerCount )
            .RunsWhen( [this] { return HasCards(); } )
            .Executes( [this, pipeline]( RasterContext &context, Blackboard &blackboard ) {
                const auto &prepass{ blackboard.Get<PrepassModuleInfo>() };
                const auto &surface{ blackboard.Get<SurfaceModuleInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                auto targets{ RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddDepthTarget( prepass.mPrepassDepthTarget, rhi::LoadOp::eLoad ) };
                AddSurfaceTargets( targets, blackboard );
                targets.AddRenderTarget( prepass.mGBufferContourTarget, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddRenderTarget( prepass.mVisibilityTarget, rhi::Color{}, rhi::LoadOp::eLoad );

                context.BeginRender( targets );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport{ as<f32>( width ), as<f32>( height ) } ) );
                context.Bind( pipeline );
                DrawCards( context, blackboard, ImpostorDrawParameters{
                    .mScene = context.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mRecords = context.GetAddress( mRecords ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSampler = context.GetSampler( mSampler ),
                    .mLayerCapacity = surface.mLayerCapacity,
                    .mLayers = context.GetAddress( surface.mLayers ),
                    .mLayerCount = context.GetAddress( surface.mLayerCount ),
                } );
                context.EndRender();
            } ) );
    }

    auto ImpostorModule::RegisterPasses( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER();

        RegisterResources( graph );

        const auto pipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "Impostor_Cards" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "ImpostorCard_Vert.slang", FGStageType::eVertex )
            .PushShader( "ImpostorCard_Frag.slang", FGStageType::ePixel ) ) };

        const auto &shading{ graph.GetData<GeomShadingModuleInfo>() };
        const auto &shadows{ graph.GetData<ShadowMapInfo>() };

        auto task{ FGTask::Raster( "Impostor_Cards", kPassGroup ) };
        DeclareCardReads( graph, task );
        ReadWeather( task, graph );

        task.Reads( shading.mIrradianceCubeRT );
        ReadShadowMaps( task, shadows );
        ReadLights( task, graph );
        ReadAmbientLight( task, graph );


        ReadAirShadow( task, graph );

        if ( const auto *atmosphere{ graph.TryGetData<AtmosphereModuleInfo>() } ) {
            task.Reads( atmosphere->mParameters )
                .Reads( atmosphere->mTransmittance );
        }

        graph.AddTask( task
            .DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .ColorAttachment( shading.mColorImage )
            .RunsWhen( [this] { return HasCards(); } )
            .Executes( [this, pipeline]( RasterContext &context, Blackboard &blackboard ) {
                const auto &shading{ blackboard.Get<GeomShadingModuleInfo>() };
                const auto &shadows{ blackboard.Get<ShadowMapInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };

                ImpostorDrawParameters parameters{
                    .mScene = context.GetAddress( blackboard.Get<GeometrySceneInfo>().mSceneBuffer ),
                    .mRecords = context.GetAddress( mRecords ),
                    .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mSampler = context.GetSampler( mSampler ),
                    .mShadowCount = shadows.mRecordCount,
                    .mShadows = context.GetAddress( shadows.mRecordsBuffer ),
                };

                // As the terrain takes it ( TerrainModule::UploadSurfaces ).
                if ( mScene->HasSky() ) {
                    parameters.mIrradiance = context.GetSRV( shading.mIrradianceCubeRT );
                    parameters.mIrradianceSampler = context.GetSampler( shading.mSkyboxCubeSampler );
                    parameters.mAmbient = mScene->GetEnvironmentIntensity();
                }

                context.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ as<i32>( width ), as<i32>( height ) } )
                    .AddRenderTarget( shading.mColorImage, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( blackboard.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
                context.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport{ as<f32>( width ), as<f32>( height ) } ) );
                context.Bind( pipeline );
                DrawCards( context, blackboard, parameters );
                context.EndRender();
            } ) );
    }

    // Records every frame, since descriptors may move; rows only when other pictures came.
    auto ImpostorModule::Upload( TransferContext &context ) -> void {
        const auto scene{ mGeometry->GetImpostors() };
        eastl::vector<asset::ImpostorHandle> impostors{ scene.begin(), scene.end() };

        if ( mFarGroves ) {
            const auto &distant{ mFarGroves->GetPictures() };
            impostors.insert( impostors.end(), distant.begin(), distant.end() );
        }

        eastl::vector<const void *> pictures{};
        usize rowBytes{};

        for ( const auto &impostor: impostors ) {
            pictures.push_back( impostor.GetPtr() );
            rowBytes += impostor ? impostor->GetRows().size() * sizeof( u64 ) : 0;
        }

        context.EnsureBufferCapacity( mRecords, impostors.size() * sizeof( ImpostorRecord ) );

        if ( context.EnsureBufferCapacity( mRows, rowBytes ) || pictures != mUploadedRows ) {
            usize offset{};

            for ( const auto &impostor: impostors ) {
                if ( !impostor ) {
                    continue;
                }

                const auto &rows{ impostor->GetRows() };
                context.Upload( mRows, offset, rows.data(), rows.size() * sizeof( u64 ) );
                offset += rows.size() * sizeof( u64 );
            }

            mUploadedRows = eastl::move( pictures );
        }

        eastl::vector<ImpostorRecord> records{};
        u64 rows{ context.GetAddress( mRows ) };

        for ( const auto &impostor: impostors ) {
            // The picture of a grove that has gone; nobody names it.
            if ( !impostor ) {
                records.push_back( {} );
                continue;
            }

            const auto &description{ impostor->GetDescription() };
            records.push_back( ImpostorRecord{
                .mColor = context.GetExternalSRV( impostor->GetColor() ),
                .mSurface = context.GetExternalSRV( impostor->GetSurface() ),
                .mGrid = description.mGrid,
                .mUpperHalfOnly = description.mUpperHalfOnly ? 1u : 0u,
                .mRows = rows,
                .mViewResolution = description.mViewResolution,
                .mRoughness = impostor->GetRoughness(),
            } );
            rows += impostor->GetRows().size() * sizeof( u64 );
        }

        context.Upload( mRecords, 0, records.data(), records.size() * sizeof( ImpostorRecord ) );
    }

    auto ImpostorModule::UploadFarCards( TransferContext &context ) -> void {
        if ( mFarView.mEntries.empty() ) {
            return;
        }

        const auto &cards{ mFarGroves->GetCards() };
        const auto cardBytes{ cards.size() * sizeof( FarCardRecord ) };

        if ( context.EnsureBufferCapacity( mFarCards, cardBytes ) || mUploadedFarCards != mFarGroves->GetRevision() ) {
            context.Upload( mFarCards, 0, cards.data(), cardBytes );
            mUploadedFarCards = mFarGroves->GetRevision();
        }

        const auto &[entries, origins]{ mFarView };
        context.EnsureBufferCapacity( mFarOrigins, origins.size() * sizeof( float4 ) );
        context.Upload( mFarOrigins, 0, origins.data(), origins.size() * sizeof( float4 ) );

        const eastl::array<u32, 4> header{ kImpostorCardVertices, as<u32>( entries.size() ), 0, 0 };
        static_assert( sizeof( header ) == kGeometryImpostorHeaderBytes );
        context.EnsureBufferCapacity( mFarEntries, sizeof( header ) + entries.size() * sizeof( u32 ) );
        context.Upload( mFarEntries, 0, header.data(), sizeof( header ) );
        context.Upload( mFarEntries, sizeof( header ), entries.data(), entries.size() * sizeof( u32 ) );
    }

}// namespace mikoto::graphics
