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
#include <stdexcept>
#include <string>

#include <ankerl/unordered_dense.h>
#include <yaml-cpp/yaml.h>

#include <EASTL/algorithm.h>

#include <Application/EditorState.hh>
#include <Application/SceneUndo.hh>

#include <Core/Profiler.hh>
#include <Logging/Logger.hh>
#include <Math/Random.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    // A loaded YAML node tree takes several times the bytes of its text.
    static constexpr core::usize kYamlNodeBytesPerTextByte{ 4 };

    static auto RequireScene( EditorState &state ) -> scene::World & {
        if ( !state.mActiveScene ) {
            throw std::runtime_error{ "No scene is open." };
        }

        return *state.mActiveScene;
    }

    static auto GetParentID( const scene::Actor &actor ) -> core::u64 {
        return actor.GetComponent<scene::RelationComponent>().GetParent().value_or( 0 );
    }

    /** The actors of @p ids that exist and have no ancestor among @p ids, in order. */
    static auto GetTopmostActors( const scene::World &world, eastl::span<const core::u64> ids ) -> eastl::vector<core::u64> {
        ankerl::unordered_dense::set<core::u64> requested{};

        for ( const auto id: ids ) {
            if ( world.FindByID( id ) ) {
                requested.insert( id );
            }
        }

        eastl::vector<core::u64> topmost{};

        for ( const auto id: ids ) {
            const auto *actor{ world.FindByID( id ) };

            if ( !actor || eastl::find( topmost.begin(), topmost.end(), id ) != topmost.end() ) {
                continue;
            }

            bool covered{};

            // The step limit guards against a malformed ancestor chain.
            core::usize remaining{ world.GetActors().size() };

            for ( auto parentID{ GetParentID( *actor ) }; parentID != 0 && remaining-- > 0; ) {
                if ( requested.contains( parentID ) ) {
                    covered = true;
                    break;
                }

                const auto *parent{ world.FindByID( parentID ) };
                parentID = parent ? GetParentID( *parent ) : 0;
            }

            if ( !covered ) {
                topmost.push_back( id );
            }
        }

        return topmost;
    }

    /** Every actor ID in a captured document, nested children included. */
    static auto CollectDocumentIDs( const YAML::Node &objects, ankerl::unordered_dense::set<core::u64> &ids ) -> void {
        for ( const auto &object: objects ) {
            ids.insert( object["ID"].as<core::u64>( 0 ) );

            if ( const auto children{ object["Children"] }; children && children.IsSequence() ) {
                CollectDocumentIDs( children, ids );
            }
        }
    }

    /**
     * A document must hold every member its groups list, or it does not load. A captured
     * group keeps the members captured with it; the others leave its list and become
     * placements, which restore re-applies by GUID once the group exists again.
     */
    static auto DetachOutsideMembers( YAML::Node objects, const ankerl::unordered_dense::set<core::u64> &ids,
        eastl::vector<eastl::pair<core::u64, core::u64>> &groups ) -> void {
        for ( auto object: objects ) {
            // Read through a const view: a missing key must not be created. A missing key is an
            // invalid node, and indexing an invalid node throws, so each level is checked.
            const YAML::Node &view{ object };
            const auto group{ view["GroupComponent"] };
            const auto members{ group && group.IsMap() ? group["Members"] : YAML::Node{} };

            if ( members && members.IsSequence() ) {
                const auto groupID{ view["ID"].as<core::u64>( 0 ) };
                YAML::Node kept{ YAML::NodeType::Sequence };

                for ( const auto &member: members ) {
                    const auto id{ member.as<core::u64>() };

                    if ( ids.contains( id ) ) {
                        kept.push_back( id );
                    }
                    else {
                        groups.emplace_back( id, groupID );
                    }
                }

                object["GroupComponent"]["Members"] = kept;
            }

            if ( const auto children{ view["Children"] }; children && children.IsSequence() ) {
                DetachOutsideMembers( object["Children"], ids, groups );
            }
        }
    }

    auto ActorSnapshot::GetMemorySize() const -> core::usize {
        return mText.size() * ( kYamlNodeBytesPerTextByte + 1 ) +
               mRoots.size() * sizeof( Placement ) + mGroups.size() * sizeof( eastl::pair<core::u64, core::u64> );
    }

    auto CaptureActors( const scene::World &world, eastl::span<const core::u64> ids ) -> ActorSnapshot {
        MKT_BEGIN_PROFILER();

        const auto roots{ GetTopmostActors( world, ids ) };

        if ( roots.empty() ) {
            return {};
        }

        ActorSnapshot snapshot{};

        for ( const auto id: roots ) {
            snapshot.mRoots.push_back( { .mID = id, .mParentID = GetParentID( *world.FindByID( id ) ) } );
        }

        // Group membership lives on the group, outside the captured actors' records.
        eastl::vector<core::u64> pending{ roots };

        while ( !pending.empty() ) {
            const auto id{ pending.back() };
            pending.pop_back();

            if ( const auto group{ world.GetActorGroup( id ) }; group != 0 ) {
                snapshot.mGroups.emplace_back( id, group );
            }

            if ( const auto *actor{ world.FindByID( id ) } ) {
                for ( const auto child: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
                    pending.push_back( child );
                }
            }
        }

        snapshot.mArchive = world.CaptureCell( roots );

        ankerl::unordered_dense::set<core::u64> captured{};
        CollectDocumentIDs( snapshot.mArchive.mDocument["Objects"], captured );
        DetachOutsideMembers( snapshot.mArchive.mDocument["Objects"], captured, snapshot.mGroups );

        const std::string text{ YAML::Dump( snapshot.mArchive.mDocument ) };
        snapshot.mText.assign( text.data(), text.size() );

        return snapshot;
    }

    static auto LoadActors( scene::World &world, const ActorSnapshot &snapshot ) -> void {
        if ( snapshot.IsEmpty() ) {
            return;
        }

        ( void )world.LoadCell( snapshot.mArchive );

        // The cell loads its roots unparented with their saved local transforms; reattaching
        // keeps those, so each root returns to the exact pose it had under its parent.
        for ( const auto &root: snapshot.mRoots ) {
            if ( root.mParentID != 0 && !world.ReparentActor( root.mID, root.mParentID ) ) {
                MKT_CORE_LOGGER_ERROR( "Undo: cannot reattach actor {} to its parent {}.", root.mID, root.mParentID );
            }
        }

        for ( const auto &[id, group]: snapshot.mGroups ) {
            world.SetActorGroup( id, group );
        }
    }

    auto ReplaceActors( scene::World &world, const ActorSnapshot &from, const ActorSnapshot &to ) -> void {
        MKT_BEGIN_PROFILER();

        // A removal queued in the previous frame must not hit a GUID restored now.
        world.ApplyQueuedRemovals();

        for ( const auto &root: from.mRoots ) {
            ( void )world.RemoveActorNow( root.mID );
        }

        // The target's GUIDs can still be in use when the step kept them ( a reparent ).
        for ( const auto &root: to.mRoots ) {
            ( void )world.RemoveActorNow( root.mID );
        }

        try {
            LoadActors( world, to );
        } catch ( ... ) {
            // LoadCell leaves the world unchanged on failure: put the removed actors back.
            LoadActors( world, from );
            throw;
        }

        world.NotifyHierarchyChanged( true );
    }

    auto NewActorGuid( const scene::World &world ) -> core::u64 {
        for ( ;; ) {
            const core::u64 id{ static_cast<core::u32>( math::random::Guid{} ) };

            if ( id != 0 && !world.FindByID( id ) ) {
                return id;
            }
        }
    }

    ActorSnapshotCommand::ActorSnapshotCommand( ActorSnapshot before, ActorSnapshot after )
        : mBefore{ eastl::move( before ) }, mAfter{ eastl::move( after ) } {
    }

    auto ActorSnapshotCommand::Undo( EditorState &state ) -> void {
        ReplaceActors( RequireScene( state ), mAfter, mBefore );
    }

    auto ActorSnapshotCommand::Redo( EditorState &state ) -> void {
        ReplaceActors( RequireScene( state ), mBefore, mAfter );
    }

    auto ActorSnapshotCommand::GetMemorySize() const -> core::usize {
        return sizeof( *this ) + mBefore.GetMemorySize() + mAfter.GetMemorySize();
    }

    CreateActorsCommand::CreateActorsCommand( eastl::vector<core::u64> ids )
        : mIDs{ eastl::move( ids ) } {
    }

    auto CreateActorsCommand::Undo( EditorState &state ) -> void {
        auto &world{ RequireScene( state ) };
        world.ApplyQueuedRemovals();

        // Capture now: a model publishes its meshes after the creation was recorded.
        mCreated = CaptureActors( world, mIDs );

        // An actor still queued ( its model streaming ) must not appear after the undo.
        for ( const auto id: mIDs ) {
            if ( !world.FindByID( id ) ) {
                ( void )world.CancelQueuedActor( id );
            }
        }

        for ( const auto &root: mCreated.mRoots ) {
            ( void )world.RemoveActorNow( root.mID );
        }

        world.NotifyHierarchyChanged( true );
    }

    auto CreateActorsCommand::Redo( EditorState &state ) -> void {
        ReplaceActors( RequireScene( state ), {}, mCreated );
    }

    auto CreateActorsCommand::GetMemorySize() const -> core::usize {
        return sizeof( *this ) + mIDs.size() * sizeof( core::u64 ) + mCreated.GetMemorySize();
    }

    TransformCommand::TransformCommand( eastl::vector<Record> records )
        : mRecords{ eastl::move( records ) } {
    }

    auto TransformCommand::Undo( EditorState &state ) -> void {
        auto &world{ RequireScene( state ) };

        // Parents come first; moving a parent with its children keeps their local poses.
        for ( const auto &record: mRecords ) {
            world.SetLocalTransform( record.mID, record.mBefore, true );
        }
    }

    auto TransformCommand::Redo( EditorState &state ) -> void {
        auto &world{ RequireScene( state ) };

        for ( const auto &record: mRecords ) {
            world.SetLocalTransform( record.mID, record.mAfter, true );
        }
    }

    auto TransformCommand::GetMemorySize() const -> core::usize {
        return sizeof( *this ) + mRecords.size() * sizeof( Record );
    }

    auto CaptureLocalTransforms( const scene::World &world, core::u64 id ) -> eastl::vector<eastl::pair<core::u64, core::float4x4>> {
        eastl::vector<eastl::pair<core::u64, core::float4x4>> transforms{};
        const auto *actor{ world.FindByID( id ) };

        if ( !actor ) {
            return transforms;
        }

        transforms.emplace_back( id, actor->GetComponent<scene::TransformComponent>().GetTransform() );

        for ( const auto childID: actor->GetComponent<scene::RelationComponent>().GetChildren() ) {
            if ( const auto *child{ world.FindByID( childID ) } ) {
                transforms.emplace_back( childID, child->GetComponent<scene::TransformComponent>().GetTransform() );
            }
        }

        return transforms;
    }

    auto SceneSettings::Capture( const scene::World &world ) -> SceneSettings {
        return {
            .mEnvironmentSource = world.GetEnvironmentLightingSource(),
            .mAtmosphere = world.GetAtmosphereSettings(),
            .mToneMapping = world.GetToneMapping(),
            .mPartition = world.GetPartitionSettings(),
            .mPhysics = world.GetPhysicsSettings(),
        };
    }

    auto SceneSettings::Apply( scene::World &world ) const -> void {
        world.SetEnvironmentLightingSource( mEnvironmentSource );
        world.SetAtmosphereSettings( mAtmosphere );
        world.SetToneMapping( mToneMapping );
        world.SetPartitionSettings( mPartition );
        world.SetPhysicsSettings( mPhysics );
    }

    SceneSettingsCommand::SceneSettingsCommand( SceneSettings before, SceneSettings after )
        : mBefore{ eastl::move( before ) }, mAfter{ eastl::move( after ) } {
    }

    auto SceneSettingsCommand::Undo( EditorState &state ) -> void {
        mBefore.Apply( RequireScene( state ) );
    }

    auto SceneSettingsCommand::Redo( EditorState &state ) -> void {
        mAfter.Apply( RequireScene( state ) );
    }

    auto SceneSettingsCommand::MergeWith( IUndoCommand &next ) -> bool {
        auto *settings{ dynamic_cast<SceneSettingsCommand *>( &next ) };

        if ( !settings ) {
            return false;
        }

        mAfter = settings->mAfter;
        return true;
    }

    auto EditSceneSettings( EditorState &state, eastl::string_view label, const eastl::function<void( scene::World & )> &edit ) -> void {
        if ( !state.mActiveScene ) {
            return;
        }

        auto &world{ *state.mActiveScene };
        auto before{ SceneSettings::Capture( world ) };
        edit( world );

        state.mUndo.Push( state, label, eastl::make_unique<SceneSettingsCommand>( eastl::move( before ), SceneSettings::Capture( world ) ) );
    }

    auto PushActor( EditorState &state, scene::ActorCreateInfo info ) -> core::u64 {
        if ( !state.mActiveScene ) {
            return 0;
        }

        info.mGuid = NewActorGuid( *state.mActiveScene );
        const auto id{ info.mGuid };

        if ( info.mModel || info.mModelAsset.GetID() ) {
            state.mPlacedModels.push_back( id );
        }

        eastl::string label{ MKT_LOC( "undo_create" ) };
        label += " ";
        label += info.mName;

        state.mActiveScene->PushActor( info );
        RecordCreatedActors( state, label, eastl::span<const core::u64>{ &id, 1 } );

        return id;
    }

    auto RecordCreatedActor( EditorState &state, const scene::Actor &actor ) -> void {
        const auto &tag{ actor.GetComponent<scene::TagComponent>() };
        const core::u64 id{ tag.GetGuid() };

        eastl::string label{ MKT_LOC( "undo_create" ) };
        label += " ";
        label += tag.GetTag();

        RecordCreatedActors( state, label, eastl::span<const core::u64>{ &id, 1 } );
    }

    auto RecordCreatedActors( EditorState &state, eastl::string_view label, eastl::span<const core::u64> ids ) -> void {
        if ( ids.empty() ) {
            return;
        }

        state.mUndo.Push( state, label, eastl::make_unique<CreateActorsCommand>( eastl::vector<core::u64>{ ids.begin(), ids.end() } ) );
    }

    auto DeleteActors( EditorState &state, eastl::span<const core::u64> ids ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !state.mActiveScene || ids.empty() ) {
            return;
        }

        auto &world{ *state.mActiveScene };
        const auto label{ MKT_LOC( "undo_delete" ) };
        ScopedUndoTransaction transaction{ state.mUndo, state, label };

        const auto roots{ GetTopmostActors( world, ids ) };
        auto before{ state.mUndo.IsRecording() ? CaptureActors( world, roots ) : ActorSnapshot{} };

        state.SelectEntity( nullptr );

        for ( const auto id: roots ) {
            world.RemoveActor( id );
        }

        state.mUndo.Push( state, label, eastl::make_unique<ActorSnapshotCommand>( eastl::move( before ), ActorSnapshot{} ) );
    }

    auto DuplicateActors( EditorState &state, eastl::span<const core::u64> ids ) -> eastl::vector<core::u64> {
        MKT_BEGIN_PROFILER();

        eastl::vector<core::u64> duplicates{};

        if ( !state.mActiveScene ) {
            return duplicates;
        }

        auto &world{ *state.mActiveScene };

        for ( const auto id: GetTopmostActors( world, ids ) ) {
            if ( auto *duplicate{ world.DuplicateActor( world.FindByID( id ) ) } ) {
                duplicates.push_back( duplicate->GetComponent<scene::TagComponent>().GetGuid() );
            }
        }

        RecordCreatedActors( state, MKT_LOC( "undo_duplicate" ), duplicates );
        return duplicates;
    }

    ScopedActorEdit::ScopedActorEdit( EditorState &state, eastl::string_view label, eastl::span<const core::u64> ids )
        : mState{ state }, mLabel{ label }, mIDs{ ids.begin(), ids.end() } {
        mRecording = state.mActiveScene && state.mUndo.IsRecording();

        if ( mRecording ) {
            mBefore = CaptureActors( *state.mActiveScene, mIDs );
        }
    }

    ScopedActorEdit::~ScopedActorEdit() {
        if ( !mRecording || !mState.mActiveScene ) {
            return;
        }

        try {
            auto after{ CaptureActors( *mState.mActiveScene, mIDs ) };

            if ( !( after == mBefore ) ) {
                mState.mUndo.Push( mState, mLabel, eastl::make_unique<ActorSnapshotCommand>( eastl::move( mBefore ), eastl::move( after ) ) );
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Undo: cannot record '{}': {}", mLabel.c_str(), error.what() );
        }
    }
}// namespace mikoto::editor
