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

#ifndef MIKOTO_SCENE_COMPONENT_SERIALIZER_HH
#define MIKOTO_SCENE_COMPONENT_SERIALIZER_HH

// How components travel in documents ( scenes, prefabs, streamed cells ) and between actors: each
// type registers one ComponentSerializer in its domain's serializer file, and World walks them.
//
// Loading has two halves. Reading decodes a whole document before anything in the world changes, so
// a bad file leaves the scene alone; it gives an installer, which adds the component to its actor
// once that exists. References to other actors are reconnected last, when all of them do.

#include <functional>

#include <ankerl/unordered_dense.h>

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>


#include <Assets/AssetModel.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Material/Material.hh>

#include <Scene/Actor.hh>
#include <Scene/ActorMaterialFiles.hh>

namespace mikoto::scene {

    class TransformComponent;
    class World;

    /** A document's animators by saved id, made in the world once for all the actors that share one. */
    class AnimatorArchive {
    public:
        /** Decodes an AnimatorComponent record. False for one without a model, which adds nothing. */
        auto Read( const yaml::Node &node ) -> bool;

        /** The world's animator for a saved id, made on first use. Throws when the document has none. */
        auto Acquire( World &world, core::u64 savedID ) -> core::u64;

        /** Destroys the animators made so far: the document failed to load. */
        auto Discard( World &world ) -> void;

    private:
        // [Internal types]
        struct Entry {
            yaml::Node mNode{};
            asset::ModelHandle mModel{};
            core::u64 mID{};// in the world, once made
        };

    private:
        ankerl::unordered_dense::map<core::u64, Entry> mEntries{};
    };

    /** The surface materials of a document, which actors refer to by index. */
    struct ActorMaterialTable {
        ankerl::unordered_dense::map<const material::IMaterial *, core::u32> mIndices{};
        yaml::Node mReferences{ yaml::NodeType::eSequence };
    };

    /** What a component is written with; the key is written already. */
    struct ComponentWriter {
        const World &mWorld;
        const Actor &mActor;
        yaml::Emitter &mOutput;
        ActorMaterialFiles &mMaterialFiles;
        ActorMaterialTable &mMaterials;
    };

    /** Starts an actor's record: its type, id and components, then the open list of its children's records. */
    auto OpenActorRecord( ComponentWriter &writer ) -> void;

    /** Ends the record, once those of the children are written. */
    auto CloseActorRecord( yaml::Emitter &emitter ) -> void;

    /** An actor's record with all those below it. Writes nothing for no actor. */
    auto WriteActorRecords( yaml::Emitter &emitter, const Actor *root, const World &world, ActorMaterialTable &materials, ActorMaterialFiles &materialFiles ) -> void;

    /** What a component is read with. */
    struct ComponentReader {
        const yaml::Node &mNode;  /**< the component's own record */
        const yaml::Node &mObject; /**< its actor's */
        core::i32 mVersion{};     /**< of the document */
        ActorMaterialFiles &mMaterialFiles;
        eastl::span<const material::MaterialHandle> mMaterials{};
        AnimatorArchive &mAnimators;
    };

    /** Where a component that was read is added. */
    struct ComponentTarget {
        World &mWorld;
        Actor &mActor;
        AnimatorArchive &mAnimators;
        bool mHasMainCamera{}; /**< the live scene has one; what is added may bring several, and their priority decides */
        bool mAppending{};     /**< beside a live scene, whose main camera stays */
    };

    /** An actor being duplicated. */
    struct ComponentCopy {
        World &mWorld;
        const Actor &mSource;
        Actor &mResult;
        ankerl::unordered_dense::map<core::u64, core::u64> &mAnimatorIDs; /**< source to copy */
    };

    using ActorReferenceMap = std::function<core::u64( core::u64 )>;

    /** An actor whose references to others are being reconnected. */
    struct ActorReferences {
        World &mWorld;
        Actor &mActor;
        const ActorReferenceMap &mFind;   /**< 0 for an actor that is gone */
        const ActorReferenceMap &mRequire; /**< throws for one */
    };

    using ComponentInstaller = std::function<void( ComponentTarget & )>;

    /** Components some others look at when they are added go first. */
    enum class ComponentStage : core::u32 {
        eMaterial, /**< a mesh without one gets a default material */
        eMesh,    /**< places its actor as the model does, until the pose is set */
        ePose,    /**< tag and transform */
        eDefault,
        eBody,    /**< a body without a collider gets a default box */
        eJoint,   /**< what needs the body: joints, characters */
    };

    /** How one type of component is saved, loaded and copied. */
    struct ComponentSerializer {
        eastl::string_view mKey{}; /**< in the actor's record */
        ComponentStage mStage{ ComponentStage::eDefault };

        // Whether the actor has something to write under the key. Null: read only ( older files ).
        bool ( *mHas )( const World &world, const Actor &actor ){};
        void ( *mWrite )( ComponentWriter &writer ){};

        /** Null when World reads the key itself. An empty installer adds nothing. */
        ComponentInstaller ( *mRead )( const ComponentReader &reader ){};

        // Decides itself whether the source has something to copy. Null: not copied.
        void ( *mCopy )( ComponentCopy &copy ){};

        // Null without references.
        void ( *mReconnect )( ActorReferences &references ){};
    };

    /** Every component serializer, in the order files are written. */
    class ComponentSerializers {
    public:
        auto Add( const ComponentSerializer &serializer ) -> void;

        /** In the order of a record's keys. */
        MKT_NODISCARD auto GetFileOrder() const -> eastl::span<const ComponentSerializer>;

        /** In the order components are added to an actor. */
        MKT_NODISCARD auto GetStageOrder() const -> eastl::span<const ComponentSerializer>;

        MKT_NODISCARD static auto Get() -> const ComponentSerializers &;

    private:
        // [Internal usage]
        auto Sort() -> void;

    private:
        eastl::vector<ComponentSerializer> mFileOrder{};
        eastl::vector<ComponentSerializer> mStageOrder{};
    };

    /** One per domain, in the domain's serializer file. */
    auto AddUiSerializers( ComponentSerializers &serializers ) -> void;
    auto AddCoreSerializers( ComponentSerializers &serializers ) -> void;
    auto AddMediaSerializers( ComponentSerializers &serializers ) -> void;
    auto AddMorphSerializers( ComponentSerializers &serializers ) -> void;
    auto AddCameraSerializers( ComponentSerializers &serializers ) -> void;
    auto AddPhysicsSerializers( ComponentSerializers &serializers ) -> void;
    auto AddNavigationSerializers( ComponentSerializers &serializers ) -> void;
    auto AddRenderingSerializers( ComponentSerializers &serializers ) -> void;
    auto AddScriptingSerializers( ComponentSerializers &serializers ) -> void;
    auto AddAnimationSerializers( ComponentSerializers &serializers ) -> void;
    auto AddEnvironmentSerializers( ComponentSerializers &serializers ) -> void;

    /** A transform's record, for a pose the actor does not have. */
    MKT_NODISCARD auto SerializeTransform( const TransformComponent &transform ) -> yaml::Node;

    // The usual callbacks of a component that is plain data.

    template<typename Component>
    MKT_NODISCARD auto HasComponentToWrite( const World &, const Actor &actor ) -> bool {
        return actor.HasComponent<Component>();
    }

    template<typename Component>
    MKT_NODISCARD auto InstallComponent( Component component ) -> ComponentInstaller {
        return [component = eastl::move( component )]( ComponentTarget &target ) {
            target.mActor.AddComponent<Component>( component );
        };
    }

    template<typename Component>
    auto CopyComponent( ComponentCopy &copy ) -> void {
        if ( copy.mSource.HasComponent<Component>() ) {
            copy.mResult.AddComponent<Component>( copy.mSource.GetComponent<Component>() );
        }
    }
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENT_SERIALIZER_HH
