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
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/string_view.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <Assets/AssetRegistryService.hh>
#include <Assets/MeshFactory.hh>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Physics/PhysicsSceneBridge.hh>

#include <Scene/Component.hh>
#include <Scene/Systems/DestructibleSystem.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace core;

    // Prefabs that breaking puts into the world per frame; more would be a cloud anyway.
    static constexpr usize kMostEffectsPerFrame{ 8 };

    // Pieces of a dust prefab and the like, at once.
    static constexpr usize kMostEffects{ 64 };

    auto DestructibleSystem::GetPhase() const -> WorldPhase {
        return WorldPhase::eAnimation;
    }

    static auto IsBrokenUp( const DestructibleComponent &component ) -> bool {
        return ( component.mState.mIsBroken || component.mSpread > 0.0f ) && component.GetFracture();
    }

    auto DestructibleSystem::CollectMeshes( const World &world, const entt::entity entity, const bool includesChildren ) -> eastl::vector<entt::entity> {
        const auto &registry{ world.GetRegistry() };
        eastl::vector<entt::entity> meshes{};
        eastl::vector<entt::entity> open{ entity };

        while ( !open.empty() ) {
            const auto next{ open.back() };
            open.pop_back();

            if ( const auto *mesh{ registry.try_get<MeshComponent>( next ) }; mesh && mesh->HasMesh() ) {
                meshes.push_back( next );
            }

            const auto *relation{ includesChildren ? registry.try_get<RelationComponent>( next ) : nullptr };

            if ( !relation ) {
                continue;
            }

            for ( const auto id: relation->GetChildren() ) {
                // What breaks by itself is not a part of this.
                if ( const auto *child{ world.FindByID( id ) }; child && !registry.all_of<DestructibleComponent>( child->Get() ) ) {
                    open.push_back( child->Get() );
                }
            }
        }

        return meshes;
    }

    auto DestructibleSystem::GetModel( const eastl::shared_ptr<const asset::Fracture> &fracture ) -> asset::ModelHandle {
        const auto found{ eastl::find_if( mModels.begin(), mModels.end(), [&fracture]( const PieceModel &entry ) { return entry.mFracture == fracture; } ) };

        if ( found != mModels.end() ) {
            return found->mModel;
        }

        MKT_BEGIN_PROFILER();

        eastl::vector<asset::MeshNodeDescription> nodes{};
        nodes.reserve( fracture->mSections.size() );

        for ( const auto &section: fracture->mSections ) {
            auto &node{ nodes.emplace_back() };
            node.mName = "Piece";
            const auto *indices{ fracture->mIndices.data() + section.mFirstIndex };
            node.mIndices.assign( indices, indices + section.mIndexCount );
            node.mVertices.reserve( section.mVertexCount );

            for ( u32 index{}; index < section.mVertexCount; ++index ) {
                const auto &source{ fracture->mVertices[section.mFirstVertex + index] };
                auto &vertex{ node.mVertices.emplace_back() };
                vertex.mPosition = source.mPosition;
                vertex.mNormals = source.mNormal;
                vertex.mUv0 = source.mUv;
            }
        }

        mModels.push_back( { .mFracture = fracture, .mModel = asset::MeshFactory::Get()->CreateModel( "Pieces", eastl::move( nodes ) ) } );
        return mModels.back().mModel;
    }

    auto DestructibleSystem::Update( WorldFrame &frame ) -> void {
        // Now, so that nothing waits for it when it breaks.
        if ( frame.mState == WorldState::eIdle ) {
            return;
        }

        for ( const auto [entity, component, tag]: frame.mWorld.GetRegistry().view<DestructibleComponent, TagComponent>().each() ) {
            if ( tag.IsActive() && component.GetFracture() ) {
                static_cast<void>( GetModel( component.GetFracture() ) );
            }
        }
    }

    auto DestructibleSystem::LateUpdate( WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        auto &world{ frame.mWorld };
        auto &registry{ world.GetRegistry() };

        // Whole again, gone, or cut anew.
        for ( auto entry{ mPieces.begin() }; entry != mPieces.end(); ) {
            const auto *component{ registry.valid( entry->first ) ? registry.try_get<DestructibleComponent>( entry->first ) : nullptr };

            if ( component && IsBrokenUp( *component ) && component->GetFracture() == entry->second.mFracture &&
                 component->mInsideMaterial == entry->second.mInsideMaterial && component->mIncludesChildren == entry->second.mIncludesChildren ) {
                ++entry;
                continue;
            }

            RemovePieces( world, entry->second );
            entry = mPieces.erase( entry );
            frame.mTransformsChanged = true;
        }

        // Collected first: making parts adds to the storages this view walks.
        eastl::vector<entt::entity> broken{};

        for ( const auto [entity, component]: registry.view<DestructibleComponent>().each() ) {
            if ( IsBrokenUp( component ) ) {
                broken.push_back( entity );
            }
        }

        for ( const auto entity: broken ) {
            if ( !mPieces.contains( entity ) ) {
                BuildPieces( world, entity, registry.get<DestructibleComponent>( entity ) );
            }

            if ( PlacePieces( world, entity, registry.get<DestructibleComponent>( entity ), mPieces.at( entity ) ) ) {
                frame.mTransformsChanged = true;
            }
        }

        PlayEffects( world, frame.mState == WorldState::eIdle ? 0.0f : frame.mTime.mDelta );

        // Models nobody shows any more.
        if ( frame.mState == WorldState::eIdle && !mModels.empty() ) {
            mModels.erase( eastl::remove_if( mModels.begin(), mModels.end(), [&]( const PieceModel &entry ) {
                return eastl::none_of( mPieces.begin(), mPieces.end(), [&entry]( const auto &pieces ) { return pieces.second.mFracture == entry.mFracture; } );
            } ), mModels.end() );
        }
    }

    auto DestructibleSystem::OnClear( World & ) -> void {
        mPieces.clear();
        mModels.clear();
        mPrefabs.clear();
        mEffects.clear();
    }

    auto DestructibleSystem::OnActorDestroying( World &world, Actor &actor ) -> void {
        if ( const auto found{ mPieces.find( actor.Get() ) }; found != mPieces.end() ) {
            RemovePieces( world, found->second );
            mPieces.erase( found );
        }
    }

    auto DestructibleSystem::RemovePieces( World &world, Pieces &pieces ) -> void {
        auto &registry{ world.GetRegistry() };

        for ( const auto &part: pieces.mParts ) {
            world.DestroyRenderPart( part.mEntity );
        }

        for ( const auto entity: pieces.mReplaced ) {
            if ( auto *mesh{ registry.valid( entity ) ? registry.try_get<MeshComponent>( entity ) : nullptr } ) {
                mesh->SetReplaced( false );
            }
        }

        pieces = {};
    }

    static auto LoadInsideMaterial( const filesystem::Path &path ) -> material::MaterialHandle {
        if ( path.IsEmpty() ) {
            return {};
        }

        const auto asset{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( path ).Get() };
        return asset ? asset->GetResource() : material::MaterialHandle{};
    }

    auto DestructibleSystem::BuildPieces( World &world, const entt::entity owner, const DestructibleComponent &component ) -> void {
        MKT_BEGIN_PROFILER();

        auto &registry{ world.GetRegistry() };
        auto &pieces{ mPieces[owner] };
        pieces.mFracture = component.GetFracture();
        pieces.mInsideMaterial = component.mInsideMaterial;
        pieces.mIncludesChildren = component.mIncludesChildren;
        pieces.mReplaced = CollectMeshes( world, owner, component.mIncludesChildren );

        // The slots carry the names of the actors they were cut from.
        const auto inside{ LoadInsideMaterial( component.mInsideMaterial ) };
        const eastl::string_view names{ pieces.mFracture->mSlotNames.data(), pieces.mFracture->mSlotNames.size() };
        eastl::vector<material::MaterialHandle> materials( pieces.mFracture->mMaterialCount );
        auto open{ pieces.mReplaced };
        usize first{};

        for ( auto &material: materials ) {
            const auto end{ eastl::min( names.find( '\n', first ), names.size() ) };
            const auto name{ names.substr( first, end - first ) };
            first = eastl::min( end + 1, names.size() );

            auto source{ eastl::find_if( open.begin(), open.end(), [&]( const entt::entity entity ) {
                return eastl::string_view{ registry.get<TagComponent>( entity ).GetTag() } == name;
            } ) };
            source = source == open.end() ? open.begin() : source;

            if ( source == open.end() ) {
                break;
            }

            const auto *component{ registry.try_get<MaterialComponent>( *source ) };
            material = component ? component->GetMaterial() : material::MaterialHandle{};

            if ( open.size() > 1 ) {
                open.erase( source );
            }
        }

        const auto model{ GetModel( pieces.mFracture ) };
        const auto &list{ pieces.mFracture->mPieces };
        pieces.mFirstParts.reserve( list.size() + 1 );

        for ( u32 piece{}; piece < list.size(); ++piece ) {
            pieces.mFirstParts.push_back( static_cast<u32>( pieces.mParts.size() ) );

            for ( u32 section{ list[piece].mFirstSection }; section < list[piece].mFirstSection + list[piece].mSectionCount; ++section ) {
                const auto slot{ pieces.mFracture->mSections[section].mMaterial };
                const auto &outside{ materials[slot == asset::kInsideMaterial ? 0 : slot] };
                const auto &material{ slot == asset::kInsideMaterial && inside ? inside : outside };
                const auto part{ world.CreateRenderPart( owner, double3{ 0.0 }, float3x3{ 1.0f } ) };

                // The material first: a mesh without one gets its model's.
                if ( material ) {
                    registry.emplace<MaterialComponent>( part, material );
                }

                registry.emplace<MeshComponent>( part, model, static_cast<i32>( section ) );
                pieces.mParts.push_back( { .mEntity = part, .mPiece = piece } );
            }
        }

        pieces.mFirstParts.push_back( static_cast<u32>( pieces.mParts.size() ) );
        pieces.mRevision = component.mState.mRevision - 1;

        for ( const auto entity: pieces.mReplaced ) {
            registry.get<MeshComponent>( entity ).SetReplaced( true );
        }
    }

    auto DestructibleSystem::PlacePieces( World &world, const entt::entity owner, const DestructibleComponent &component, Pieces &pieces ) -> bool {
        auto &registry{ world.GetRegistry() };
        const auto &state{ component.mState };
        const auto &fracture{ *pieces.mFracture };
        const auto place{ registry.get<TransformComponent>( owner ).GetWorldPose() };
        const auto &tag{ registry.get<TagComponent>( owner ) };
        const bool isActive{ tag.IsActive() };
        const bool isPickable{ tag.IsPickable() };

        for ( const auto &part: pieces.mParts ) {
            auto &partTag{ registry.get<TagComponent>( part.mEntity ) };

            if ( partTag.IsPickable() != isPickable ) {
                partTag.SetPickable( isPickable );
            }
        }

        const auto move{ [&]( const u32 piece, const double3 &position, const float3x3 &basis, const bool isShown ) {
            for ( auto index{ pieces.mFirstParts[piece] }; index < pieces.mFirstParts[piece + 1]; ++index ) {
                const auto entity{ pieces.mParts[index].mEntity };
                registry.get<TransformComponent>( entity ).SetLocalPose( position, basis );

                if ( auto &partTag{ registry.get<TagComponent>( entity ) }; partTag.IsActive() != ( isShown && isActive ) ) {
                    partTag.SetActive( isShown && isActive );
                }
            }
        } };

        // The editor pulls the pieces apart from the middle.
        if ( component.mSpread > 0.0f ) {
            if ( pieces.mSpread == component.mSpread ) {
                return false;
            }

            pieces.mSpread = component.mSpread;
            pieces.mShown.clear();
            float3 minimum{ eastl::numeric_limits<f32>::max() };
            float3 maximum{ eastl::numeric_limits<f32>::lowest() };

            for ( const auto &piece: fracture.mPieces ) {
                minimum = glm::min( minimum, piece.mCenter );
                maximum = glm::max( maximum, piece.mCenter );
            }

            for ( u32 piece{}; piece < fracture.mPieces.size(); ++piece ) {
                move( piece, double3{ ( fracture.mPieces[piece].mCenter - ( minimum + maximum ) * 0.5f ) * component.mSpread }, float3x3{ 1.0f }, true );
            }

            return true;
        }

        const bool isNew{ pieces.mRevision != state.mRevision || pieces.mSpread != 0.0f || pieces.mShown.size() != state.mIslands.size() };
        const bool hasMoved{ isNew || !( pieces.mOwner == place ) };
        bool isChanged{ isNew };

        // Pieces that are in no island are gone.
        if ( isNew ) {
            for ( u32 piece{}; piece < fracture.mPieces.size(); ++piece ) {
                move( piece, double3{ 0.0 }, float3x3{ 1.0f }, false );
            }
        }

        // The actor's scale; pieces have it, too, but turn on their own.
        const float3 scale{ glm::length( place.mBasis[0] ), glm::length( place.mBasis[1] ), glm::length( place.mBasis[2] ) };

        for ( usize index{}; index < state.mIslands.size(); ++index ) {
            const auto &island{ state.mIslands[index] };

            if ( !hasMoved && pieces.mShown[index].mPosition == island.mPosition && pieces.mShown[index].mRotation == island.mRotation && pieces.mShown[index].mSize == island.mSize ) {
                continue;
            }

            auto basis{ glm::mat3_cast( island.mRotation ) };

            for ( i32 axis{}; axis < 3; ++axis ) {
                basis[axis] *= scale[axis];
            }

            const auto local{ place.ToLocal( { .mPosition = island.mPosition, .mBasis = basis } ) };

            for ( const auto piece: island.mPieces ) {
                if ( piece >= fracture.mPieces.size() ) {
                    continue;
                }

                // Shrinking keeps a piece where it lies.
                const auto &center{ fracture.mPieces[piece].mCenter };
                move( piece, local.mPosition + double3{ local.mBasis * center * ( 1.0f - island.mSize ) }, local.mBasis * island.mSize, island.mSize > 0.0f );
            }

            isChanged = true;
        }

        pieces.mShown = state.mIslands;
        pieces.mOwner = place;
        pieces.mSpread = 0.0f;
        pieces.mRevision = state.mRevision;
        return isChanged;
    }

    // ---------------------------------------------------------------- Dust, sounds and decals

    auto DestructibleSystem::LoadPrefab( const filesystem::Path &path ) -> const asset::Prefab * {
        const auto [entry, isNew]{ mPrefabs.try_emplace( eastl::string{ path.GetC_Str() } ) };

        if ( isNew ) {
            try {
                auto prefab{ eastl::make_unique<asset::Prefab>() };
                prefab->Deserialize( path );
                entry->second = eastl::move( prefab );
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "The prefab '{}' for breaking can't be read: {}", path.GetC_Str(), error.what() );
            }
        }

        return entry->second && entry->second->HasContents() ? entry->second.get() : nullptr;
    }

    auto DestructibleSystem::PlayEffects( World &world, const f32 delta ) -> void {
        for ( auto &effect: mEffects ) {
            effect.mSeconds -= delta;

            if ( effect.mSeconds <= 0.0f && world.ExistsByID( effect.mActor ) ) {
                world.RemoveActor( effect.mActor );
            }
        }

        mEffects.erase( eastl::remove_if( mEffects.begin(), mEffects.end(), []( const Effect &effect ) { return effect.mSeconds <= 0.0f; } ), mEffects.end() );

        if ( delta <= 0.0f || !world.GetPhysics() ) {
            return;
        }

        // The largest first, should there be too many.
        const auto events{ world.GetPhysics()->GetDestructionEvents() };
        eastl::vector<physics::DestructionEvent> played{ events.begin(), events.end() };
        eastl::sort( played.begin(), played.end(), []( const physics::DestructionEvent &a, const physics::DestructionEvent &b ) { return a.mArea > b.mArea; } );
        played.resize( eastl::min( played.size(), kMostEffectsPerFrame ) );

        for ( const auto &event: played ) {
            const auto *actor{ world.FindByID( event.mActor ) };

            if ( !actor || !actor->HasComponent<DestructibleComponent>() || mEffects.size() >= kMostEffects ) {
                continue;
            }

            const auto &component{ actor->GetComponent<DestructibleComponent>() };
            const auto path{ event.mLoosePieces > 0 ? component.mBreakEffect : component.mHitEffect };
            const auto seconds{ component.mEffectSeconds };
            const auto *prefab{ path.IsEmpty() ? nullptr : LoadPrefab( path ) };

            if ( !prefab ) {
                continue;
            }

            try {
                // Its up is away from what broke.
                if ( const auto *root{ prefab->Instantiate( world ) } ) {
                    const auto scale{ root->GetComponent<TransformComponent>().GetScale() };
                    const auto turn{ glm::rotation( float3{ 0.0f, 1.0f, 0.0f }, glm::normalize( event.mNormal ) ) };
                    world.SetActorWorldPose( root->Get(), event.mPoint, turn, scale );
                    mEffects.push_back( { .mActor = root->GetComponent<TagComponent>().GetGuid(), .mSeconds = seconds } );
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "The prefab '{}' for breaking can't be used: {}", path.GetC_Str(), error.what() );
                mPrefabs[eastl::string{ path.GetC_Str() }].reset();
            }
        }
    }
}// namespace mikoto::scene
