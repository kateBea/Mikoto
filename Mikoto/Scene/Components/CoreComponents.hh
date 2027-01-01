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

#ifndef MIKOTO_SCENE_COMPONENTS_CORE_COMPONENTS_HH
#define MIKOTO_SCENE_COMPONENTS_CORE_COMPONENTS_HH

#include <array>
#include <string>

#include <EASTL/array.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/compatibility.hpp>
#include <glm/gtx/quaternion.hpp>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Scene/GeometryChanges.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::scene {
    class World;
    class Actor;

    /**
     * Source link on a prefab root; its children remain ordinary actors in the owning world.
     *
     * A linked one follows the file: it knows which of its actors is which there, and a scene only saves what differs
     * ( PrefabLinks.hh ). Others, such as those of older scenes, are copies that only remember where they came from.
     */
    class PrefabInstanceComponent {
    public:
        explicit PrefabInstanceComponent( const filesystem::Path &source = {}, eastl::string_view name = "Prefab" );

        /** An actor of the file, and the one that it is here; 0 for one that was removed. */
        struct LinkedActor {
            core::u64 mFile{};
            core::u64 mActor{};
        };

        auto SetPrefabName( eastl::string_view name ) -> void;
        auto SetSourcePath( const filesystem::Path &source ) -> void;

        /** Makes it follow the file as it was read with this number ( PrefabFiles ). */
        auto Link( core::u32 revision, eastl::vector<LinkedActor> actors ) -> void;
        /** What a document said of it, whose file is missing. */
        auto SetMissing( eastl::string_view record ) -> void;

        MKT_NODISCARD auto IsLinked() const -> bool;
        MKT_NODISCARD auto GetRevision() const -> core::u32;
        MKT_NODISCARD auto GetActors() -> eastl::vector<LinkedActor> &;
        MKT_NODISCARD auto GetActors() const -> const eastl::vector<LinkedActor> &;
        /** Empty unless its file is missing. */
        MKT_NODISCARD auto GetMissing() const -> const eastl::string &;

        /**
         * Retrieves the source asset used to create this instance.
         *
         * @return Borrowed path; empty for an unsaved in-memory prefab.
         */
        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path &;

        /**
         * Retrieves the source asset's display name.
         *
         * @return Borrowed name, invalidated by SetPrefabName() or component destruction.
         */
        MKT_NODISCARD auto GetPrefabName() const -> eastl::string_view;

    private:
        filesystem::Path mSourcePath{};
        eastl::string mPrefabName{};

        bool mIsLinked{};
        core::u32 mRevision{};
        eastl::vector<LinkedActor> mActors{};
        eastl::string mMissing{};
    };

    /** An actor's name, identity, tag, layer and switches. Every actor has one. */
    class TagComponent : public GeometryChangeSource {
    public:
        explicit TagComponent() = default;
        explicit TagComponent( eastl::string_view tag, bool active = true );

        TagComponent( const TagComponent &other );
        TagComponent( TagComponent &&other ) noexcept;

        auto operator=( const TagComponent &other ) -> TagComponent &;
        auto operator=( TagComponent &&other ) noexcept -> TagComponent &;

        auto SetActive( bool value ) -> void;
        auto SetTag( eastl::string_view newName ) -> void;

        /** Static actors don't move at runtime ( Unity's Static flag ): baked reflection probes capture
         * only them, so moving props leave no ghost in the probes. */
        auto SetStatic( bool value ) -> void;

        /** Whether a click in the editor's Scene view can select the actor; off for a landscape or
         * an ocean that would get in the way. The Hierarchy still selects it. */
        auto SetPickable( bool value ) -> void;

        /** The actor's tag ( Unity's GameObject.tag ), one of the project's tags; empty is Untagged.
         * Not to be confused with GetTag, the actor's name. */
        auto SetActorTag( eastl::string_view tag ) -> void;

        /** The actor's layer ( 0 to kLayerCount - 1 ), which physics query masks filter. */
        auto SetLayer( core::u32 layer ) -> void;

        MKT_NODISCARD auto IsStatic() const -> bool;

        MKT_NODISCARD auto IsPickable() const -> bool;

        MKT_NODISCARD auto GetActorTag() const -> const eastl::string &;

        MKT_NODISCARD auto GetLayer() const -> core::u32;

        MKT_NODISCARD auto GetGuid() const -> core::u32;
        /** Mutable identity access queues a pending renderer update. */
        MKT_NODISCARD auto GetGuidObject() -> math::random::Guid &;

        /** Whether the actor takes part in the scene: it and every parent are switched on. */
        MKT_NODISCARD auto IsActive() const -> bool;

        /** The actor's own switch, whatever its parents' are. Scenes save this one. */
        MKT_NODISCARD auto IsActiveSelf() const -> bool;

        MKT_NODISCARD auto GetTag() const -> const eastl::string &;

    private:
        friend class World;
        friend class Actor;

    private:
        World *mScene{};

        eastl::string mTag{};
        eastl::string mActorTag{};
        math::random::Guid mGuid{};
        core::u32 mLayer{};

        bool mIsActive{};
        bool mIsParentActive{ true }; // Kept by the world.
        bool mIsStatic{};
        bool mIsPickable{ true };
    };

    /** A pose for large worlds: a double-precision position and a float basis ( rotation
     * times scale, including any shear from a scaled parent ). Float keeps millimetres only
     * within about 8 km of zero; double keeps them across any world.
     */
    struct TransformPose {
        core::double3 mPosition{};
        core::float3x3 mBasis{ 1.0f };

        /** The pose as a float matrix relative to @p origin: precise near the origin. */
        MKT_NODISCARD auto ToRelativeMatrix( const core::double3 &origin ) const -> core::float4x4;

        /** this * local: the world pose of a child at @p local under this pose. */
        MKT_NODISCARD auto Compose( const TransformPose &local ) const -> TransformPose;

        /** this^-1 * world: the local pose under this pose that lands at @p world. */
        MKT_NODISCARD auto ToLocal( const TransformPose &world ) const -> TransformPose;

        auto operator==( const TransformPose &other ) const -> bool = default;
    };

    /** Where an actor is, relative to its parent. Every actor has one. */
    class TransformComponent : public GeometryChangeSource {
    public:
        explicit TransformComponent();

        TransformComponent(
            const core::double3 &position,
            const core::float3 &size,
            const core::float3 &angles );

        TransformComponent( const TransformComponent &other );
        TransformComponent( TransformComponent &&other ) noexcept;

        auto operator=( const TransformComponent &other ) -> TransformComponent &;
        auto operator=( TransformComponent &&other ) noexcept -> TransformComponent &;

        auto SetRotation( const core::float3 &value ) -> void;
        auto SetRotation( const core::quat &quaternion ) -> void;
        auto SetTranslation( const core::double3 &value ) -> void;
        auto SetTransform( const core::float4x4 &transform ) -> void;

        /** Sets the parent-relative pose without the float round trip of SetTransform: the
         * translation stays double. The basis may carry shear ( a scaled parent's inverse ).
         */
        auto SetLocalPose( const core::double3 &translation, const core::float3x3 &basis ) -> void;

        auto SetUniformSale( const bool value ) -> void;
        auto SetScale( const core::float3 &value ) -> void;

        auto ComputeTransform( const core::double3 &position, const core::float3 &size, const core::float3 &angles ) -> void;

        /** Parent-relative translation, in double precision. */
        MKT_NODISCARD auto GetTranslation() const -> const core::double3 &;
        MKT_NODISCARD auto GetRotation() const -> const core::float3 &;
        MKT_NODISCARD auto GetScale() const -> const core::float3 &;

        /** Parent-relative matrix. Its translation is float: exact for children and for roots
         * near the origin; GetTranslation keeps the double value.
         */
        MKT_NODISCARD auto GetTransform() const -> const core::float4x4 &;
        MKT_NODISCARD auto HasUniformScale() const -> bool;

        MKT_NODISCARD auto GetRotationQuat() const -> core::quat;

        /** World matrix relative to the world's origin ( World::GetOrigin ), for rendering and
         * every float consumer. Absolute positions come from GetWorldPosition.
         */
        MKT_NODISCARD auto GetWorldTransform() const -> const core::float4x4 &;
        MKT_NODISCARD auto GetWorldPosition() const -> const core::double3 &;
        MKT_NODISCARD auto GetWorldPose() const -> TransformPose;
        MKT_NODISCARD auto GetLocalPose() const -> TransformPose;
        MKT_NODISCARD auto GetWorldRevision() const -> core::u64;

        ~TransformComponent() = default;

    private:
        friend class World;

    private:
        // [Internal usage]
        /** The one place that says that the actor moved. On the main thread only. */
        auto MarkMoved() -> void;
        auto RecomputeLocalTransform() -> void;

        static auto NextWorldRevision() -> core::u64;

    private:
        // Transform vectors
        core::double3 mTranslation{};
        core::float3 mRotation{};
        core::float3 mScale{};

        // World pose: the absolute position, and the matrix relative to the world's origin.
        core::double3 mWorldPosition{};
        core::float4x4 mWorldTransform{ math::constants::Identity<core::float4x4>() };

        // Model matrix (defines object translation, rotation and scale
        // according to the current transform values/vectors in model space
        core::float4x4 mTransform{};

        bool mHasUniformScale{};
        // Assignment and local edits invalidate the scene-owned world cache.
        bool mTransformDirty{ true };
        core::u64 mWorldRevision{ NextWorldRevision() };
    };

    /** How world partition treats a hierarchy; read on its root. */
    enum class StreamingPolicy : core::u8 {
        /**
         * Streams with its cell when the hierarchy holds meshes, colliders, lights, particles
         * or sounds, and nothing global ( cameras, scripts, players, environment, joints ) or
         * moving ( dynamic or kinematic bodies, soft bodies, cloth ).
         */
        eAutomatic,
        /**
         * Streams with the cell its root is in, which changes as it moves; once it has left its
         * first cell it comes back where it was. One spawned while playing joins the same way.
         */
        eSpatial,
        eAlwaysLoaded,
        eCount,
    };

    /** Whether an actor is unloaded together with its cell in a partitioned world. */
    class StreamingComponent {
    public:
        explicit StreamingComponent( StreamingPolicy policy = StreamingPolicy::eAutomatic );

        auto SetPolicy( StreamingPolicy policy ) -> void;

        MKT_NODISCARD auto GetPolicy() const -> StreamingPolicy;

    private:
        StreamingPolicy mPolicy{ StreamingPolicy::eAutomatic };
    };

    /** Marks an entity that is only a piece of an actor to draw ( World::CreateRenderPart ). */
    struct RenderPartComponent {
        entt::entity mOwner{ entt::null };
    };

    /**
     * Defines parent-child relationships between entities.
     * Establishes a structural hierarchy with dependencies,
     * allowing entities to inherit transformations and other properties from their parents.
     */
    class RelationComponent {
    public:
        explicit RelationComponent( const eastl::optional<core::u64> parent = eastl::nullopt );

        RelationComponent( const RelationComponent &other );
        RelationComponent( RelationComponent &&other ) = default;

        auto operator=( const RelationComponent &other ) -> RelationComponent &;
        auto operator=( RelationComponent &&other ) -> RelationComponent & = default;

        auto EraseChild( core::u64 id ) -> void;
        auto RegisterChild( core::u64 id ) -> void;

        auto SetParent( core::u64 uid ) -> void;

        MKT_NODISCARD auto HasParent() const -> bool;
        MKT_NODISCARD auto HasChildren() const -> bool;
        MKT_NODISCARD auto IsChild( const core::u64 id ) const -> bool;
        MKT_NODISCARD auto GetParent() const -> const eastl::optional<core::u64> &;

        MKT_NODISCARD auto IsLeaf() const -> bool;
        MKT_NODISCARD auto GetChildren() const -> const ankerl::unordered_dense::set<core::u64> &;

        ~RelationComponent() = default;

    private:
        friend class World;

    private:
        eastl::optional<core::u64> mParent{};
        // Organizational membership is independent of the transform parent.
        eastl::optional<core::u64> mGroup{};
        ankerl::unordered_dense::set<core::u64> mChildrenIDs{};
        World *mScene{};
        core::u64 mEntityID{};
    };

    /**
     * Defines logical associations between entities without establishing
     * hierarchical or transform dependencies. Groups are entities themselves
     * and may contain both regular entities and other groups.
     */
    class GroupComponent {
    public:
        GroupComponent() = default;

        /** Membership belongs to the scene; use World::DuplicateActor to clone groups. */
        GroupComponent( const GroupComponent &other ) = delete;
        GroupComponent( GroupComponent &&other ) = default;

        auto operator=( const GroupComponent &other ) -> GroupComponent & = delete;
        auto operator=( GroupComponent &&other ) -> GroupComponent & = default;

        auto AddEntity( core::u64 entityID ) -> bool;
        auto RemoveActor( core::u64 entityID ) -> void;

        MKT_NODISCARD auto HasChildren() const -> bool;
        MKT_NODISCARD auto Contains( core::u64 entityID ) const -> bool;

        MKT_NODISCARD auto GetChildren() const -> const ankerl::unordered_dense::set<core::u64> &;

        ~GroupComponent() = default;

    private:
        friend class World;

    private:
        // I do not need an ID here, Groups are entities and as such
        // they grab their ID from the tag component

        // GUIDs of entities belonging to this group.
        // Members may themselves contain GroupComponent.
        ankerl::unordered_dense::set<core::u64> mChildren{};
        World *mScene{};
        core::u64 mEntityID{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_CORE_COMPONENTS_HH
