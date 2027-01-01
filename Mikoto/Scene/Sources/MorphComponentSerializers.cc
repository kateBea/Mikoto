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

#include <Scene/SerializationHelpers.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>

namespace mikoto::scene {

    static auto WriteTargets( const eastl::vector<eastl::string> &targets, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kKey << "Targets" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &target: targets ) {
            emitter << target.c_str();
        }

        emitter << yaml::kEndSequence;
    }

    static auto ReadTargets( const yaml::Node &node ) -> eastl::vector<eastl::string> {
        eastl::vector<eastl::string> targets{};

        for ( const auto &target: node["Targets"] ) {
            targets.push_back( target.as<std::string>( "" ).c_str() );
        }

        return targets;
    }

    static auto SerializeComponent( const MorphTargetsComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Weights" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &weight: component.GetWeights() ) {
            emitter << yaml::kBeginMap;
            emitter << yaml::kKey << "Target" << yaml::kValue << weight.mName.c_str();
            emitter << yaml::kKey << "Weight" << yaml::kValue << weight.mValue;
            emitter << yaml::kEndMap;
        }

        emitter << yaml::kEndSequence;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeMorphTargets( const yaml::Node &node ) -> MorphTargetsComponent {
        MorphTargetsComponent component{};

        for ( const auto &weight: node["Weights"] ) {
            component.SetWeight( weight["Target"].as<std::string>( "" ).c_str(), weight["Weight"].as<core::f32>( 0.0f ) );
        }

        return component;
    }

    static auto SerializeComponent( const BlinkComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        WriteTargets( component.mTargets, emitter );
        emitter << yaml::kKey << "Interval" << yaml::kValue << component.mInterval;
        emitter << yaml::kKey << "Duration" << yaml::kValue << component.mDuration;
        emitter << yaml::kKey << "Amount" << yaml::kValue << component.mAmount;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeBlink( const yaml::Node &node ) -> BlinkComponent {
        BlinkComponent component{ .mTargets = ReadTargets( node ) };
        component.mInterval = node["Interval"].as<core::f32>( component.mInterval );
        component.mDuration = node["Duration"].as<core::f32>( component.mDuration );
        component.mAmount = node["Amount"].as<core::f32>( component.mAmount );
        component.Sanitize();
        return component;
    }

    static auto SerializeComponent( const LipSyncComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        WriteTargets( component.mTargets, emitter );
        emitter << yaml::kKey << "Source" << yaml::kValue << component.mSource;
        emitter << yaml::kKey << "Amount" << yaml::kValue << component.mAmount;
        emitter << yaml::kKey << "Smoothing" << yaml::kValue << component.mSmoothing;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeLipSync( const yaml::Node &node ) -> LipSyncComponent {
        LipSyncComponent component{ .mTargets = ReadTargets( node ) };
        component.mSource = node["Source"].as<core::u64>( component.mSource );
        component.mAmount = node["Amount"].as<core::f32>( component.mAmount );
        component.mSmoothing = node["Smoothing"].as<core::f32>( component.mSmoothing );
        component.Sanitize();
        return component;
    }

    static auto ReconnectLipSync( ActorReferences &references ) -> void {
        if ( references.mActor.HasComponent<LipSyncComponent>() ) {
            auto &source{ references.mActor.GetComponent<LipSyncComponent>().mSource };
            source = references.mFind( source );
        }
    }

    auto AddMorphSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "MorphTargetsComponent",
            .mHas = &HasComponentToWrite<MorphTargetsComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<MorphTargetsComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeMorphTargets( reader.mNode ) );
            },
            .mCopy = &CopyComponent<MorphTargetsComponent>,
        } );

        serializers.Add( {
            .mKey = "BlinkComponent",
            .mHas = &HasComponentToWrite<BlinkComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<BlinkComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeBlink( reader.mNode ) );
            },
            .mCopy = &CopyComponent<BlinkComponent>,
        } );

        serializers.Add( {
            .mKey = "LipSyncComponent",
            .mHas = &HasComponentToWrite<LipSyncComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<LipSyncComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeLipSync( reader.mNode ) );
            },
            .mCopy = &CopyComponent<LipSyncComponent>,
            .mReconnect = &ReconnectLipSync,
        } );
    }
}// namespace mikoto::scene
