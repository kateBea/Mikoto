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

#ifndef MIKOTO_APPLICATION_SCENE_UNDO_HH
#define MIKOTO_APPLICATION_SCENE_UNDO_HH

#include <EASTL/algorithm.h>
#include <EASTL/functional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Application/UndoHistory.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Scene/ActorArchive.hh>
#include <Scene/World.hh>

namespace mikoto::editor {
    /**
     * Serialized actors and where they sat, restorable with the same GUIDs.
     *
     * Holds the topmost of the captured actors with their transform children ( the scene
     * format, World::CaptureCell ). Parents and group folders outside the capture are kept
     * by GUID and reattached on restore, with the saved local transforms.
     */
    struct ActorSnapshot {
        /** Where an actor was in the hierarchy. */
        struct Placement {
            core::u64 mID{};
            core::u64 mParentID{};

            MKT_NODISCARD friend auto operator==( const Placement &, const Placement & ) -> bool = default;
        };

        scene::ActorArchive mArchive{};
        eastl::vector<Placement> mRoots{};

        /** Group folder of every captured actor that is in one ( actor, group ). */
        eastl::vector<eastl::pair<core::u64, core::u64>> mGroups{};

        /** The archive as text: compares snapshots and sizes them. */
        eastl::string mText{};

        MKT_NODISCARD auto IsEmpty() const -> bool { return mRoots.empty(); }
        MKT_NODISCARD auto GetMemorySize() const -> core::usize;

        /**
         * The text refers to materials by their index in the archive, which keeps them by handle:
         * swapping one material for another changes only the handles, so both are compared.
         */
        MKT_NODISCARD friend auto operator==( const ActorSnapshot &left, const ActorSnapshot &right ) -> bool {
            const auto &leftMaterials{ left.mArchive.mMaterials };
            const auto &rightMaterials{ right.mArchive.mMaterials };

            return left.mRoots == right.mRoots && left.mGroups == right.mGroups && left.mText == right.mText &&
                   leftMaterials.size() == rightMaterials.size() &&
                   eastl::equal( leftMaterials.begin(), leftMaterials.end(), rightMaterials.begin(),
                       []( const auto &first, const auto &second ) { return first.GetPtr() == second.GetPtr(); } );
        }
    };

    /** The actors of @p ids that exist and have no ancestor among @p ids, in order. */
    MKT_NODISCARD auto GetTopmostActors( const scene::World &world, eastl::span<const core::u64> ids ) -> eastl::vector<core::u64>;

    /** Captures @p ids that exist; descendants of another captured actor come with it. */
    MKT_NODISCARD auto CaptureActors( const scene::World &world, eastl::span<const core::u64> ids ) -> ActorSnapshot;

    /**
     * Turns the actors of @p from into the actors of @p to, now.
     *
     * Removes @p from's actors, then loads @p to's with their GUIDs, parents and groups.
     * Runs only between frames ( undo and redo ).
     */
    auto ReplaceActors( scene::World &world, const ActorSnapshot &from, const ActorSnapshot &to ) -> void;

    /** A GUID no actor of @p world uses, for creation whose undo must know the actor. */
    MKT_NODISCARD auto NewActorGuid( const scene::World &world ) -> core::u64;

    /** Any change to whole actors: properties, components, parent, group, creation, deletion. */
    class ActorSnapshotCommand final : public IUndoCommand {
    public:
        ActorSnapshotCommand( ActorSnapshot before, ActorSnapshot after );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override;
        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

    private:
        ActorSnapshot mBefore{};
        ActorSnapshot mAfter{};
    };

    /**
     * Actors created with known GUIDs. The created actors are captured when the step is
     * undone, so actors a model publishes after creation ( its meshes ) come back on redo.
     */
    class CreateActorsCommand final : public IUndoCommand {
    public:
        explicit CreateActorsCommand( eastl::vector<core::u64> ids );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override;
        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

    private:
        eastl::vector<core::u64> mIDs{};
        ActorSnapshot mCreated{};
    };

    /** Local transforms of one gizmo drag: the moved actor and its direct children. */
    class TransformCommand final : public IUndoCommand {
    public:
        /** An actor's place before and after. */
        struct Record {
            core::u64 mID{};
            core::float4x4 mBefore{ 1.0f };
            core::float4x4 mAfter{ 1.0f };
        };

        explicit TransformCommand( eastl::vector<Record> records );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override;
        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

    private:
        eastl::vector<Record> mRecords{};
    };

    /** Local transforms of @p id and its direct children, the parent first. */
    MKT_NODISCARD auto CaptureLocalTransforms( const scene::World &world, core::u64 id ) -> eastl::vector<eastl::pair<core::u64, core::float4x4>>;

    /** The scene settings the Lighting, Renderer and World Partition panels edit. */
    struct SceneSettings {
        graphics::AtmosphereSettings mAtmosphere{};
        graphics::ToneMapper mToneMapping{};
        scene::WorldPartitionSettings mPartition{};
        physics::PhysicsSceneSettings mPhysics{};

        MKT_NODISCARD static auto Capture( const scene::World &world ) -> SceneSettings;
        auto Apply( scene::World &world ) const -> void;
    };

    /** Undoes a change to the scene's settings. */
    class SceneSettingsCommand final : public IUndoCommand {
    public:
        SceneSettingsCommand( SceneSettings before, SceneSettings after );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetMemorySize() const -> core::usize override { return sizeof( *this ); }
        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eScene }; }

        /** A slider drag sets the settings every frame; the frames of one drag are one step. */
        MKT_NODISCARD auto MergeWith( IUndoCommand &next ) -> bool override;

    private:
        SceneSettings mBefore{};
        SceneSettings mAfter{};
    };

    // Editor operations: each changes the active scene and records one undo step.

    /** Runs @p edit on the active scene's settings and records the change. */
    auto EditSceneSettings( EditorState &state, eastl::string_view label, const eastl::function<void( scene::World & )> &edit ) -> void;

    /**
     * Queues an actor ( World::PushActor ) with a GUID chosen here, and records it.
     * @return The GUID the actor will have once the world creates it.
     */
    auto PushActor( EditorState &state, scene::ActorCreateInfo info ) -> core::u64;

    /** Records an actor just created ( World::CreateActor, a prefab ) as "Create <name>". */
    auto RecordCreatedActor( EditorState &state, const scene::Actor &actor ) -> void;

    /** Records actors just created with these GUIDs ( see NewActorGuid ). */
    auto RecordCreatedActors( EditorState &state, eastl::string_view label, eastl::span<const core::u64> ids ) -> void;

    /** Deletes the actors and their children, clearing the selection. */
    auto DeleteActors( EditorState &state, eastl::span<const core::u64> ids ) -> void;

    /** Duplicates each actor beside the original. @return The duplicates' GUIDs. */
    auto DuplicateActors( EditorState &state, eastl::span<const core::u64> ids ) -> eastl::vector<core::u64>;

    /**
     * Records whatever happens to some actors during its lifetime as one step.
     *
     * For edits that keep the actors' GUIDs: reparenting, grouping, renaming, enabling,
     * adding or removing components, dropping a material or an animation onto an actor.
     */
    class ScopedActorEdit final {
    public:
        ScopedActorEdit( EditorState &state, eastl::string_view label, eastl::span<const core::u64> ids );

        ScopedActorEdit( const ScopedActorEdit & ) = delete;

        auto operator=( const ScopedActorEdit & ) -> ScopedActorEdit & = delete;

        ~ScopedActorEdit();

    private:
        EditorState &mState;
        eastl::string mLabel{};
        eastl::vector<core::u64> mIDs{};
        ActorSnapshot mBefore{};
        bool mRecording{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SCENE_UNDO_HH
