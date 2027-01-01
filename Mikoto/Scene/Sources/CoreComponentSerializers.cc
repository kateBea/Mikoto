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

#include <string>

#include <Assets/AssetRegistryService.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>
#include <Scene/TagsAndLayers.hh>

namespace mikoto::scene {

    static auto SerializeComponent( const TagComponent &tag, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Name" << yaml::kValue << tag.GetTag().c_str();
        emitter << yaml::kKey << "Visibility" << yaml::kValue << tag.IsActiveSelf();
        emitter << yaml::kKey << "Static" << yaml::kValue << tag.IsStatic();

        if ( !tag.IsPickable() ) {
            emitter << yaml::kKey << "Pickable" << yaml::kValue << false;
        }

        // Untagged actors on the default layer, most of them, write neither.
        if ( !tag.GetActorTag().empty() ) {
            emitter << yaml::kKey << "Tag" << yaml::kValue << tag.GetActorTag().c_str();
        }

        if ( tag.GetLayer() != kDefaultLayer ) {
            emitter << yaml::kKey << "Layer" << yaml::kValue << tag.GetLayer();
        }

        emitter << yaml::kEndMap;
    }

    static auto SerializeComponent( const TransformComponent &transform, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        const auto &position{ transform.GetTranslation() };
        const auto &rotation{ transform.GetRotation() };
        const auto &scale{ transform.GetScale() };
        const auto &uniformScale{ transform.HasUniformScale() };

        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Position" << yaml::kValue << position;
        emitter << yaml::kKey << "Rotation" << yaml::kValue << rotation;
        emitter << yaml::kKey << "Scale" << yaml::kValue << scale;
        emitter << yaml::kKey << "Uniform Scale" << yaml::kValue << uniformScale;

        // TRS alone cannot preserve a mirrored or sheared imported/gizmo basis.
        emitter << yaml::kKey << "Local Transform" << yaml::kValue << transform.GetTransform();

        emitter << yaml::kEndMap;
    }

    auto SerializeTransform( const TransformComponent &transform ) -> yaml::Node {
        yaml::Emitter emitter{};
        SerializeComponent( transform, emitter );
        return core::YamlParser::Parse( emitter.c_str() );
    }

    static auto SerializeComponent( const GroupComponent &group, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Members" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto member: group.GetChildren() ) {
            emitter << member;
        }

        emitter << yaml::kEndSequence << yaml::kEndMap;
    }

    static auto SerializeComponent( const StreamingComponent &streaming, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Policy" << yaml::kValue << static_cast<core::i32>( streaming.GetPolicy() );
        emitter << yaml::kEndMap;
    }

    static auto SerializeComponent( const PrefabInstanceComponent &prefab, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "PrefabPath" << yaml::kValue << prefab.GetSourcePath().GetC_Str();
        emitter << yaml::kKey << "Name" << yaml::kValue << prefab.GetPrefabName().data();

        // Scene and prefab files have the short form instead ( PrefabLinks.hh ).
        if ( prefab.IsLinked() ) {
            emitter << yaml::kKey << "Linked" << yaml::kValue << true;
            emitter << yaml::kKey << "Revision" << yaml::kValue << prefab.GetRevision();
            emitter << yaml::kKey << "Actors" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &actor: prefab.GetActors() ) {
                emitter << yaml::kFlow << yaml::kBeginSequence << actor.mFile << actor.mActor << yaml::kEndSequence;
            }

            emitter << yaml::kEndSequence;
        }

        if ( !prefab.GetMissing().empty() ) {
            emitter << yaml::kKey << "Missing" << yaml::kValue << prefab.GetMissing().c_str();
        }

        emitter << yaml::kEndMap;
    }

    static auto ReadStreaming( const ComponentReader &reader ) -> ComponentInstaller {
        const auto policy{ reader.mNode["Policy"].as<core::i32>( 0 ) };

        if ( policy < 0 || policy >= static_cast<core::i32>( StreamingPolicy::eCount ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid streaming policy." );
        }

        return InstallComponent( StreamingComponent{ static_cast<StreamingPolicy>( policy ) } );
    }

    static auto ReadPrefabInstance( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        PrefabInstanceComponent prefab{ filesystem::Path{ node["PrefabPath"].as<std::string>( "" ).c_str() }, node["Name"].as<std::string>( "Prefab" ).c_str() };

        if ( const auto missing{ node["Missing"] } ) {
            prefab.SetMissing( missing.as<std::string>().c_str() );
        }
        else if ( node["Linked"].as<bool>( false ) ) {
            eastl::vector<PrefabInstanceComponent::LinkedActor> actors{};

            for ( const auto &pair: node["Actors"] ) {
                actors.push_back( { .mFile = pair[0].as<core::u64>(), .mActor = pair[1].as<core::u64>() } );
            }

            prefab.Link( node["Revision"].as<core::u32>( 0 ), eastl::move( actors ) );
        }

        return InstallComponent( prefab );
    }

    // One that isn't there keeps its id: an undo can bring it back.
    static auto ReconnectPrefabInstance( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<PrefabInstanceComponent>() ) {
            for ( auto &actor: references.mActor.GetComponent<PrefabInstanceComponent>().GetActors() ) {
                if ( const auto id{ references.mFind( actor.mActor ) }; id != 0 ) {
                    actor.mActor = id;
                }
            }
        }
    }

    // The name is World's: actors are created with it.
    static auto ReadTag( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &tag{ reader.mNode };

        return [active = tag["Visibility"].as<bool>( true ), isStatic = tag["Static"].as<bool>( false ), pickable = tag["Pickable"].as<bool>( true ),
                   actorTag = eastl::string{ tag["Tag"].as<std::string>( "" ).c_str() }, layer = tag["Layer"].as<core::u32>( kDefaultLayer )]( ComponentTarget &target ) {
            auto &component{ target.mActor.GetComponent<TagComponent>() };
            component.SetActive( active );
            component.SetStatic( isStatic );
            component.SetPickable( pickable );
            component.SetActorTag( actorTag );
            component.SetLayer( layer );
        };
    }

    static auto CopyTag( ComponentCopy &copy ) -> void {
        const auto &source{ copy.mSource.GetComponent<TagComponent>() };
        auto &result{ copy.mResult.GetComponent<TagComponent>() };
        result.SetActive( source.IsActiveSelf() );
        result.SetStatic( source.IsStatic() );
        result.SetPickable( source.IsPickable() );
        result.SetActorTag( source.GetActorTag() );
        result.SetLayer( source.GetLayer() );
    }

    static auto ReadTransform( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &transform{ reader.mNode };
        TransformComponent result{};

        if ( const auto matrix{ transform["Local Transform"] } ) {
            const auto local{ matrix.as<core::float4x4>() };

            if ( local[0][3] != 0.0f || local[1][3] != 0.0f || local[2][3] != 0.0f || local[3][3] != 1.0f ) {
                MKT_THROW_RUNTIME_ERROR( "Local transforms must be affine." );
            }

            result.SetTransform( local );

            // The matrix holds a float translation; the position keeps the double one.
            if ( const auto position{ transform["Position"] } ) {
                result.SetTranslation( position.as<core::double3>() );
            }
        }
        else {
            // Legacy files store editable fields only. Do not guess their
            // units or use the possibly stale world-transform cache.
            result.SetTranslation( ReadVector( transform["Position"] ) );
            result.SetRotation( ReadVector( transform["Rotation"] ) );
            result.SetScale( ReadVector( transform["Scale"] ) );
        }

        if ( transform["Uniform Scale"] ) {
            result.SetUniformSale( transform["Uniform Scale"].as<bool>() );
        }

        return [result]( ComponentTarget &target ) {
            target.mActor.GetComponent<TransformComponent>() = result;
        };
    }

    // A model still being created: its root carries on from the next mesh.
    static auto WriteStreamedModel( ComponentWriter &writer ) -> void {
        const auto pending{ writer.mWorld.GetModelCreationProgress( writer.mActor.GetComponent<TagComponent>().GetGuid() ) };
        writer.mOutput << yaml::kBeginMap;
        writer.mOutput << yaml::kKey << "ModelPath" << yaml::kValue << pending->mReference.GetPath().GetC_Str();
        writer.mOutput << yaml::kKey << "NextMesh" << yaml::kValue << pending->mNextMesh;
        writer.mOutput << yaml::kEndMap;
    }

    static auto ReadStreamedModel( const ComponentReader &reader ) -> ComponentInstaller {
        const filesystem::Path path{ reader.mNode["ModelPath"].as<std::string>().c_str() };

        if ( path.IsEmpty() ) {
            return {};
        }

        return [path, nextMesh = reader.mNode["NextMesh"].as<core::usize>( 0 )]( ComponentTarget &target ) {
            target.mWorld.GetActorCreation().Resume( target.mActor.GetComponent<TagComponent>().GetGuid(), asset::AssetRef<asset::Model>{ path }, nextMesh );
        };
    }

    static auto CopyStreamedModel( ComponentCopy &copy ) -> void {
        if ( const auto pending{ copy.mWorld.GetModelCreationProgress( copy.mSource.GetComponent<TagComponent>().GetGuid() ) } ) {
            copy.mWorld.GetActorCreation().Resume( copy.mResult.GetComponent<TagComponent>().GetGuid(), pending->mReference, pending->mNextMesh );
        }
    }

    auto AddCoreSerializers( ComponentSerializers &serializers ) -> void {
        // Groups are read and copied by World, with the hierarchy.
        serializers.Add( {
            .mKey = "GroupComponent",
            .mHas = &HasComponentToWrite<GroupComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<GroupComponent>(), writer.mOutput );
            },
        } );

        serializers.Add( {
            .mKey = "StreamingComponent",
            .mHas = &HasComponentToWrite<StreamingComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<StreamingComponent>(), writer.mOutput );
            },
            .mRead = &ReadStreaming,
            .mCopy = &CopyComponent<StreamingComponent>,
        } );

        serializers.Add( {
            .mKey = "PrefabInstanceComponent",
            .mHas = &HasComponentToWrite<PrefabInstanceComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<PrefabInstanceComponent>(), writer.mOutput );
            },
            .mRead = &ReadPrefabInstance,
            .mCopy = &CopyComponent<PrefabInstanceComponent>,
            .mReconnect = &ReconnectPrefabInstance,
        } );

        serializers.Add( {
            .mKey = "TagComponent",
            .mStage = ComponentStage::ePose,
            .mHas = &HasComponentToWrite<TagComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<TagComponent>(), writer.mOutput );
            },
            .mRead = &ReadTag,
            .mCopy = &CopyTag,
        } );

        serializers.Add( {
            .mKey = "TransformComponent",
            .mStage = ComponentStage::ePose,
            .mHas = &HasComponentToWrite<TransformComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<TransformComponent>(), writer.mOutput );
            },
            .mRead = &ReadTransform,
            .mCopy = []( ComponentCopy &copy ) {
                copy.mResult.GetComponent<TransformComponent>() = copy.mSource.GetComponent<TransformComponent>();
            },
        } );

        serializers.Add( {
            .mKey = "StreamedModelComponent",
            .mHas = []( const World &world, const Actor &actor ) {
                return world.GetModelCreationProgress( actor.GetComponent<TagComponent>().GetGuid() ).has_value();
            },
            .mWrite = &WriteStreamedModel,
            .mRead = &ReadStreamedModel,
            .mCopy = &CopyStreamedModel,
        } );
    }
}// namespace mikoto::scene
