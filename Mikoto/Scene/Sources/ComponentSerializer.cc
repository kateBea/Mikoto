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
#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    // Records keep the order of keys they have always had, so saving a scene that did not change
    // writes the same bytes. New components follow, in the order they are registered.
    static constexpr eastl::string_view kFileOrder[]{
        "GroupComponent",
        "GroomComponent",
        "StreamingComponent",
        "PrefabInstanceComponent",
        "TagComponent",
        "TransformComponent",
        "StreamedModelComponent",
        "MeshComponent",
        "MaterialComponent",
        "SkyLightComponent",
        "PostProcessMaterialComponent",
        "PostProcessVolumeComponent",
        "AnimatorComponent",
        "SequencePlayerComponent",
        "SkinnedMeshRenderer",
        "MorphTargetsComponent",
        "BlinkComponent",
        "LipSyncComponent",
        "LightComponent",
        "AudioSourceComponent",
        "VideoComponent",
        "TextureRenderComponent",
        "AudioMixerComponent",
        "AudioMixerGroupComponent",
        "AudioListenerComponent",
        "MusicComponent",
        "EchoAreaComponent",
        "ParticleSimulatorComponent",
        "CloudInteractionComponent",
        "CloudComponent",
        "FogComponent",
        "WaterRenderComponent",
        "WaterSimulationComponent",
        "WaterInteractorComponent",
        "LandscapeComponent",
        "CameraComponent",
        "Behaviours",
        "NetworkActorComponent",
        "SpriteRendererComponent",
        "TilemapComponent",
        "ShadowCaster2DComponent",
        "DecalComponent",
        "ReflectionProbeComponent",
        "ProbeVolumeComponent",
        "SmokeComponent",
        "WeatherComponent",
        "SpringArmComponent",
        "KeepInViewComponent",
        "CameraShakeSourceComponent",
        "OutlineComponent",
        "SplineComponent",
        "RiverComponent",
        "DryAreaComponent",
        "UiDocumentComponent",
        "TextComponent",
        "CanvasComponent",
        "VehicleComponent",
        "VehicleWheelComponent",
        "BridgeSegmentComponent",
        "RigidBodyComponent",
        "BoxColliderComponent",
        "SphereColliderComponent",
        "CapsuleColliderComponent",
        "MeshColliderComponent",
        "DestructibleComponent",
        "NavigationSurfaceComponent",
        "NavigationAgentComponent",
    };

    static auto GetFilePosition( const ComponentSerializer &serializer ) -> core::usize {
        return static_cast<core::usize>( eastl::find( eastl::begin( kFileOrder ), eastl::end( kFileOrder ), serializer.mKey ) - eastl::begin( kFileOrder ) );
    }

    auto ComponentSerializers::Add( const ComponentSerializer &serializer ) -> void {
        mFileOrder.push_back( serializer );
    }

    auto ComponentSerializers::GetFileOrder() const -> eastl::span<const ComponentSerializer> {
        return mFileOrder;
    }

    auto ComponentSerializers::GetStageOrder() const -> eastl::span<const ComponentSerializer> {
        return mStageOrder;
    }

    auto ComponentSerializers::Get() -> const ComponentSerializers & {
        static const ComponentSerializers sSerializers{ [] {
            ComponentSerializers serializers{};
            AddCoreSerializers( serializers );
            AddRenderingSerializers( serializers );
            AddAnimationSerializers( serializers );
            AddMediaSerializers( serializers );
            AddEnvironmentSerializers( serializers );
            AddCameraSerializers( serializers );
            AddScriptingSerializers( serializers );
            AddUiSerializers( serializers );
            AddPhysicsSerializers( serializers );
            AddNavigationSerializers( serializers );
            AddMorphSerializers( serializers );
            serializers.Sort();
            return serializers;
        }() };

        return sSerializers;
    }

    auto ComponentSerializers::Sort() -> void {
        eastl::stable_sort( mFileOrder.begin(), mFileOrder.end(), []( const ComponentSerializer &left, const ComponentSerializer &right ) {
            return GetFilePosition( left ) < GetFilePosition( right );
        } );

        mStageOrder = mFileOrder;
        eastl::stable_sort( mStageOrder.begin(), mStageOrder.end(), []( const ComponentSerializer &left, const ComponentSerializer &right ) {
            return left.mStage < right.mStage;
        } );
    }

    auto OpenActorRecord( ComponentWriter &writer ) -> void {
        auto &output{ writer.mOutput };
        output << yaml::kBeginMap;
        output << yaml::kKey << "Type" << yaml::kValue << static_cast<int>( writer.mActor.GetType() );

        // Document references are remapped to fresh runtime GUIDs on load.
        output << yaml::kKey << "ID" << yaml::kValue << writer.mActor.GetComponent<TagComponent>().GetGuid();

        for ( const auto &serializer: ComponentSerializers::Get().GetFileOrder() ) {
            if ( serializer.mHas && serializer.mHas( writer.mWorld, writer.mActor ) ) {
                output << yaml::kKey << serializer.mKey.data() << yaml::kValue;
                serializer.mWrite( writer );
            }
        }

        // The hierarchy is stored by nesting, not as a component.
        output << yaml::kKey << "Children" << yaml::kValue << yaml::kBeginSequence;
    }

    auto CloseActorRecord( yaml::Emitter &emitter ) -> void {
        emitter << yaml::kEndSequence;
        emitter << yaml::kEndMap;
    }

    auto WriteActorRecords( yaml::Emitter &emitter, const Actor *root, const World &world, ActorMaterialTable &materials, ActorMaterialFiles &materialFiles ) -> void {
        MKT_BEGIN_PROFILER();

        if ( root == nullptr ) {
            return;
        }

        ComponentWriter writer{ .mWorld = world, .mActor = *root, .mOutput = emitter, .mMaterialFiles = materialFiles, .mMaterials = materials };
        OpenActorRecord( writer );

        for ( const auto childID: root->GetComponent<RelationComponent>().GetChildren() ) {
            WriteActorRecords( emitter, world.FindByID( childID ), world, materials, materialFiles );
        }

        CloseActorRecord( emitter );
    }
}// namespace mikoto::scene
