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

#include <cstring>
#include <string>
#include <type_traits>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Material/Utility.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    static auto SerializeComponent( const CloudInteractionComponent &component, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap
                << yaml::kKey << "Enabled" << yaml::kValue << component.IsEnabled()
                << yaml::kKey << "Shape" << yaml::kValue << core::as<core::u32>( component.GetShape() )
                << yaml::kKey << "Dimensions" << yaml::kValue << component.GetDimensions()
                << yaml::kKey << "Strength" << yaml::kValue << component.GetStrength()
                << yaml::kKey << "Feather" << yaml::kValue << component.GetFeather() << yaml::kEndMap;
    }

    template<typename T>
    static auto SerializeVolumeComponent( const T &component, yaml::Emitter &emitter, ActorMaterialFiles &materials ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Shape" << yaml::kValue << core::as<core::u32>( component.GetShape() );
        emitter << yaml::kKey << "Dimensions" << yaml::kValue << component.GetDimensions();
        emitter << yaml::kKey << "HorizonRadius" << yaml::kValue << component.GetHorizonRadius();
        emitter << yaml::kKey << "DensityMultiplier" << yaml::kValue << component.GetDensityMultiplier();
        emitter << yaml::kKey << "CastShadows" << yaml::kValue << component.IsShadowCaster();
        emitter << yaml::kKey << "ReceiveShadows" << yaml::kValue << component.IsShadowReceiver();

        if ( const auto material{ component.GetMaterial() } ) {
            emitter << yaml::kKey << "MaterialPath" << yaml::kValue << materials.Save( material ).GetC_Str();
        }

        if constexpr ( std::is_same_v<T, CloudComponent> ) {
            emitter << yaml::kKey << "BottomAltitude" << yaml::kValue << component.GetBottomAltitude();
            emitter << yaml::kKey << "LayerThickness" << yaml::kValue << component.GetLayerThickness();
            emitter << yaml::kKey << "WindDirection" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence
                    << component.GetWindDirection().x << component.GetWindDirection().y << yaml::kEndSequence;
            emitter << yaml::kKey << "WindSpeed" << yaml::kValue << component.GetWindSpeed();

            if ( !component.GetPath().empty() ) {
                emitter << yaml::kKey << "Path" << yaml::kValue << yaml::kBeginSequence;

                for ( const auto &point: component.GetPath() ) {
                    emitter << point;
                }

                emitter << yaml::kEndSequence;
                emitter << yaml::kKey << "PathWidth" << yaml::kValue << component.GetPathWidth();
            }

            const auto &lightning{ component.GetLightning() };
            emitter << yaml::kKey << "Lightning" << yaml::kValue << yaml::kBeginMap
                    << yaml::kKey << "Enabled" << yaml::kValue << lightning.mEnabled
                    << yaml::kKey << "Automatic" << yaml::kValue << lightning.mAutomatic
                    << yaml::kKey << "Position" << yaml::kValue << lightning.mPosition
                    << yaml::kKey << "Color" << yaml::kValue << lightning.mColor
                    << yaml::kKey << "Intensity" << yaml::kValue << lightning.mIntensity
                    << yaml::kKey << "Radius" << yaml::kValue << lightning.mRadius
                    << yaml::kKey << "Interval" << yaml::kValue << lightning.mInterval
                    << yaml::kKey << "Duration" << yaml::kValue << lightning.mDuration
                    << yaml::kKey << "Seed" << yaml::kValue << lightning.mSeed
                    << yaml::kKey << "BoltsEnabled" << yaml::kValue << lightning.mBoltsEnabled
                    << yaml::kKey << "BoltLength" << yaml::kValue << lightning.mBoltLength
                    << yaml::kKey << "BoltWidth" << yaml::kValue << lightning.mBoltWidth
                    << yaml::kKey << "BoltBranches" << yaml::kValue << lightning.mBoltBranches << yaml::kEndMap;
        }
        emitter << yaml::kEndMap;
    }

    template<typename T>
    static auto ReadVolumeComponent( const yaml::Node &node, ActorMaterialFiles &materials ) -> T {
        T result{};
        result.SetShape( core::as<decltype( result.GetShape() )>( node["Shape"].as<core::u32>( 0 ) ) );

        if ( node["Dimensions"] ) {
            result.SetDimensions( ReadVector( node["Dimensions"] ) );
        }

        result.SetHorizonRadius( node["HorizonRadius"].as<float>( result.GetHorizonRadius() ) );
        result.SetDensityMultiplier( node["DensityMultiplier"].as<float>( 1 ) );
        result.SetCastShadows( node["CastShadows"].as<bool>( true ) );
        result.SetReceiveShadows( node["ReceiveShadows"].as<bool>( true ) );

        if ( node["MaterialPath"] ) {
            auto material{ materials.Load( node ) };
            if ( !dynamic_cast<material::VolumeMaterial *>( material.GetPtr() ) ) {
                MKT_THROW_RUNTIME_ERROR( "Cloud and fog components require a volume material." );
            }
            result.SetMaterial( material.As<material::VolumeMaterial>() );
        }

        if constexpr ( std::is_same_v<T, CloudComponent> ) {
            result.SetBottomAltitude( node["BottomAltitude"].as<float>( result.GetBottomAltitude() ) );
            result.SetLayerThickness( node["LayerThickness"].as<float>( result.GetLayerThickness() ) );
            result.SetWindSpeed( node["WindSpeed"].as<float>( result.GetWindSpeed() ) );

            if ( const auto path{ node["Path"] }; path && path.IsSequence() ) {
                eastl::vector<core::float3> points{};

                for ( const auto &point: path ) {
                    if ( points.size() < graphics::kMaxCloudPathPoints ) {
                        points.push_back( point.as<core::float3>() );
                    }
                }

                result.SetPath( points );
                result.SetPathWidth( node["PathWidth"].as<float>( result.GetPathWidth() ) );
            }

            if ( const auto light{ node["Lightning"] } ) {
                auto settings{ result.GetLightning() };
                settings.mEnabled = light["Enabled"].as<bool>( false );
                settings.mAutomatic = light["Automatic"].as<bool>( true );
                if ( light["Position"] ) {
                    settings.mPosition = light["Position"].as<core::float3>();
                }
                if ( light["Color"] ) {
                    settings.mColor = light["Color"].as<core::float3>();
                }
                settings.mIntensity = light["Intensity"].as<float>( settings.mIntensity );
                settings.mRadius = light["Radius"].as<float>( settings.mRadius );
                settings.mInterval = light["Interval"].as<float>( settings.mInterval );
                settings.mDuration = light["Duration"].as<float>( settings.mDuration );
                settings.mSeed = light["Seed"].as<core::u32>( settings.mSeed );
                settings.mBoltsEnabled = light["BoltsEnabled"].as<bool>( settings.mBoltsEnabled );
                settings.mBoltLength = light["BoltLength"].as<float>( settings.mBoltLength );
                settings.mBoltWidth = light["BoltWidth"].as<float>( settings.mBoltWidth );
                settings.mBoltBranches = light["BoltBranches"].as<core::u32>( settings.mBoltBranches );
                result.SetLightning( settings );
            }

            if ( const auto wind{ node["WindDirection"] } ) {
                if ( !wind.IsSequence() || wind.size() != 2 ) {
                    MKT_THROW_RUNTIME_ERROR( "Cloud wind direction needs two components." );
                }
                result.SetWindDirection( { wind[0].as<float>(), wind[1].as<float>() } );
            }
        }
        return result;
    }

    static auto WriteTerrainMaps( yaml::Emitter &emitter, const graphics::TerrainMaps &maps ) -> void {
        const auto writeBytes{ [&emitter]( const char *key, const void *data, const core::usize size ) {
            emitter << yaml::kKey << key << yaml::kValue << yaml::Binary{ static_cast<const unsigned char *>( data ), size };
        } };

        if ( const auto &heights{ maps.mHeights } ) {
            const auto range{ heights->GetRange() };
            emitter << yaml::kKey << "SculptedHeightmap" << yaml::kValue << yaml::kBeginMap
                    << yaml::kKey << "Width" << yaml::kValue << heights->GetWidth()
                    << yaml::kKey << "Height" << yaml::kValue << heights->GetHeight()
                    << yaml::kKey << "Range" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << range.x << range.y << yaml::kEndSequence;
            writeBytes( "Pixels", heights->GetData().data(), heights->GetData().size() );
            emitter << yaml::kEndMap;
        }

        if ( const auto &paint{ maps.mPaint } ) {
            emitter << yaml::kKey << "PaintMap" << yaml::kValue << yaml::kBeginMap
                    << yaml::kKey << "Width" << yaml::kValue << paint->mWidth
                    << yaml::kKey << "Height" << yaml::kValue << paint->mHeight;
            writeBytes( "Weights", paint->mWeights.data(), paint->mWeights.size() * sizeof( graphics::TerrainWeights ) );
            emitter << yaml::kEndMap;
        }

        if ( const auto &holes{ maps.mHoles } ) {
            emitter << yaml::kKey << "Holes" << yaml::kValue << yaml::kBeginMap
                    << yaml::kKey << "Width" << yaml::kValue << holes->mWidth
                    << yaml::kKey << "Height" << yaml::kValue << holes->mHeight;
            writeBytes( "Bits", holes->mBits.data(), holes->mBits.size() * sizeof( core::u32 ) );
            emitter << yaml::kEndMap;
        }
    }

    static auto ReadTerrainMaps( const yaml::Node &node ) -> graphics::TerrainMaps {
        graphics::TerrainMaps maps{};
        const auto getSize{ []( const yaml::Node &map ) {
            const core::uint2 size{ map["Width"].as<core::u32>( 0 ), map["Height"].as<core::u32>( 0 ) };

            if ( glm::any( glm::lessThan( size, core::uint2{ 1 } ) ) || glm::any( glm::greaterThan( size, core::uint2{ asset::kMaxHeightmapSize } ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid terrain map dimensions." );
            }

            return size;
        } };

        if ( const auto edited{ node["SculptedHeightmap"] } ) {
            const auto size{ getSize( edited ) };
            const auto bytes{ edited["Pixels"].as<yaml::Binary>() };
            const auto range{ edited["Range"] };

            // Samples are floats when there are four bytes of each.
            const bool isFloat{ bytes.size() == core::usize{ size.x } * size.y * sizeof( core::f32 ) };
            maps.mHeights = eastl::make_shared<asset::Heightmap>( size.x, size.y, eastl::span<const core::ubyte>{ bytes.data(), bytes.size() },
                range ? core::float2{ range[0].as<float>(), range[1].as<float>() } : core::float2{ 0.0f, 1.0f },
                isFloat ? asset::HeightPrecision::e32Bit : asset::HeightPrecision::e16Bit );
        }

        if ( const auto painted{ node["PaintMap"] } ) {
            const auto size{ getSize( painted ) };
            const auto bytes{ painted["Weights"].as<yaml::Binary>() };
            const auto count{ core::usize{ size.x } * size.y };
            auto map{ eastl::make_shared<graphics::TerrainPaintMap>() };
            map->mWidth = size.x;
            map->mHeight = size.y;
            map->mWeights.resize( count );

            if ( bytes.size() == count * sizeof( core::float4 ) ) {
                // Scenes from before the eight layers have four floats.
                for ( core::usize index{}; index < count; ++index ) {
                    core::float4 weights{};
                    std::memcpy( &weights, bytes.data() + index * sizeof( weights ), sizeof( weights ) );
                    weights = glm::max( weights, core::float4{ 0.0f } );
                    const core::uint4 parts{ weights / glm::max( weights.x + weights.y + weights.z + weights.w, 1e-6f ) * 255.0f };
                    const core::u32 left{ 255 - parts.y - parts.z - parts.w };
                    map->mWeights[index] = { static_cast<core::ubyte>( left ), static_cast<core::ubyte>( parts.y ), static_cast<core::ubyte>( parts.z ), static_cast<core::ubyte>( parts.w ) };
                }
            }
            else if ( bytes.size() == count * sizeof( graphics::TerrainWeights ) ) {
                std::memcpy( map->mWeights.data(), bytes.data(), bytes.size() );
            }
            else {
                MKT_THROW_RUNTIME_ERROR( "Incomplete terrain paint map." );
            }

            maps.mPaint = map;
        }

        if ( const auto open{ node["Holes"] } ) {
            const auto size{ getSize( open ) };
            const auto bytes{ open["Bits"].as<yaml::Binary>() };
            auto map{ eastl::make_shared<graphics::TerrainHoleMap>() };
            map->mWidth = size.x;
            map->mHeight = size.y;
            map->mBits.resize( graphics::TerrainHoleMap::GetWordCount( size.x, size.y ) );

            if ( bytes.size() != map->mBits.size() * sizeof( core::u32 ) ) {
                MKT_THROW_RUNTIME_ERROR( "Incomplete terrain hole map." );
            }

            std::memcpy( map->mBits.data(), bytes.data(), bytes.size() );
            maps.mHoles = map;
        }

        return maps;
    }

    static auto WriteEditLayer( yaml::Emitter &emitter, const graphics::TerrainEditLayer &layer ) -> void {
        emitter << yaml::kBeginMap
                << yaml::kKey << "Name" << yaml::kValue << layer.mName.c_str()
                << yaml::kKey << "Kind" << yaml::kValue << static_cast<core::u32>( layer.mKind )
                << yaml::kKey << "Visible" << yaml::kValue << layer.mIsVisible
                << yaml::kKey << "Locked" << yaml::kValue << layer.mIsLocked
                << yaml::kKey << "Opacity" << yaml::kValue << layer.mOpacity;

        switch ( layer.mKind ) {
            case graphics::TerrainEditLayerKind::ePath:
                emitter << yaml::kKey << "Spline" << yaml::kValue << layer.mSpline
                        << yaml::kKey << "Width" << yaml::kValue << layer.mWidth
                        << yaml::kKey << "Falloff" << yaml::kValue << layer.mFalloff
                        << yaml::kKey << "Depth" << yaml::kValue << layer.mDepth
                        << yaml::kKey << "Paints" << yaml::kValue << layer.mPaints
                        << yaml::kKey << "PaintLayer" << yaml::kValue << layer.mPaintLayer;
                break;

            case graphics::TerrainEditLayerKind::eErosion:
                emitter << yaml::kKey << "Rain" << yaml::kValue << layer.mIsRain
                        << yaml::kKey << "Seconds" << yaml::kValue << layer.mSeconds
                        << yaml::kKey << "Angle" << yaml::kValue << layer.mSlide.mAngle
                        << yaml::kKey << "Depth" << yaml::kValue << ( layer.mIsRain ? layer.mRain.mDepth : layer.mSlide.mDepth )
                        << yaml::kKey << "Amount" << yaml::kValue << layer.mRain.mRain
                        << yaml::kKey << "Capacity" << yaml::kValue << layer.mRain.mCapacity
                        << yaml::kKey << "Softness" << yaml::kValue << layer.mRain.mSoftness;
                break;

            default:
                WriteTerrainMaps( emitter, { .mHeights = layer.mHeights, .mPaint = layer.mPaint } );
                break;
        }

        emitter << yaml::kEndMap;
    }

    static auto ReadEditLayer( const yaml::Node &node ) -> graphics::TerrainEditLayer {
        graphics::TerrainEditLayer layer{};
        layer.mName = node["Name"].as<std::string>( layer.mName.c_str() ).c_str();
        layer.mKind = static_cast<graphics::TerrainEditLayerKind>( glm::min( node["Kind"].as<core::u32>( 0 ), static_cast<core::u32>( graphics::TerrainEditLayerKind::eCount ) - 1 ) );
        layer.mIsVisible = node["Visible"].as<bool>( true );
        layer.mIsLocked = node["Locked"].as<bool>( false );
        layer.mOpacity = glm::clamp( node["Opacity"].as<float>( 1.0f ), 0.0f, 1.0f );

        if ( layer.mKind == graphics::TerrainEditLayerKind::ePath ) {
            layer.mSpline = node["Spline"].as<core::u64>( 0 );
            layer.mWidth = glm::max( node["Width"].as<float>( layer.mWidth ), 0.0f );
            layer.mFalloff = glm::max( node["Falloff"].as<float>( layer.mFalloff ), 0.0f );
            layer.mDepth = node["Depth"].as<float>( layer.mDepth );
            layer.mPaints = node["Paints"].as<bool>( false );
            layer.mPaintLayer = glm::min( node["PaintLayer"].as<core::u32>( 0 ), graphics::kTerrainSurfaceLayerCount - 1 );
            return layer;
        }

        if ( layer.mKind == graphics::TerrainEditLayerKind::eErosion ) {
            layer.mIsRain = node["Rain"].as<bool>( true );
            layer.mSeconds = glm::clamp( node["Seconds"].as<float>( layer.mSeconds ), 0.0f, 60.0f );
            layer.mSlide.mAngle = node["Angle"].as<float>( layer.mSlide.mAngle );
            layer.mRain.mDepth = node["Depth"].as<float>( layer.mRain.mDepth );
            layer.mSlide.mDepth = node["Depth"].as<float>( layer.mSlide.mDepth );
            layer.mRain.mRain = node["Amount"].as<float>( layer.mRain.mRain );
            layer.mRain.mCapacity = node["Capacity"].as<float>( layer.mRain.mCapacity );
            layer.mRain.mSoftness = node["Softness"].as<float>( layer.mRain.mSoftness );
            return layer;
        }

        const auto maps{ ReadTerrainMaps( node ) };
        layer.mHeights = maps.mHeights;
        layer.mPaint = maps.mPaint;
        return layer;
    }

    static auto ReadLandscapeColor( const yaml::Node &node, const char *key, core::float3 fallback ) -> core::float3 {
        const auto color{ node[key] };

        if ( !color ) {
            return fallback;
        }

        if ( !color.IsSequence() || color.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Terrain {} must contain three RGB values.", key ) );
        }

        return { color[0].as<float>(), color[1].as<float>(), color[2].as<float>() };
    }

    static auto SerializeComponent( const LandscapeComponent &landscape, yaml::Emitter &emitter, ActorMaterialFiles& materialFiles ) -> void {
        const auto world{ landscape.GetWorldDescription() };
        emitter << yaml::kBeginMap;
        if ( const auto material{ landscape.GetMaterial() } ) {
            emitter << yaml::kKey << "MaterialPath" << yaml::kValue << materialFiles.Save( material ).GetC_Str();
        }
        emitter << yaml::kKey << "Origin" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << world.mOrigin.x << world.mOrigin.y << yaml::kEndSequence;
        emitter << yaml::kKey << "QuadsPerSection" << yaml::kValue << world.mQuadsPerSection;
        emitter << yaml::kKey << "SectionsPerComponent" << yaml::kValue << world.mSectionsPerComponent;
        emitter << yaml::kKey << "ComponentsX" << yaml::kValue << world.mComponentsX;
        emitter << yaml::kKey << "ComponentsY" << yaml::kValue << world.mComponentsY;
        emitter << yaml::kKey << "VertexSpacing" << yaml::kValue << world.mVertexSpacing;
        emitter << yaml::kKey << "HeightScale" << yaml::kValue << world.mHeightScale;
        emitter << yaml::kKey << "BaseElevation" << yaml::kValue << world.mBaseElevation;
        emitter << yaml::kKey << "LowColor" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << world.mLowColor.x << world.mLowColor.y << world.mLowColor.z << yaml::kEndSequence;
        emitter << yaml::kKey << "MiddleColor" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << world.mMiddleColor.x << world.mMiddleColor.y << world.mMiddleColor.z << yaml::kEndSequence;
        emitter << yaml::kKey << "HighColor" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << world.mHighColor.x << world.mHighColor.y << world.mHighColor.z << yaml::kEndSequence;
        emitter << yaml::kKey << "HeightBits" << yaml::kValue << ( world.mPrecision == asset::HeightPrecision::e32Bit ? 32 : 16 );
        emitter << yaml::kKey << "ShowGrid" << yaml::kValue << landscape.IsGridVisible();
        emitter << yaml::kKey << "ShowVertices" << yaml::kValue << landscape.AreVerticesVisible();
        const auto &surface{ landscape.GetSurfaceSettings() };
        emitter << yaml::kKey << "Surface" << yaml::kValue << yaml::kBeginMap;
        emitter << yaml::kKey << "BlendWidth" << yaml::kValue << surface.mBlendWidth;
        emitter << yaml::kKey << "HeightBlendWidth" << yaml::kValue << surface.mHeightBlendWidth;
        emitter << yaml::kKey << "HeightBlend" << yaml::kValue << surface.mHeightBlendEnabled;
        emitter << yaml::kKey << "ElevationDebug" << yaml::kValue << surface.mShowElevationColors;
        emitter << yaml::kKey << "VirtualTexture" << yaml::kValue << surface.mVirtualTexture;
        emitter << yaml::kKey << "DecalLayers" << yaml::kValue << ( surface.mDecalLayers & kDecalLayersAll );
        emitter << yaml::kKey << "DecalChannels" << yaml::kValue << ( surface.mDecalChannels & kDecalChannelAll );
        emitter << yaml::kKey << "ElevationGradient" << yaml::kValue << material::SerializeColorGradient( surface.mElevationGradient );
        const auto &grass{ surface.mGrass };
        emitter << yaml::kKey << "Grass" << yaml::kValue << yaml::kBeginMap;
        emitter << yaml::kKey << "Enabled" << yaml::kValue << grass.mEnabled;
        emitter << yaml::kKey << "UseCustomMesh" << yaml::kValue << grass.mUseCustomMesh;
        emitter << yaml::kKey << "ModelPath" << yaml::kValue << grass.mMesh.GetPath().GetC_Str();
        emitter << yaml::kKey << "MeshIndex" << yaml::kValue << grass.mMeshIndex;
        emitter << yaml::kKey << "MeshWeight" << yaml::kValue << grass.mMeshWeight;
        emitter << yaml::kKey << "MeshVariants" << yaml::kValue << yaml::kBeginSequence;
        for ( const auto &variant: grass.mMeshVariants ) {
            emitter << yaml::kBeginMap
                    << yaml::kKey << "ModelPath" << yaml::kValue << variant.mMesh.GetPath().GetC_Str()
                    << yaml::kKey << "MeshIndex" << yaml::kValue << variant.mMeshIndex
                    << yaml::kKey << "Weight" << yaml::kValue << variant.mWeight
                    << yaml::kKey << "HeightScale" << yaml::kValue << variant.mHeightScale
                    << yaml::kKey << "WidthScale" << yaml::kValue << variant.mWidthScale << yaml::kEndMap;
        }
        emitter << yaml::kEndSequence;
        emitter << yaml::kKey << "OcclusionEnabled" << yaml::kValue << grass.mOcclusionEnabled;
        emitter << yaml::kKey << "ClumpStrength" << yaml::kValue << grass.mClumpStrength;
        emitter << yaml::kKey << "HeightVariation" << yaml::kValue << grass.mHeightVariation;
        emitter << yaml::kKey << "FarLodDistance" << yaml::kValue << grass.mFarLodDistance;
        emitter << yaml::kKey << "MinDensity" << yaml::kValue << grass.mMinDensity;
        emitter << yaml::kKey << "WidthCompensation" << yaml::kValue << grass.mWidthCompensation;
        emitter << yaml::kKey << "WindFrequency" << yaml::kValue << grass.mWindFrequency;
        emitter << yaml::kKey << "WindFlutter" << yaml::kValue << grass.mWindFlutter;
        emitter << yaml::kKey << "WindDistance" << yaml::kValue << grass.mWindDistance;
        emitter << yaml::kKey << "Translucency" << yaml::kValue << grass.mTranslucency;
        emitter << yaml::kKey << "TranslucencyPower" << yaml::kValue << grass.mTranslucencyPower;
        emitter << yaml::kKey << "NormalRounding" << yaml::kValue << grass.mNormalRounding;
        emitter << yaml::kKey << "DryAmount" << yaml::kValue << grass.mDryAmount;
        emitter << yaml::kKey << "ColorVariation" << yaml::kValue << grass.mColorVariation;
        emitter << yaml::kKey << "Layer" << yaml::kValue << grass.mLayer;
        emitter << yaml::kKey << "Seed" << yaml::kValue << grass.mSeed;
        emitter << yaml::kKey << "Density" << yaml::kValue << grass.mDensity;
        emitter << yaml::kKey << "Height" << yaml::kValue << grass.mHeight;
        emitter << yaml::kKey << "Width" << yaml::kValue << grass.mWidth;
        emitter << yaml::kKey << "Bend" << yaml::kValue << grass.mBend;
        emitter << yaml::kKey << "ClumpSize" << yaml::kValue << grass.mClumpSize;
        emitter << yaml::kKey << "ViewDistance" << yaml::kValue << grass.mViewDistance;
        emitter << yaml::kKey << "LodDistance" << yaml::kValue << grass.mLodDistance;
        emitter << yaml::kKey << "MaxSlope" << yaml::kValue << grass.mMaxSlope;
        emitter << yaml::kKey << "MinElevation" << yaml::kValue << grass.mMinElevation;
        emitter << yaml::kKey << "MaxElevation" << yaml::kValue << grass.mMaxElevation;
        emitter << yaml::kKey << "WindSpeed" << yaml::kValue << grass.mWindSpeed;
        emitter << yaml::kKey << "WindStrength" << yaml::kValue << grass.mWindStrength;
        emitter << yaml::kKey << "AmbientOcclusion" << yaml::kValue << grass.mAmbientOcclusion;
        emitter << yaml::kKey << "SelfShadow" << yaml::kValue << grass.mSelfShadow;
        emitter << yaml::kKey << "CastShadows" << yaml::kValue << grass.mCastShadows;
        emitter << yaml::kKey << "ContactShadows" << yaml::kValue << grass.mContactShadows;
        emitter << yaml::kKey << "ShadowDensity" << yaml::kValue << grass.mShadowDensity;
        emitter << yaml::kKey << "Roughness" << yaml::kValue << grass.mRoughness;
        emitter << yaml::kKey << "WindDirection" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << grass.mWindDirection.x << grass.mWindDirection.y << yaml::kEndSequence;
        for ( const auto &[name, color]: { std::pair{ "RootColor", grass.mRootColor }, std::pair{ "MidColor", grass.mMidColor },
                  std::pair{ "TipColor", grass.mTipColor }, std::pair{ "DryColor", grass.mDryColor } } ) {
            emitter << yaml::kKey << name << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << color.x << color.y << color.z << yaml::kEndSequence;
        }
        emitter << yaml::kEndMap;
        emitter << yaml::kKey << "Layers" << yaml::kValue << yaml::kBeginSequence;
        for ( const auto &layer: surface.mLayers ) {
            emitter << yaml::kBeginMap;
            emitter << yaml::kKey << "Name" << yaml::kValue << layer.mName.c_str();
            emitter << yaml::kKey << "Tint" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << layer.mTint.x << layer.mTint.y << layer.mTint.z << yaml::kEndSequence;
            emitter << yaml::kKey << "UVScale" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << layer.mUVScale.x << layer.mUVScale.y << yaml::kEndSequence;
            emitter << yaml::kKey << "HeightRange" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << layer.mHeightRange.x << layer.mHeightRange.y << yaml::kEndSequence;
            emitter << yaml::kKey << "Roughness" << yaml::kValue << layer.mRoughness;
            emitter << yaml::kKey << "NormalStrength" << yaml::kValue << layer.mNormalStrength;
            emitter << yaml::kKey << "SlopeInfluence" << yaml::kValue << layer.mSlopeInfluence;
            emitter << yaml::kKey << "Automatic" << yaml::kValue << layer.mIsAutomatic;
            emitter << yaml::kKey << "Relief" << yaml::kValue << layer.mRelief;
            // Nested TexturePath keys use the scene's existing relative-path walker.
            for ( const auto &[key, reference]: { std::pair{ "Albedo", layer.mAlbedo },
                      std::pair{ "Normal", layer.mNormal }, std::pair{ "Height", layer.mHeight } } ) {
                emitter << yaml::kKey << key << yaml::kValue << yaml::kBeginMap
                        << yaml::kKey << "TexturePath" << yaml::kValue << reference.GetPath().GetAbsolute().c_str() << yaml::kEndMap;
            }
            emitter << yaml::kEndMap;
        }
        emitter << yaml::kEndSequence << yaml::kEndMap;
        const graphics::TerrainMaps maps{ .mHeights = landscape.GetSculptedHeightmap(), .mPaint = landscape.GetPaintMap(), .mHoles = landscape.GetHoleMap() };
        WriteTerrainMaps( emitter, maps );

        if ( const auto &editLayers{ landscape.GetEditLayers() }; !editLayers.empty() ) {
            emitter << yaml::kKey << "BelowEditLayers" << yaml::kValue << yaml::kBeginMap;
            WriteTerrainMaps( emitter, landscape.GetMapsBelowLayers() );
            emitter << yaml::kEndMap;
            emitter << yaml::kKey << "EditLayers" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &layer: editLayers ) {
                WriteEditLayer( emitter, layer );
            }

            emitter << yaml::kEndSequence;
        }

        // TexturePath participates in the existing scene-relative asset path conversion.
        emitter << yaml::kKey << "TexturePath" << yaml::kValue << landscape.GetHeightmapReference().GetPath().GetAbsolute().c_str();

        if ( landscape.GetNoiseGeneration() ) {
            const auto noise{ landscape.GetNoiseSettings() };
            emitter << yaml::kKey << "GeneratedNoise" << yaml::kValue << yaml::kBeginMap;
            emitter << yaml::kKey << "Frequency" << yaml::kValue << noise.mFBM.mFrequency;
            emitter << yaml::kKey << "Amplitude" << yaml::kValue << noise.mFBM.mAmplitude;
            emitter << yaml::kKey << "Persistence" << yaml::kValue << noise.mFBM.mPersistence;
            emitter << yaml::kKey << "Lacunarity" << yaml::kValue << noise.mFBM.mLacunarity;
            emitter << yaml::kKey << "Octaves" << yaml::kValue << noise.mFBM.mOctaves;
            emitter << yaml::kKey << "PerlinFrequency" << yaml::kValue << noise.mPerlinFrequency;
            emitter << yaml::kKey << "PerlinAmplitude" << yaml::kValue << noise.mPerlinAmplitude;
            emitter << yaml::kKey << "PerlinBlend" << yaml::kValue << noise.mPerlinBlend;
            emitter << yaml::kKey << "Offset" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << noise.mOffset.x << noise.mOffset.y << yaml::kEndSequence;
            emitter << yaml::kEndMap;
        }

        emitter << yaml::kEndMap;
    }

    // Path layers name the actors with their splines.
    static auto ReconnectLandscape( ActorReferences &references ) -> void {
        if ( !references.mActor.HasComponent<LandscapeComponent>() ) {
            return;
        }

        auto &landscape{ references.mActor.GetComponent<LandscapeComponent>() };
        auto layers{ landscape.GetEditLayers() };

        for ( auto &layer: layers ) {
            layer.mSpline = references.mFind( layer.mSpline );
        }

        if ( !layers.empty() ) {
            landscape.SetEditLayers( eastl::move( layers ) );
        }
    }

    static auto SerializeComponent( const SplineComponent &spline, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "Closed" << yaml::kValue << spline.IsClosed();
        emitter << yaml::kKey << "Points" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &point: spline.GetPoints() ) {
            emitter << core::float4{ point.mPosition, point.mWidth };
        }

        emitter << yaml::kEndSequence << yaml::kEndMap;
    }

    static auto ReadSpline( const ComponentReader &reader ) -> ComponentInstaller {
        eastl::vector<SplinePoint> points{};

        for ( const auto node: reader.mNode["Points"] ) {
            const auto point{ node.as<core::float4>() };
            points.push_back( { .mPosition = core::float3{ point }, .mWidth = point.w } );
        }

        SplineComponent spline{};
        spline.SetPoints( eastl::move( points ) );
        spline.SetClosed( reader.mNode["Closed"].as<bool>( false ) );
        return InstallComponent( eastl::move( spline ) );
    }

    static auto SerializeComponent( const RiverComponent &river, yaml::Emitter &emitter ) -> void {
        const auto &settings{ river.GetSettings() };
        emitter << yaml::kBeginMap
                << yaml::kKey << "Width" << yaml::kValue << settings.mWidth
                << yaml::kKey << "Depth" << yaml::kValue << settings.mDepth
                << yaml::kKey << "Speed" << yaml::kValue << settings.mSpeed
                << yaml::kKey << "BankFoam" << yaml::kValue << settings.mBankFoam
                << yaml::kKey << "RapidsFoam" << yaml::kValue << settings.mRapidsFoam
                << yaml::kKey << "JoinLength" << yaml::kValue << settings.mJoinLength
                << yaml::kKey << "FlowPath" << yaml::kValue << river.GetFlowPath().GetC_Str()
                << yaml::kEndMap;
    }

    static auto ReadRiver( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        const RiverSettings defaults{};
        RiverComponent river{};
        river.SetSettings( {
            .mWidth = node["Width"].as<float>( defaults.mWidth ),
            .mDepth = node["Depth"].as<float>( defaults.mDepth ),
            .mSpeed = node["Speed"].as<float>( defaults.mSpeed ),
            .mBankFoam = node["BankFoam"].as<float>( defaults.mBankFoam ),
            .mRapidsFoam = node["RapidsFoam"].as<float>( defaults.mRapidsFoam ),
            .mJoinLength = node["JoinLength"].as<float>( defaults.mJoinLength ),
        } );
        river.SetFlow( filesystem::Path{ node["FlowPath"].as<std::string>( "" ).c_str() } );
        return InstallComponent( eastl::move( river ) );
    }

    static auto SerializeComponent( const DryAreaComponent &area, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap
                << yaml::kKey << "Shape" << yaml::kValue << static_cast<core::u32>( area.mShape )
                << yaml::kKey << "HalfExtents" << yaml::kValue << area.mHalfExtents
                << yaml::kKey << "Margin" << yaml::kValue << area.mMargin
                << yaml::kKey << "Enabled" << yaml::kValue << area.mEnabled
                << yaml::kEndMap;
    }

    static auto ReadDryArea( const ComponentReader &reader ) -> ComponentInstaller {
        const auto &node{ reader.mNode };
        DryAreaComponent area{};
        area.mShape = static_cast<DryAreaShape>( glm::min( node["Shape"].as<core::u32>( 0 ), static_cast<core::u32>( DryAreaShape::eCount ) - 1 ) );
        area.mHalfExtents = glm::max( node["HalfExtents"].as<core::float3>( area.mHalfExtents ), core::float3{ .01f } );
        area.mMargin = glm::clamp( node["Margin"].as<float>( area.mMargin ), 0.0f, 10.0f );
        area.mEnabled = node["Enabled"].as<bool>( true );
        return InstallComponent( eastl::move( area ) );
    }

    static auto SerializeComponent( const WaterRenderComponent &water, yaml::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        const auto size{ water.GetPlaneDimensions() }, resolution{ water.GetPlaneResolution() };
        const auto debugColor{ water.GetDebugPreviewColor() };
        const auto &appearance{ water.GetAppearance() };
        emitter << yaml::kBeginMap
                << yaml::kKey << "Shape" << yaml::kValue << static_cast<core::u32>( water.GetShape() )
                << yaml::kKey << "Dimensions" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << size.x << size.y << yaml::kEndSequence
                << yaml::kKey << "Resolution" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << resolution.x << resolution.y << yaml::kEndSequence
                << yaml::kKey << "ShowGrid" << yaml::kValue << water.IsGridVisible()
                << yaml::kKey << "ShowVertices" << yaml::kValue << water.AreVerticesVisible()
                << yaml::kKey << "DebugPreviewColor" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << debugColor.x << debugColor.y << debugColor.z << yaml::kEndSequence
                << yaml::kKey << "FoamTexture" << yaml::kValue << yaml::kBeginMap
                << yaml::kKey << "TexturePath" << yaml::kValue << water.GetFoamTexture().GetRef().GetPath().GetC_Str() << yaml::kEndMap
                << yaml::kKey << "DetailNormal" << yaml::kValue << yaml::kBeginMap
                << yaml::kKey << "TexturePath" << yaml::kValue << water.GetDetailNormalTexture().GetRef().GetPath().GetC_Str() << yaml::kEndMap
                << yaml::kKey << "FoamAmount" << yaml::kValue << water.GetFoamAmount()
                << yaml::kKey << "Appearance" << yaml::kValue << yaml::kBeginMap
                << yaml::kKey << "InfiniteOcean" << yaml::kValue << appearance.mInfiniteOcean
                << yaml::kKey << "AdaptiveGeometry" << yaml::kValue << appearance.mAdaptiveGeometry
                << yaml::kKey << "QuadtreeGeometry" << yaml::kValue << appearance.mQuadtreeGeometry
                << yaml::kKey << "GeometryFocusRadius" << yaml::kValue << appearance.mGeometryFocusRadius
                << yaml::kKey << "DepthBasedRefraction" << yaml::kValue << appearance.mDepthBasedRefractionEnabled
                << yaml::kKey << "ScreenSpaceReflections" << yaml::kValue << appearance.mScreenSpaceReflectionsEnabled
                << yaml::kKey << "ScreenSpaceRefraction" << yaml::kValue << appearance.mScreenSpaceRefractionEnabled
                << yaml::kKey << "ScreenTraceDistance" << yaml::kValue << appearance.mScreenTraceDistance
                << yaml::kKey << "ScreenTraceThickness" << yaml::kValue << appearance.mScreenTraceThickness
                << yaml::kKey << "ShoreFoam" << yaml::kValue << appearance.mShoreFoamEnabled
                << yaml::kKey << "UnderwaterScattering" << yaml::kValue << appearance.mUnderwaterScatteringEnabled
                << yaml::kKey << "Caustics" << yaml::kValue << appearance.mCausticsEnabled
                << yaml::kKey << "ShoreFoamDepth" << yaml::kValue << appearance.mShoreFoamDepth
                << yaml::kKey << "ShoreFoamAmount" << yaml::kValue << appearance.mShoreFoamAmount
                << yaml::kKey << "FoamSpread" << yaml::kValue << appearance.mFoamSpread
                << yaml::kKey << "FoamWaveAdvection" << yaml::kValue << appearance.mFoamWaveAdvection
                << yaml::kKey << "Interactions" << yaml::kValue << appearance.mInteractionsEnabled
                << yaml::kKey << "RippleSpeed" << yaml::kValue << appearance.mRippleSpeed
                << yaml::kKey << "RippleDamping" << yaml::kValue << appearance.mRippleDamping
                << yaml::kKey << "DistantReflectionFiltering" << yaml::kValue << appearance.mDistantReflectionFiltering
                << yaml::kKey << "FoamTextureTiling" << yaml::kValue << appearance.mFoamTextureTiling
                << yaml::kKey << "FoamTextureStrength" << yaml::kValue << appearance.mFoamTextureStrength
                << yaml::kKey << "FoamTextureContrast" << yaml::kValue << appearance.mFoamTextureContrast
                << yaml::kKey << "DetailNormalTiling" << yaml::kValue << appearance.mDetailNormalTiling
                << yaml::kKey << "DetailNormalStrength" << yaml::kValue << appearance.mDetailNormalStrength
                << yaml::kKey << "TextureScrollX" << yaml::kValue << appearance.mTextureScroll.x
                << yaml::kKey << "TextureScrollY" << yaml::kValue << appearance.mTextureScroll.y
                << yaml::kKey << "FoamLifetime" << yaml::kValue << appearance.mFoamLifetime
                << yaml::kKey << "WaveDepth" << yaml::kValue << appearance.mWaveDepth
                << yaml::kKey << "ShoreWaveSpeed" << yaml::kValue << appearance.mShoreWaveSpeed
                << yaml::kKey << "Scattering" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << appearance.mScattering.x << appearance.mScattering.y << appearance.mScattering.z << yaml::kEndSequence
                << yaml::kKey << "Anisotropy" << yaml::kValue << appearance.mAnisotropy
                << yaml::kKey << "MaximumDepth" << yaml::kValue << appearance.mMaximumDepth
                << yaml::kKey << "CausticsStrength" << yaml::kValue << appearance.mCausticsStrength
                << yaml::kKey << "CausticsScale" << yaml::kValue << appearance.mCausticsScale
                << yaml::kKey << "CausticsDepth" << yaml::kValue << appearance.mCausticsDepth
                << yaml::kKey << "WaveCaustics" << yaml::kValue << appearance.mWaveCausticsEnabled
                << yaml::kKey << "CrestLight" << yaml::kValue << appearance.mCrestLight
                << yaml::kKey << "UnderwaterBlend" << yaml::kValue << appearance.mUnderwaterBlend
                << yaml::kEndMap
                << yaml::kKey << "MaterialPath" << yaml::kValue << materialFiles.Save( water.GetMaterial() ).GetC_Str() << yaml::kEndMap;
    }

    static auto SerializeComponent( const WaterInteractorComponent &interaction, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap
            << yaml::kKey << "Enabled" << yaml::kValue << interaction.mEnabled
            << yaml::kKey << "Radius" << yaml::kValue << interaction.mRadius
            << yaml::kKey << "Strength" << yaml::kValue << interaction.mStrength
            << yaml::kKey << "FoamAmount" << yaml::kValue << interaction.mFoamAmount
            << yaml::kKey << "Offset" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence
            << interaction.mOffset.x << interaction.mOffset.y << interaction.mOffset.z << yaml::kEndSequence
            << yaml::kEndMap;
    }

    static auto SerializeComponent( const WaterSimulationComponent &water, yaml::Emitter &emitter ) -> void {
        const auto &fft{ water.GetFftSettings() };

        emitter << yaml::kBeginMap
                << yaml::kKey << "Type" << yaml::kValue << static_cast<core::u32>( water.GetType() )
                << yaml::kKey << "TimeScale" << yaml::kValue << water.GetTimeScale()
                << yaml::kKey << "Steepness" << yaml::kValue << water.GetSteepness()
                << yaml::kKey << "FFT" << yaml::kValue << yaml::kBeginMap
                << yaml::kKey << "PatchLength" << yaml::kValue << fft.mPatchLength
                << yaml::kKey << "WindSpeed" << yaml::kValue << fft.mWindSpeed
                << yaml::kKey << "WindDirection" << yaml::kValue << fft.mWindDirection
                << yaml::kKey << "Amplitude" << yaml::kValue << fft.mAmplitude
                << yaml::kKey << "Choppiness" << yaml::kValue << fft.mChoppiness
                << yaml::kKey << "Seed" << yaml::kValue << fft.mSeed
                << yaml::kKey << "Spectrum" << yaml::kValue << static_cast<core::u32>( fft.mSpectrum )
                << yaml::kKey << "CascadeCount" << yaml::kValue << fft.mCascadeCount
                << yaml::kKey << "WindFetch" << yaml::kValue << fft.mWindFetch
                << yaml::kKey << "PeakEnhancement" << yaml::kValue << fft.mPeakEnhancement
                << yaml::kKey << "DirectionalSpread" << yaml::kValue << fft.mDirectionalSpread
                << yaml::kKey << "WaterDepth" << yaml::kValue << fft.mWaterDepth
                << yaml::kKey << "SwellHeight" << yaml::kValue << fft.mSwellHeight
                << yaml::kKey << "SwellPeriod" << yaml::kValue << fft.mSwellPeriod
                << yaml::kKey << "SwellDirection" << yaml::kValue << fft.mSwellDirection
                << yaml::kKey << "Spreading" << yaml::kValue << static_cast<core::u32>( fft.mSpreading )
                << yaml::kKey << "SwellElongation" << yaml::kValue << fft.mSwellElongation
                << yaml::kKey << "FoamThreshold" << yaml::kValue << fft.mFoamThreshold
                << yaml::kKey << "FoamGrowth" << yaml::kValue << fft.mFoamGrowth
                << yaml::kKey << "FoamDecay" << yaml::kValue << fft.mFoamDecay
                << yaml::kKey << "Spray" << yaml::kValue << fft.mSpray
                << yaml::kKey << "UseWorldWind" << yaml::kValue << fft.mUseWorldWind << yaml::kEndMap
                << yaml::kKey << "Waves" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &wave: water.GetWaves() ) {
            emitter << yaml::kBeginMap
                    << yaml::kKey << "Direction" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << wave.mDirection.x << wave.mDirection.y << yaml::kEndSequence
                    << yaml::kKey << "Amplitude" << yaml::kValue << wave.mAmplitude
                    << yaml::kKey << "Wavelength" << yaml::kValue << wave.mWavelength
                    << yaml::kKey << "Speed" << yaml::kValue << wave.mSpeed
                    << yaml::kKey << "PhaseOffset" << yaml::kValue << wave.mPhaseOffset << yaml::kEndMap;
        }

        emitter << yaml::kEndSequence << yaml::kEndMap;
    }

    static auto ReadCloudInteraction( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &interaction{ reader.mNode };
        CloudInteractionComponent result{};
        result.SetEnabled( interaction["Enabled"].as<bool>( true ) );
        result.SetShape( core::as<graphics::CloudInteractionShape>( interaction["Shape"].as<core::u32>( 0 ) ) );
        if ( interaction["Dimensions"] ) {
            result.SetDimensions( interaction["Dimensions"].as<core::float3>() );
        }
        result.SetStrength( interaction["Strength"].as<float>( 1 ) );
        result.SetFeather( interaction["Feather"].as<float>( .2f ) );

        return InstallComponent( result );
    }

    static auto ReadLandscape( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &node{ reader.mNode };
        auto &materialFiles{ reader.mMaterialFiles };
        graphics::WorldDescription world{};

        if ( const auto origin{ node["Origin"] } ) {
            world.mOrigin = { origin[0].as<float>(), origin[1].as<float>() };
        }

        world.mQuadsPerSection = node["QuadsPerSection"].as<core::u32>( world.mQuadsPerSection );
        world.mSectionsPerComponent = node["SectionsPerComponent"].as<core::u32>( world.mSectionsPerComponent );
        world.mComponentsX = node["ComponentsX"].as<core::u32>( world.mComponentsX );
        world.mComponentsY = node["ComponentsY"].as<core::u32>( world.mComponentsY );
        world.mVertexSpacing = node["VertexSpacing"].as<float>( world.mVertexSpacing );
        world.mHeightScale = node["HeightScale"].as<float>( world.mHeightScale );
        world.mBaseElevation = node["BaseElevation"].as<float>( world.mBaseElevation );
        world.mLowColor = ReadLandscapeColor( node, "LowColor", world.mLowColor );
        world.mMiddleColor = ReadLandscapeColor( node, "MiddleColor", world.mMiddleColor );
        world.mHighColor = ReadLandscapeColor( node, "HighColor", world.mHighColor );
        world.mPrecision = node["HeightBits"].as<core::u32>( 16 ) == 32 ? asset::HeightPrecision::e32Bit : asset::HeightPrecision::e16Bit;

        if ( !graphics::IsTerrainDescriptionValid( world ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid terrain dimensions or grid exceeds 4,194,304 vertices." );
        }

        LandscapeComponent landscape{};
        if ( node["MaterialPath"] ) {
            landscape.SetMaterial( materialFiles.Load( node ).As<material::TerrainMaterial>() );
        }
        landscape.SetComponentCount( 1, 1 );
        landscape.SetTerrainSection( world.mQuadsPerSection );
        landscape.SetSectionsPerComponent( world.mSectionsPerComponent );
        landscape.SetComponentCount( world.mComponentsX, world.mComponentsY );
        landscape.SetOrigin( world.mOrigin );
        landscape.SetVertexSpacing( world.mVertexSpacing );
        landscape.SetHeightScale( world.mHeightScale );
        landscape.SetBaseElevation( world.mBaseElevation );
        landscape.SetLowColor( world.mLowColor );
        landscape.SetMiddleColor( world.mMiddleColor );
        landscape.SetHighColor( world.mHighColor );
        landscape.SetHeightPrecision( world.mPrecision );
        landscape.SetShowGrid( node["ShowGrid"].as<bool>( false ) );
        landscape.SetShowVertices( node["ShowVertices"].as<bool>( false ) );

        if ( const auto generated{ node["GeneratedNoise"] } ) {
            graphics::TerrainNoiseSettings noise{};
            noise.mFBM.mFrequency = generated["Frequency"].as<float>( noise.mFBM.mFrequency );
            noise.mFBM.mAmplitude = generated["Amplitude"].as<float>( noise.mFBM.mAmplitude );
            noise.mFBM.mPersistence = generated["Persistence"].as<float>( noise.mFBM.mPersistence );
            noise.mFBM.mLacunarity = generated["Lacunarity"].as<float>( noise.mFBM.mLacunarity );
            noise.mFBM.mOctaves = generated["Octaves"].as<core::u32>( noise.mFBM.mOctaves );
            noise.mPerlinFrequency = generated["PerlinFrequency"].as<float>( noise.mPerlinFrequency );
            noise.mPerlinAmplitude = generated["PerlinAmplitude"].as<float>( noise.mPerlinAmplitude );
            noise.mPerlinBlend = generated["PerlinBlend"].as<float>( noise.mPerlinBlend );

            if ( const auto offset{ generated["Offset"] }; offset && offset.IsSequence() && offset.size() == 2 ) {
                noise.mOffset = { offset[0].as<float>(), offset[1].as<float>() };
            }

            if ( !noise.IsValid() ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid terrain noise parameters." );
            }

            landscape.SetGeneratedNoise( noise );
        }
        else if ( const auto path{ node["TexturePath"].as<std::string>( "" ) }; !path.empty() ) {
            // Keep an unavailable source editable instead of preventing scene loading.
            landscape.SetHeightmap( asset::AssetRef<asset::Texture>{ filesystem::Path{ path.c_str() } } );
        }
        if ( const auto source{ node["Surface"] }; source && source.IsMap() ) {
            auto surface{ landscape.GetSurfaceSettings() };
            surface.mBlendWidth = glm::clamp( source["BlendWidth"].as<float>( .1f ), .001f, 1.0f );
            surface.mHeightBlendWidth = glm::clamp( source["HeightBlendWidth"].as<float>( .2f ), .001f, 1.0f );
            surface.mHeightBlendEnabled = source["HeightBlend"].as<bool>( true );
            surface.mShowElevationColors = source["ElevationDebug"].as<bool>( false );
            surface.mVirtualTexture = source["VirtualTexture"].as<bool>( false );
            surface.mDecalLayers = source["DecalLayers"].as<core::u32>( kDecalLayersAll ) & kDecalLayersAll;
            surface.mDecalChannels = source["DecalChannels"].as<core::u32>( kDecalChannelAll ) & kDecalChannelAll;
            if ( source["ElevationGradient"] ) {
                surface.mElevationGradient = material::DeserializeColorGradient( source["ElevationGradient"] );
            }
            if ( const auto layers{ source["Layers"] }; layers && layers.IsSequence() ) {
                for ( core::u32 index{}; index < glm::min<core::u32>( core::as<core::u32>( layers.size() ), graphics::kTerrainSurfaceLayerCount ); ++index ) {
                    const auto layer{ layers[index] };
                    auto &target{ surface.mLayers[index] };
                    target.mName = layer["Name"].as<std::string>( target.mName.c_str() ).c_str();
                    target.mTint = ReadLandscapeColor( layer, "Tint", target.mTint );
                    if ( const auto scale{ layer["UVScale"] }; scale && scale.IsSequence() && scale.size() == 2 ) {
                        target.mUVScale = glm::clamp( core::float2{ scale[0].as<float>(), scale[1].as<float>() }, core::float2{ .00001f }, core::float2{ 100 } );
                    }
                    if ( const auto range{ layer["HeightRange"] }; range && range.IsSequence() && range.size() == 2 ) {
                        target.mHeightRange = { range[0].as<float>(), range[1].as<float>() };
                    }
                    target.mRoughness = glm::clamp( layer["Roughness"].as<float>( .8f ), .04f, 1.0f );
                    target.mNormalStrength = glm::clamp( layer["NormalStrength"].as<float>( 1 ), 0.0f, 4.0f );
                    target.mSlopeInfluence = glm::clamp( layer["SlopeInfluence"].as<float>( 0 ), 0.0f, 1.0f );
                    target.mIsAutomatic = layer["Automatic"].as<bool>( true );
                    target.mRelief = glm::clamp( layer["Relief"].as<core::f32>( 0.0f ), 0.0f, graphics::kLargestTerrainRelief );
                    const auto texture{ [&]( core::cstr key ) {
                        const auto value{ layer[key] };
                        return asset::AssetRef<asset::Texture>{ filesystem::Path{ value ? value["TexturePath"].as<std::string>( "" ).c_str() : "" } };
                    } };
                    target.mAlbedo = texture( "Albedo" );
                    target.mNormal = texture( "Normal" );
                    target.mHeight = texture( "Height" );
                }
            }
            if ( const auto value{ source["Grass"] }; value && value.IsMap() ) {
                auto &grass{ surface.mGrass };
                grass.mEnabled = value["Enabled"].as<bool>( false );
                grass.mLayer = glm::min( value["Layer"].as<core::u32>( 1 ), graphics::kTerrainSurfaceLayerCount - 1 );
                grass.mSeed = value["Seed"].as<core::u32>( 721 );
                grass.mDensity = glm::clamp( value["Density"].as<float>( grass.mDensity ), .1f, 100.0f );
                grass.mHeight = glm::clamp( value["Height"].as<float>( grass.mHeight ), .05f, 4.0f );
                grass.mWidth = glm::clamp( value["Width"].as<float>( grass.mWidth ), .002f, .3f );
                grass.mBend = glm::clamp( value["Bend"].as<float>( grass.mBend ), 0.0f, 1.5f );
                grass.mClumpSize = glm::clamp( value["ClumpSize"].as<float>( grass.mClumpSize ), .2f, 20.0f );
                grass.mViewDistance = glm::clamp( value["ViewDistance"].as<float>( grass.mViewDistance ), 5.0f, graphics::kMaxGrassViewDistance );
                grass.mLodDistance = glm::clamp( value["LodDistance"].as<float>( grass.mLodDistance ), 1.0f, grass.mViewDistance );
                grass.mMaxSlope = glm::clamp( value["MaxSlope"].as<float>( grass.mMaxSlope ), 0.0f, 80.0f );
                grass.mMinElevation = glm::clamp( value["MinElevation"].as<float>( grass.mMinElevation ), -10000.0f, 10000.0f );
                grass.mMaxElevation = glm::clamp( value["MaxElevation"].as<float>( grass.mMaxElevation ), -10000.0f, 10000.0f );
                grass.mWindSpeed = glm::clamp( value["WindSpeed"].as<float>( grass.mWindSpeed ), 0.0f, 30.0f );
                grass.mWindStrength = glm::clamp( value["WindStrength"].as<float>( grass.mWindStrength ), 0.0f, 1.5f );
                grass.mAmbientOcclusion = glm::clamp( value["AmbientOcclusion"].as<float>( grass.mAmbientOcclusion ), 0.0f, 1.0f );
                grass.mSelfShadow = glm::clamp( value["SelfShadow"].as<float>( grass.mSelfShadow ), 0.0f, 1.0f );
                grass.mCastShadows = value["CastShadows"].as<bool>( grass.mCastShadows );
                grass.mContactShadows = value["ContactShadows"].as<bool>( grass.mContactShadows );
                grass.mShadowDensity = glm::clamp( value["ShadowDensity"].as<float>( grass.mShadowDensity ), 0.0f, 2.0f );
                grass.mRoughness = glm::clamp( value["Roughness"].as<float>( grass.mRoughness ), .25f, 1.0f );
                if ( const auto direction{ value["WindDirection"] }; direction && direction.IsSequence() && direction.size() == 2 ) {
                    grass.mWindDirection = { direction[0].as<float>(), direction[1].as<float>() };
                }
                grass.mRootColor = ReadLandscapeColor( value, "RootColor", grass.mRootColor );
                grass.mTipColor = ReadLandscapeColor( value, "TipColor", grass.mTipColor );
                grass.mUseCustomMesh = value["UseCustomMesh"].as<bool>( false );
                grass.mMesh = asset::AssetRef<asset::Model>{ filesystem::Path{ value["ModelPath"].as<std::string>( "" ).c_str() } };
                grass.mMeshIndex = value["MeshIndex"].as<core::u32>( 0 );
                grass.mMeshWeight = glm::clamp( value["MeshWeight"].as<float>( 1 ), 0.0f, 10.0f );
                if ( const auto variants{ value["MeshVariants"] }; variants && variants.IsSequence() ) {
                    for ( core::usize i{}; i < glm::min<core::usize>( variants.size(), 7 ); ++i ) {
                        const auto variant{ variants[i] };
                        if ( variant.IsMap() ) {
                            grass.mMeshVariants.push_back( { asset::AssetRef<asset::Model>{ filesystem::Path{ variant["ModelPath"].as<std::string>( "" ).c_str() } },
                                variant["MeshIndex"].as<core::u32>( 0 ),
                                glm::clamp( variant["Weight"].as<float>( 1 ), 0.0f, 10.0f ),
                                glm::clamp( variant["HeightScale"].as<float>( 1 ), .1f, 4.0f ),
                                glm::clamp( variant["WidthScale"].as<float>( 1 ), .1f, 4.0f ) } );
                        }
                    }
                }
                grass.mOcclusionEnabled = value["OcclusionEnabled"].as<bool>( true );
                grass.mMidColor = ReadLandscapeColor( value, "MidColor", grass.mMidColor );
                grass.mDryColor = ReadLandscapeColor( value, "DryColor", grass.mDryColor );
                grass.mClumpStrength = glm::clamp( value["ClumpStrength"].as<float>( grass.mClumpStrength ), 0.0f, 4.0f );
                grass.mHeightVariation = glm::clamp( value["HeightVariation"].as<float>( grass.mHeightVariation ), 0.0f, 1.0f );
                grass.mFarLodDistance = glm::clamp( value["FarLodDistance"].as<float>( grass.mFarLodDistance ), grass.mLodDistance, grass.mViewDistance );
                grass.mMinDensity = glm::clamp( value["MinDensity"].as<float>( grass.mMinDensity ), .01f, 1.0f );
                grass.mWidthCompensation = glm::clamp( value["WidthCompensation"].as<float>( grass.mWidthCompensation ), 0.0f, 1.0f );
                grass.mWindFrequency = glm::clamp( value["WindFrequency"].as<float>( grass.mWindFrequency ), .001f, 1.0f );
                grass.mWindFlutter = glm::clamp( value["WindFlutter"].as<float>( grass.mWindFlutter ), 0.0f, 1.0f );
                grass.mWindDistance = glm::clamp( value["WindDistance"].as<float>( grass.mWindDistance ), 1.0f, graphics::kMaxGrassViewDistance );
                grass.mTranslucency = glm::clamp( value["Translucency"].as<float>( grass.mTranslucency ), 0.0f, 1.0f );
                grass.mTranslucencyPower = glm::clamp( value["TranslucencyPower"].as<float>( grass.mTranslucencyPower ), 1.0f, 8.0f );
                grass.mNormalRounding = glm::clamp( value["NormalRounding"].as<float>( grass.mNormalRounding ), 0.0f, .5f );
                grass.mDryAmount = glm::clamp( value["DryAmount"].as<float>( grass.mDryAmount ), 0.0f, 1.0f );
                grass.mColorVariation = glm::clamp( value["ColorVariation"].as<float>( grass.mColorVariation ), 0.0f, 1.0f );
            }
            landscape.SetSurfaceSettings( surface );
        }
        auto maps{ ReadTerrainMaps( node ) };
        eastl::vector<graphics::TerrainEditLayer> editLayers{};

        for ( const auto layer: node["EditLayers"] ) {
            editLayers.push_back( ReadEditLayer( layer ) );
        }

        if ( maps.mHeights || maps.mPaint || maps.mHoles ) {
            landscape.SetMaps( maps );
        }

        if ( !editLayers.empty() ) {
            landscape.SetEditLayers( eastl::move( editLayers ) );
            landscape.SetMapsBelowLayers( ReadTerrainMaps( node["BelowEditLayers"] ) );
        }

        return InstallComponent( landscape );
    }

    static auto ReadWater( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &node{ reader.mNode };
        auto &materialFiles{ reader.mMaterialFiles };
        WaterRenderComponent water{};
        const auto shape{ node["Shape"].as<core::u32>( 0 ) };

        if ( shape > static_cast<core::u32>( WaterShape::eRiver ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid water shape." );
        }

        water.SetShape( static_cast<WaterShape>( shape ) );

        if ( const auto size{ node["Dimensions"] } ) {
            water.SetPlaneDimensions( { size[0].as<float>(), size[1].as<float>() } );
        }

        if ( const auto resolution{ node["Resolution"] } ) {
            water.SetPlaneResolution( { resolution[0].as<float>(), resolution[1].as<float>() } );
        }

        water.SetShowGrid( node["ShowGrid"].as<bool>( true ) );
        water.SetShowVertices( node["ShowVertices"].as<bool>( true ) );
        water.SetDebugPreviewColor( node["DebugPreviewColor"].as<core::float3>( water.GetDebugPreviewColor() ) );
        // Existing scenes retain their original foam-free appearance.
        water.SetFoamAmount( node["FoamAmount"].as<float>( 0.0f ) );

        if ( const auto image{ node["FoamTexture"] } ) {
            water.SetFoamTexture( asset::AssetRef<asset::Texture>{ filesystem::Path{ image["TexturePath"].as<std::string>( "" ).c_str() } } );
        }
        if ( const auto image{ node["DetailNormal"] } ) {
            water.SetDetailNormalTexture( asset::AssetRef<asset::Texture>{ filesystem::Path{ image["TexturePath"].as<std::string>( "" ).c_str() } } );
        }
        auto appearance{ water.GetAppearance() };

        // Older scenes retain their authored thickness and foam-free coast.
        if ( const auto properties{ node["Appearance"] } ) {
            appearance.mInfiniteOcean = properties["InfiniteOcean"].as<bool>( false );
            appearance.mAdaptiveGeometry = properties["AdaptiveGeometry"].as<bool>( appearance.mAdaptiveGeometry );
            appearance.mQuadtreeGeometry = properties["QuadtreeGeometry"].as<bool>( appearance.mQuadtreeGeometry );
            appearance.mGeometryFocusRadius = properties["GeometryFocusRadius"].as<core::f32>( appearance.mGeometryFocusRadius );
            appearance.mDepthBasedRefractionEnabled = properties["DepthBasedRefraction"].as<bool>( appearance.mDepthBasedRefractionEnabled );
            appearance.mScreenSpaceReflectionsEnabled = properties["ScreenSpaceReflections"].as<bool>( appearance.mScreenSpaceReflectionsEnabled );
            appearance.mScreenSpaceRefractionEnabled = properties["ScreenSpaceRefraction"].as<bool>( appearance.mScreenSpaceRefractionEnabled );
            appearance.mScreenTraceDistance = properties["ScreenTraceDistance"].as<core::f32>( appearance.mScreenTraceDistance );
            appearance.mScreenTraceThickness = properties["ScreenTraceThickness"].as<core::f32>( appearance.mScreenTraceThickness );
            appearance.mShoreFoamEnabled = properties["ShoreFoam"].as<bool>( appearance.mShoreFoamEnabled );
            appearance.mUnderwaterScatteringEnabled = properties["UnderwaterScattering"].as<bool>( appearance.mUnderwaterScatteringEnabled );
            appearance.mCausticsEnabled = properties["Caustics"].as<bool>( appearance.mCausticsEnabled );
            appearance.mShoreFoamDepth = properties["ShoreFoamDepth"].as<core::f32>( appearance.mShoreFoamDepth );
            appearance.mShoreFoamAmount = properties["ShoreFoamAmount"].as<core::f32>( appearance.mShoreFoamAmount );
            appearance.mFoamSpread = properties["FoamSpread"].as<core::f32>( appearance.mFoamSpread );
            appearance.mFoamWaveAdvection = properties["FoamWaveAdvection"].as<core::f32>( appearance.mFoamWaveAdvection );
            appearance.mInteractionsEnabled = properties["Interactions"].as<bool>( appearance.mInteractionsEnabled );
            appearance.mRippleSpeed = properties["RippleSpeed"].as<core::f32>( appearance.mRippleSpeed );
            appearance.mRippleDamping = properties["RippleDamping"].as<core::f32>( appearance.mRippleDamping );
            appearance.mDistantReflectionFiltering = properties["DistantReflectionFiltering"].as<bool>( appearance.mDistantReflectionFiltering );
            appearance.mFoamTextureTiling = properties["FoamTextureTiling"].as<core::f32>( appearance.mFoamTextureTiling );
            appearance.mFoamTextureStrength = properties["FoamTextureStrength"].as<core::f32>( appearance.mFoamTextureStrength );
            appearance.mFoamTextureContrast = properties["FoamTextureContrast"].as<core::f32>( appearance.mFoamTextureContrast );
            appearance.mDetailNormalTiling = properties["DetailNormalTiling"].as<core::f32>( appearance.mDetailNormalTiling );
            appearance.mDetailNormalStrength = properties["DetailNormalStrength"].as<core::f32>( appearance.mDetailNormalStrength );
            appearance.mTextureScroll.x = properties["TextureScrollX"].as<float>( appearance.mTextureScroll.x );
            appearance.mTextureScroll.y = properties["TextureScrollY"].as<float>( appearance.mTextureScroll.y );
            appearance.mFoamLifetime = properties["FoamLifetime"].as<core::f32>( appearance.mFoamLifetime );
            appearance.mWaveDepth = properties["WaveDepth"].as<core::f32>( appearance.mWaveDepth );
            appearance.mShoreWaveSpeed = properties["ShoreWaveSpeed"].as<core::f32>( appearance.mShoreWaveSpeed );
            appearance.mScattering = properties["Scattering"].as<core::float3>( appearance.mScattering );
            appearance.mAnisotropy = properties["Anisotropy"].as<core::f32>( appearance.mAnisotropy );
            appearance.mMaximumDepth = properties["MaximumDepth"].as<core::f32>( appearance.mMaximumDepth );
            appearance.mCausticsStrength = properties["CausticsStrength"].as<core::f32>( appearance.mCausticsStrength );
            appearance.mCausticsScale = properties["CausticsScale"].as<core::f32>( appearance.mCausticsScale );
            appearance.mCausticsDepth = properties["CausticsDepth"].as<core::f32>( appearance.mCausticsDepth );
            appearance.mWaveCausticsEnabled = properties["WaveCaustics"].as<bool>( appearance.mWaveCausticsEnabled );
            appearance.mCrestLight = properties["CrestLight"].as<core::f32>( appearance.mCrestLight );
            appearance.mUnderwaterBlend = properties["UnderwaterBlend"].as<core::f32>( appearance.mUnderwaterBlend );
        }
        else {
            appearance.mDepthBasedRefractionEnabled = false;
            appearance.mShoreFoamEnabled = false;
            appearance.mUnderwaterScatteringEnabled = false;
            appearance.mCausticsEnabled = false;
        }

        water.SetAppearance( appearance );

        if ( node["MaterialPath"] ) {
            water.SetMaterial( materialFiles.Load( node ) );
        }

        return InstallComponent( water );
    }

    static auto ReadWaterInteractor( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &node{ reader.mNode };
        WaterInteractorComponent interaction{};
        interaction.mEnabled = node["Enabled"].as<bool>( true );
        interaction.mRadius = node["Radius"].as<float>( .75f );
        interaction.mStrength = node["Strength"].as<float>( 1.0f );
        interaction.mFoamAmount = node["FoamAmount"].as<float>( .65f );
        if ( const auto offset{ node["Offset"] }; offset && offset.IsSequence() && offset.size() == 3 ) {
            interaction.mOffset = { offset[0].as<float>(), offset[1].as<float>(), offset[2].as<float>() };
        }

        return InstallComponent( interaction );
    }

    static auto ReadWaterSimulation( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &node{ reader.mNode };
        WaterSimulationComponent water{};
        const auto type{ node["Type"].as<core::u32>( core::as<core::u32>( water.GetType() ) ) };

        if ( type > static_cast<core::u32>( WaterSimulationType::eFastFourierTransform ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid water simulation type." );
        }

        water.SetType( static_cast<WaterSimulationType>( type ) );
        water.SetTimeScale( node["TimeScale"].as<float>( 1.f ) );
        water.SetSteepness( node["Steepness"].as<float>( 0.5f ) );

        // Legacy FFT scenes keep their Phillips wind convention and
        // no added swell; new presets use JONSWAP. Missing cascade
        // controls adopt the new three-band default.
        if ( const auto fft{ node["FFT"] } ) {
            const auto &defaults{ water.GetFftSettings() };
            water.SetFftSettings( WaterSimulationComponent::FftSettings{
                .mPatchLength = fft["PatchLength"].as<core::f32>( defaults.mPatchLength ),
                .mWindSpeed = fft["WindSpeed"].as<core::f32>( defaults.mWindSpeed ),
                .mWindDirection = fft["WindDirection"].as<core::f32>( defaults.mWindDirection ),
                .mAmplitude = fft["Amplitude"].as<core::f32>( defaults.mAmplitude ),
                .mChoppiness = fft["Choppiness"].as<core::f32>( defaults.mChoppiness ),
                .mSeed = fft["Seed"].as<core::u32>( defaults.mSeed ),
                .mSpectrum = static_cast<WaterSpectrumType>( fft["Spectrum"].as<core::u32>( static_cast<core::u32>( WaterSpectrumType::ePhillips ) ) ),
                .mCascadeCount = fft["CascadeCount"].as<core::u32>( defaults.mCascadeCount ),
                .mWindFetch = fft["WindFetch"].as<core::f32>( defaults.mWindFetch ),
                .mPeakEnhancement = fft["PeakEnhancement"].as<core::f32>( defaults.mPeakEnhancement ),
                .mDirectionalSpread = fft["DirectionalSpread"].as<core::f32>( defaults.mDirectionalSpread ),
                .mWaterDepth = fft["WaterDepth"].as<core::f32>( defaults.mWaterDepth ),
                .mSwellHeight = fft["SwellHeight"].as<core::f32>( 0.0f ),
                .mSwellPeriod = fft["SwellPeriod"].as<core::f32>( defaults.mSwellPeriod ),
                .mSwellDirection = fft["SwellDirection"].as<core::f32>( defaults.mSwellDirection ),
                .mSpreading = static_cast<WaterSpreading>( fft["Spreading"].as<core::u32>( static_cast<core::u32>( defaults.mSpreading ) ) ),
                .mSwellElongation = fft["SwellElongation"].as<core::f32>( defaults.mSwellElongation ),
                .mFoamThreshold = fft["FoamThreshold"].as<core::f32>( defaults.mFoamThreshold ),
                .mFoamGrowth = fft["FoamGrowth"].as<core::f32>( defaults.mFoamGrowth ),
                .mFoamDecay = fft["FoamDecay"].as<core::f32>( defaults.mFoamDecay ),
                .mSpray = fft["Spray"].as<core::f32>( defaults.mSpray ),
                .mUseWorldWind = fft["UseWorldWind"].as<bool>( false ) } );
        }

        if ( const auto waves{ node["Waves"] } ) {
            if ( !waves.IsSequence() ) {
                MKT_THROW_RUNTIME_ERROR( "Water waves must be a sequence." );
            }

            water.ClearWaves();

            for ( const auto &value: waves ) {
                WaterSimulationComponent::WaterWave wave{};

                if ( const auto direction{ value["Direction"] } ) {
                    wave.mDirection = { direction[0].as<float>(), direction[1].as<float>() };
                }

                wave.mAmplitude = value["Amplitude"].as<float>( wave.mAmplitude );
                wave.mWavelength = value["Wavelength"].as<float>( wave.mWavelength );
                wave.mSpeed = value["Speed"].as<float>( wave.mSpeed );
                wave.mPhaseOffset = value["PhaseOffset"].as<float>( wave.mPhaseOffset );
                water.AddWave( wave );
            }
        }

        return InstallComponent( water );
    }

    auto AddEnvironmentSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "CloudInteractionComponent",
            .mHas = &HasComponentToWrite<CloudInteractionComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<CloudInteractionComponent>(), writer.mOutput );
            },
            .mRead = &ReadCloudInteraction,
            .mCopy = &CopyComponent<CloudInteractionComponent>,
        } );

        serializers.Add( {
            .mKey = "CloudComponent",
            .mHas = &HasComponentToWrite<CloudComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeVolumeComponent( writer.mActor.GetComponent<CloudComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( ReadVolumeComponent<CloudComponent>( reader.mNode, reader.mMaterialFiles ) );
            },
            .mCopy = &CopyComponent<CloudComponent>,
        } );

        serializers.Add( {
            .mKey = "FogComponent",
            .mHas = &HasComponentToWrite<FogComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeVolumeComponent( writer.mActor.GetComponent<FogComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( ReadVolumeComponent<FogComponent>( reader.mNode, reader.mMaterialFiles ) );
            },
            .mCopy = &CopyComponent<FogComponent>,
        } );

        serializers.Add( {
            .mKey = "WaterRenderComponent",
            .mHas = &HasComponentToWrite<WaterRenderComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<WaterRenderComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadWater,
            .mCopy = &CopyComponent<WaterRenderComponent>,
        } );

        serializers.Add( {
            .mKey = "WaterSimulationComponent",
            .mHas = &HasComponentToWrite<WaterSimulationComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<WaterSimulationComponent>(), writer.mOutput );
            },
            .mRead = &ReadWaterSimulation,
            .mCopy = &CopyComponent<WaterSimulationComponent>,
        } );

        serializers.Add( {
            .mKey = "WaterInteractorComponent",
            .mHas = &HasComponentToWrite<WaterInteractorComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<WaterInteractorComponent>(), writer.mOutput );
            },
            .mRead = &ReadWaterInteractor,
            .mCopy = &CopyComponent<WaterInteractorComponent>,
        } );

        serializers.Add( {
            .mKey = "LandscapeComponent",
            .mHas = &HasComponentToWrite<LandscapeComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<LandscapeComponent>(), writer.mOutput, writer.mMaterialFiles );
            },
            .mRead = &ReadLandscape,
            .mCopy = &CopyComponent<LandscapeComponent>,
            .mReconnect = &ReconnectLandscape,
        } );

        serializers.Add( {
            .mKey = "SplineComponent",
            .mHas = &HasComponentToWrite<SplineComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SplineComponent>(), writer.mOutput );
            },
            .mRead = &ReadSpline,
            .mCopy = &CopyComponent<SplineComponent>,
        } );
        serializers.Add( {
            .mKey = "RiverComponent",
            .mHas = &HasComponentToWrite<RiverComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<RiverComponent>(), writer.mOutput );
            },
            .mRead = &ReadRiver,
            .mCopy = &CopyComponent<RiverComponent>,
        } );

        serializers.Add( {
            .mKey = "DryAreaComponent",
            .mHas = &HasComponentToWrite<DryAreaComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<DryAreaComponent>(), writer.mOutput );
            },
            .mRead = &ReadDryArea,
            .mCopy = &CopyComponent<DryAreaComponent>,
        } );

    }
}// namespace mikoto::scene
