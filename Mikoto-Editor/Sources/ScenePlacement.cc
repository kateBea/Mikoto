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

#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/utility.h>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Assets/AssetAudioClip.hh>
#include <Assets/AssetRegistryService.hh>
#include <Assets/Prefab.hh>
#include <Assets/Utility.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/GameView.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/ScenePlacement.hh>
#include <Application/SceneUndo.hh>
#include <Application/SurfacePick.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    // In meters.
    static constexpr f32 kSurfaceReach{ 10'000.0f };
    static constexpr f32 kGroundReach{ 500.0f }; /**< farther off, the ground is only a line at the horizon */
    static constexpr f32 kAirDistance{ 10.0f };
    static constexpr f64 kSoundHeight{ 1.0 };
    static constexpr f32 kPictureHeight{ 1.0f };
    static constexpr f64 kRowGap{ 0.5 };

    // An origin in the lowest part of a model is where it stands.
    static constexpr f64 kFootShare{ 0.25 };

    static constexpr cstr kScreenModel{ "screen/Screen.gltf" };

    // Exporters often call the model "scene"; its folder then says what it is.
    static constexpr cstr kGenericStem{ "scene" };

    auto FindPlace( scene::World &world, const ViewRay &ray, const eastl::span<const u64> ignore ) -> double3 {
        const auto direction{ glm::normalize( ray.mDirection ) };
        const auto &origin{ world.GetOrigin() };

        if ( const auto hit{ PickSurface( world, ray.mOrigin, direction, kSurfaceReach, ignore ) } ) {
            return origin + double3{ hit->mPosition };
        }

        const auto position{ origin + double3{ ray.mOrigin } };
        const double3 along{ direction };

        // The distance to the plane through the world's origin with that normal.
        const auto getDistance{ [&]( const double3 &normal ) {
            const auto slope{ glm::dot( along, normal ) };
            return glm::abs( slope ) > glm::epsilon<f64>() ? -glm::dot( position, normal ) / slope : -1.0;
        } };

        if ( const auto ground{ getDistance( { 0.0, 1.0, 0.0 } ) }; ground > 0.0 && ground < kGroundReach ) {
            return position + along * ground;
        }

        // Looking along the ground, as for a game in two dimensions: the plane that such a game lies in.
        if ( const auto plane{ getDistance( along ) }; ray.mIsParallel && plane > 0.0 ) {
            return position + along * plane;
        }

        return position + along * f64{ kAirDistance };
    }

    static auto IsPrefab( const filesystem::Path &file ) -> bool {
        return filesystem::InferFileTypeFromPath( file ) == filesystem::FileType::eMikoto_Prefab;
    }

    auto CreateSoundActor( scene::World &world, const filesystem::Path &clip ) -> scene::Actor * {
        const auto sound{ asset::AssetRegistryService::Get()->LoadNow<asset::AudioClip>( clip ).GetResource() };
        auto *actor{ sound ? world.CreateActor( scene::ActorCreateInfo{
            .mName = eastl::string{ clip.GetStem() },
            .mEntityType = scene::ActorType::eSound,
        } ) : nullptr };

        if ( actor ) {
            actor->AddComponent<scene::AudioSourceComponent>().SetClip( sound );
        }

        return actor;
    }

    auto CreateScreenActor( scene::World &world, const filesystem::Path &clip, const filesystem::Path &material ) -> scene::Actor * {
        auto &registry{ world.GetRegistry() };

        // Meshes that existed before, so the screen's own mesh node can be found after.
        ankerl::unordered_dense::set<entt::entity> existing{};

        for ( const auto entity: registry.view<scene::MeshComponent>() ) {
            existing.insert( entity );
        }

        const auto model{ asset::AssetRegistryService::Get()->LoadNow<asset::Model>( filesystem::Path{ GetEditorPaths().mPreviews / kScreenModel } ).Get() };
        auto *actor{ world.CreateActor( scene::ActorCreateInfo{
            .mName = string::Format( "Screen ({})", eastl::string{ clip.GetStem() }.c_str() ),
            .mModel = model,
            .mEntityType = scene::ActorType::eMesh,
        } ) };

        if ( !actor ) {
            return nullptr;
        }

        // The video goes on the mesh node, whether the model made it the root or a child.
        auto target{ actor->Get() };

        if ( !registry.all_of<scene::MeshComponent>( target ) ) {
            for ( const auto entity: registry.view<scene::MeshComponent>() ) {
                if ( !existing.contains( entity ) ) {
                    target = entity;
                    break;
                }
            }
        }

        auto &component{ registry.emplace_or_replace<scene::VideoComponent>( target ) };
        component.SetClip( asset::AssetRef<asset::VideoClip>{ clip } );
        component.SetMaterialAsset( material );
        return actor;
    }

    // The picture on an upright card, as high as kPictureHeight.
    static auto CreatePictureActor( scene::World &world, const filesystem::Path &picture ) -> scene::Actor * {
        const auto sheet{ scene::SpriteSheet::Load( picture ) };
        auto *actor{ sheet && !sheet->GetFrames().empty() ? world.CreateActor( picture.GetStem() ) : nullptr };

        if ( actor ) {
            auto &sprite{ actor->AddComponent<scene::SpriteRendererComponent>() };
            sprite.mSource = picture;
            sprite.mPixelsPerUnit = glm::max( sheet->GetFrames().front().mPixels.y, 1.0f ) / kPictureHeight;

            if ( !sheet->GetAnimations().empty() ) {
                sprite.mDefaultAnimation = sheet->GetAnimations().front().mName;
            }
        }

        return actor;
    }

    // Turns the front of a screen or picture, its +Z, to who looks at it.
    static auto FaceCamera( scene::Actor &actor, const double3 &place, const EditorState &state ) -> void {
        const auto *camera{ state.mActiveCamera };

        if ( !camera || camera->IsOrthographic() ) {
            return;
        }

        const auto toCamera{ state.mActiveScene->GetOrigin() + double3{ camera->GetPosition() } - place };
        const auto angle{ static_cast<f32>( glm::atan( toCamera.x, toCamera.z ) ) };
        actor.GetComponent<scene::TransformComponent>().SetRotation( glm::angleAxis( angle, float3{ 0.0f, 1.0f, 0.0f } ) );
    }

    static auto FacesCamera( const filesystem::Path &file ) -> bool {
        return asset::IsFileVideo( file ) || asset::IsFileImage( file ) || scene::SpriteSheet::IsSheetFile( file );
    }

    static auto GetModelName( const filesystem::Path &file ) -> eastl::string {
        return eastl::string{ file.GetStem() == kGenericStem ? file.GetDirectory().GetFilename() : file.GetStem() };
    }

    // How far an actor with its origin at @p place has to move so that it stands there.
    static auto GetStandingOffset( const scene::World &world, const scene::Actor &actor, const math::Bounds &bounds, const double3 &place ) -> double3 {
        // A sound, a picture, or a light has no box: a little above the ground.
        if ( !bounds.mIsValid ) {
            return { 0.0, actor.HasComponent<scene::AudioSourceComponent>() ? kSoundHeight :
                actor.HasComponent<scene::SpriteRendererComponent>() ? f64{ kPictureHeight } * 0.5 : 0.0, 0.0 };
        }

        const auto minimum{ world.GetOrigin() + double3{ bounds.mMinimum } };
        const auto maximum{ world.GetOrigin() + double3{ bounds.mMaximum } };
        const auto isInside{ place.x >= minimum.x && place.x <= maximum.x && place.z >= minimum.z && place.z <= maximum.z };

        if ( isInside && place.y >= minimum.y && place.y - minimum.y <= ( maximum.y - minimum.y ) * kFootShare ) {
            return {};
        }

        const auto middle{ ( minimum + maximum ) * 0.5 };
        return place - double3{ middle.x, minimum.y, middle.z };
    }

    ScenePlacer::ScenePlacer( EditorState &state )
        : mState{ state } {
    }

    auto ScenePlacer::Place( const eastl::span<const filesystem::Path> files, const double3 &place ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mState.mActiveScene || mState.mRuntimeActive ) {
            return;
        }

        if ( files.size() == 1 && KeepDragged( files.front(), place ) ) {
            return;
        }

        Row row{ .mPlace = place };

        for ( const auto &file: files ) {
            try {
                if ( const auto id{ Add( file, place ) }; id != 0 ) {
                    row.mArrivals.push_back( { .mID = id } );
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Cannot place '{}': {}", file.GetC_Str(), error.what() );
            }
        }

        if ( mWorld != mState.mActiveScene ) {
            mWorld = mState.mActiveScene;
            mRows.clear();
        }

        mRows.push_back( eastl::move( row ) );
    }

    auto ScenePlacer::Add( const filesystem::Path &file, const double3 &place ) -> u64 {
        const auto id{ Create( file, place ) };

        if ( id == 0 ) {
            MKT_CORE_LOGGER_ERROR( "'{}' cannot be added to the scene", file.GetC_Str() );
            return 0;
        }

        Keep( file, id );
        return id;
    }

    auto ScenePlacer::Create( const filesystem::Path &file, const double3 &place ) -> u64 {
        auto &world{ *mState.mActiveScene };

        if ( asset::IsFileModel( file ) ) {
            // Scene ownership begins immediately. The streaming request belongs
            // to the root entity, so deleting it cancels its demand naturally.
            const auto id{ NewActorGuid( world ) };
            world.PushActor( scene::ActorCreateInfo{
                .mName = GetModelName( file ),
                .mModelAsset = asset::AssetRef<asset::Model>{ file },
                .mGuid = id,
            } );
            return id;
        }

        scene::Actor *actor{};

        if ( IsPrefab( file ) ) {
            asset::Prefab prefab{};
            prefab.Deserialize( file );
            actor = prefab.Instantiate( world );
        }
        else if ( asset::IsFileVideo( file ) ) {
            actor = CreateScreenActor( world, file, {} );
        }
        else if ( asset::IsFileAudio( file ) ) {
            actor = CreateSoundActor( world, file );
        }
        else if ( asset::IsFileImage( file ) || scene::SpriteSheet::IsSheetFile( file ) ) {
            actor = CreatePictureActor( world, file );
        }

        if ( !actor ) {
            return 0;
        }

        if ( FacesCamera( file ) ) {
            FaceCamera( *actor, place, mState );
        }

        return actor->GetComponent<scene::TagComponent>().GetGuid();
    }

    auto ScenePlacer::Keep( const filesystem::Path &file, const u64 id ) -> void {
        if ( asset::IsFileModel( file ) ) {
            mState.mPlacedModels.push_back( id );
            RecordCreatedActors( mState, MKT_LOC( "undo_create" ) + " " + GetModelName( file ), eastl::span<const u64>{ &id, 1 } );
            return;
        }

        if ( auto *actor{ mState.mActiveScene->FindByID( id ) } ) {
            RecordCreatedActor( mState, *actor );
            mState.SelectEntity( actor );
            mState.mHasUnsavedChanges = true;
        }
    }

    auto ScenePlacer::Preview( const filesystem::Path &file, const double3 &place ) -> bool {
        MKT_BEGIN_PROFILER();

        if ( !mState.mActiveScene || mState.mRuntimeActive || asset::IsFileAudio( file ) ) {
            return false;
        }

        if ( !mDragged || mDragged->mWorld != mState.mActiveScene || !( mDragged->mFile == file ) ) {
            RemoveDragged();
            mDragged = Dragged{ .mFile = file, .mWorld = mState.mActiveScene };

            // What fails here is reported once it is dropped.
            try {
                mDragged->mID = Create( file, place );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_WARN( "Cannot show '{}': {}", file.GetC_Str(), error.what() );
            }

            mState.mDraggedActor = mDragged->mID;
        }

        mDragged->mPlace = place;
        mDragged->mIsWanted = true;
        return mDragged->mOffset.has_value();
    }

    auto ScenePlacer::KeepDragged( const filesystem::Path &file, const double3 &place ) -> bool {
        if ( !mDragged || mDragged->mID == 0 || mDragged->mWorld != mState.mActiveScene || !( mDragged->mFile == file ) ) {
            return false;
        }

        const auto dragged{ *mDragged };
        mDragged.reset();
        mState.mDraggedActor = 0;
        Keep( file, dragged.mID );

        if ( auto *actor{ dragged.mOffset ? mState.mActiveScene->FindByID( dragged.mID ) : nullptr } ) {
            actor->GetComponent<scene::TransformComponent>().SetTranslation( place + *dragged.mOffset );
            return true;
        }

        // Still loading: it goes on like everything else that was dropped.
        if ( mWorld != mState.mActiveScene ) {
            mWorld = mState.mActiveScene;
            mRows.clear();
        }

        auto &row{ mRows.push_back() };
        row.mPlace = place;
        row.mArrivals.push_back( { .mID = dragged.mID } );
        return true;
    }

    auto ScenePlacer::RemoveDragged() -> void {
        if ( mDragged && mDragged->mID != 0 && mDragged->mWorld == mState.mActiveScene ) {
            ( void )mDragged->mWorld->CancelQueuedActor( mDragged->mID );

            if ( mDragged->mWorld->FindByID( mDragged->mID ) ) {
                mDragged->mWorld->RemoveActor( mDragged->mID );
            }
        }

        mDragged.reset();
        mState.mDraggedActor = 0;
    }

    auto ScenePlacer::UpdateDragged() -> void {
        if ( !mDragged ) {
            return;
        }

        // It was dragged out of the view, or let go of somewhere else.
        if ( mDragged->mWorld != mState.mActiveScene || !eastl::exchange( mDragged->mIsWanted, false ) ) {
            RemoveDragged();
            return;
        }

        auto &world{ *mDragged->mWorld };
        auto *actor{ mDragged->mID != 0 ? world.FindByID( mDragged->mID ) : nullptr };

        if ( !actor ) {
            return;
        }

        auto &transform{ actor->GetComponent<scene::TransformComponent>() };
        const auto progress{ world.GetModelCreationProgress( mDragged->mID ) };

        // Its box is that of the scene's last update, when it stood where it was put the last time.
        if ( mDragged->mIsAtPlace && !mDragged->mOffset && ( !progress || !progress->mError.empty() ) ) {
            mDragged->mOffset = GetStandingOffset( world, *actor, scene::GetActorBounds( world, mDragged->mID ), transform.GetTranslation() );
        }

        if ( FacesCamera( mDragged->mFile ) ) {
            FaceCamera( *actor, mDragged->mPlace, mState );
        }

        transform.SetTranslation( mDragged->mPlace + mDragged->mOffset.value_or( double3{} ) );
        mDragged->mIsAtPlace = true;
    }

    auto ScenePlacer::Settle( Row &row ) -> bool {
        const auto &world{ *mState.mActiveScene };
        auto &arrival{ row.mArrivals.front() };
        auto *actor{ mState.mActiveScene->FindByID( arrival.mID ) };

        if ( !actor ) {
            // Queued until the scene's next update; gone once nothing is.
            return !world.HasPendingActorCommands();
        }

        // One that can't be loaded doesn't hold up the others.
        const auto progress{ world.GetModelCreationProgress( arrival.mID ) };

        if ( !arrival.mIsAtPlace || ( progress && progress->mError.empty() ) ) {
            return false;
        }

        auto &transform{ actor->GetComponent<scene::TransformComponent>() };

        // Somebody has moved it meanwhile.
        if ( transform.GetTranslation() != row.mPlace ) {
            return true;
        }

        const auto bounds{ scene::GetActorBounds( world, arrival.mID ) };
        auto place{ row.mPlace + GetStandingOffset( world, *actor, bounds, row.mPlace ) };

        if ( bounds.mIsValid ) {
            const auto left{ world.GetOrigin().x + f64{ bounds.mMinimum.x } };
            const auto right{ world.GetOrigin().x + f64{ bounds.mMaximum.x } };

            if ( row.mHasFirst ) {
                place.x += row.mEdge - ( left + ( place.x - row.mPlace.x ) );
            }

            row.mEdge = right + ( place.x - row.mPlace.x ) + kRowGap;
        }
        else {
            // Without a box, a meter for each.
            place.x = row.mHasFirst ? row.mEdge : place.x;
            row.mEdge = place.x + f64{ kPictureHeight } + kRowGap;
        }

        row.mHasFirst = true;
        transform.SetTranslation( place );
        return true;
    }

    auto ScenePlacer::Update() -> void {
        UpdateDragged();

        if ( mRows.empty() ) {
            return;
        }

        if ( mState.mRuntimeActive || mWorld != mState.mActiveScene ) {
            mRows.clear();
            return;
        }

        for ( auto &row: mRows ) {
            while ( !row.mArrivals.empty() && Settle( row ) ) {
                row.mArrivals.erase( row.mArrivals.begin() );
            }

            // The others wait where they were dropped. Their sizes are known there with the scene's next update.
            for ( auto &arrival: row.mArrivals ) {
                if ( auto *actor{ arrival.mIsAtPlace ? nullptr : mState.mActiveScene->FindByID( arrival.mID ) } ) {
                    actor->GetComponent<scene::TransformComponent>().SetTranslation( row.mPlace );
                    arrival.mIsAtPlace = true;
                }
            }
        }

        eastl::erase_if( mRows, []( const Row &row ) { return row.mArrivals.empty(); } );
    }
}// namespace mikoto::editor
