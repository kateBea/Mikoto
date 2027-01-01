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

    static auto SerializeComponent( const NavigationSurfaceComponent &surface, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Area" << yaml::kValue << static_cast<core::u32>( surface.mArea );
        emitter << yaml::kKey << "SizeX" << yaml::kValue << surface.mSize.x;
        emitter << yaml::kKey << "SizeY" << yaml::kValue << surface.mSize.y;
        emitter << yaml::kKey << "SizeZ" << yaml::kValue << surface.mSize.z;
        emitter << yaml::kKey << "Layers" << yaml::kValue << surface.mLayers;
        emitter << yaml::kKey << "Radius" << yaml::kValue << surface.mRadius;
        emitter << yaml::kKey << "Height" << yaml::kValue << surface.mHeight;
        emitter << yaml::kKey << "MostSlope" << yaml::kValue << surface.mMostSlope;
        emitter << yaml::kKey << "MostStep" << yaml::kValue << surface.mMostStep;
        emitter << yaml::kKey << "CellSize" << yaml::kValue << surface.mCellSize;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeSurface( const yaml::Node &node ) -> NavigationSurfaceComponent {
        NavigationSurfaceComponent surface{};
        const auto area{ node["Area"].as<core::u32>( 0 ) };
        surface.mArea = area < static_cast<core::u32>( NavigationArea::eCount ) ? static_cast<NavigationArea>( area ) : NavigationArea::eLevel;
        surface.mSize.x = node["SizeX"].as<core::f32>( surface.mSize.x );
        surface.mSize.y = node["SizeY"].as<core::f32>( surface.mSize.y );
        surface.mSize.z = node["SizeZ"].as<core::f32>( surface.mSize.z );
        surface.mLayers = node["Layers"].as<core::u32>( surface.mLayers );
        surface.mRadius = node["Radius"].as<core::f32>( surface.mRadius );
        surface.mHeight = node["Height"].as<core::f32>( surface.mHeight );
        surface.mMostSlope = node["MostSlope"].as<core::f32>( surface.mMostSlope );
        surface.mMostStep = node["MostStep"].as<core::f32>( surface.mMostStep );
        surface.mCellSize = node["CellSize"].as<core::f32>( surface.mCellSize );
        surface.Sanitize();
        return surface;
    }

    static auto SerializeComponent( const NavigationAgentComponent &agent, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Speed" << yaml::kValue << agent.mSpeed;
        emitter << yaml::kKey << "Acceleration" << yaml::kValue << agent.mAcceleration;
        emitter << yaml::kKey << "TurnSpeed" << yaml::kValue << agent.mTurnSpeed;
        emitter << yaml::kKey << "StoppingDistance" << yaml::kValue << agent.mStoppingDistance;
        emitter << yaml::kKey << "Radius" << yaml::kValue << agent.mRadius;
        emitter << yaml::kKey << "Height" << yaml::kValue << agent.mHeight;
        emitter << yaml::kKey << "Feet" << yaml::kValue << agent.mFeet;
        emitter << yaml::kKey << "AvoidsOthers" << yaml::kValue << agent.mAvoidsOthers;
        emitter << yaml::kEndMap;
    }

    static auto DeserializeAgent( const yaml::Node &node ) -> NavigationAgentComponent {
        NavigationAgentComponent agent{};
        agent.mSpeed = node["Speed"].as<core::f32>( agent.mSpeed );
        agent.mAcceleration = node["Acceleration"].as<core::f32>( agent.mAcceleration );
        agent.mTurnSpeed = node["TurnSpeed"].as<core::f32>( agent.mTurnSpeed );
        agent.mStoppingDistance = node["StoppingDistance"].as<core::f32>( agent.mStoppingDistance );
        agent.mRadius = node["Radius"].as<core::f32>( agent.mRadius );
        agent.mHeight = node["Height"].as<core::f32>( agent.mHeight );
        agent.mFeet = node["Feet"].as<core::f32>( agent.mFeet );
        agent.mAvoidsOthers = node["AvoidsOthers"].as<bool>( agent.mAvoidsOthers );
        agent.Sanitize();
        return agent;
    }

    auto AddNavigationSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "NavigationSurfaceComponent",
            .mHas = &HasComponentToWrite<NavigationSurfaceComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<NavigationSurfaceComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeSurface( reader.mNode ) );
            },
            .mCopy = &CopyComponent<NavigationSurfaceComponent>,
        } );

        serializers.Add( {
            .mKey = "NavigationAgentComponent",
            .mHas = &HasComponentToWrite<NavigationAgentComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<NavigationAgentComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeAgent( reader.mNode ) );
            },
            .mCopy = &CopyComponent<NavigationAgentComponent>,
        } );
    }
}// namespace mikoto::scene
