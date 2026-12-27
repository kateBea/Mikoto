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

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>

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
        "SkyboxMaterialComponent",
        "PostProcessMaterialComponent",
        "PostProcessVolumeComponent",
        "AnimatorComponent",
        "SequencePlayerComponent",
        "SkinnedMeshRenderer",
        "LightComponent",
        "AudioSourceComponent",
        "VideoComponent",
        "TextureRenderComponent",
        "AudioMixerComponent",
        "AudioMixerGroupComponent",
        "AudioListenerComponent",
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
        "DecalComponent",
        "ReflectionProbeComponent",
        "ProbeVolumeComponent",
        "SmokeComponent",
        "WeatherComponent",
        "SpringArmComponent",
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
        output << YAML::BeginMap;
        output << YAML::Key << "Type" << YAML::Value << static_cast<int>( writer.mActor.GetType() );

        // Document references are remapped to fresh runtime GUIDs on load.
        output << YAML::Key << "ID" << YAML::Value << writer.mActor.GetComponent<TagComponent>().GetGuid();

        for ( const auto &serializer: ComponentSerializers::Get().GetFileOrder() ) {
            if ( serializer.mHas && serializer.mHas( writer.mWorld, writer.mActor ) ) {
                output << YAML::Key << serializer.mKey.data() << YAML::Value;
                serializer.mWrite( writer );
            }
        }

        // The hierarchy is stored by nesting, not as a component.
        output << YAML::Key << "Children" << YAML::Value << YAML::BeginSeq;
    }

    auto CloseActorRecord( YAML::Emitter &emitter ) -> void {
        emitter << YAML::EndSeq;
        emitter << YAML::EndMap;
    }
}// namespace mikoto::scene
