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
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

namespace mikoto::scene {

    static auto SerializeComponent( const CloudInteractionComponent &component, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap
                << YAML::Key << "Enabled" << YAML::Value << component.IsEnabled()
                << YAML::Key << "Shape" << YAML::Value << core::as<core::u32>( component.GetShape() )
                << YAML::Key << "Dimensions" << YAML::Value << component.GetDimensions()
                << YAML::Key << "Strength" << YAML::Value << component.GetStrength()
                << YAML::Key << "Feather" << YAML::Value << component.GetFeather() << YAML::EndMap;
    }

    template<typename T>
    static auto SerializeVolumeComponent( const T &component, YAML::Emitter &emitter, ActorMaterialFiles &materials ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Shape" << YAML::Value << core::as<core::u32>( component.GetShape() );
        emitter << YAML::Key << "Dimensions" << YAML::Value << component.GetDimensions();
        emitter << YAML::Key << "HorizonRadius" << YAML::Value << component.GetHorizonRadius();
        emitter << YAML::Key << "DensityMultiplier" << YAML::Value << component.GetDensityMultiplier();
        emitter << YAML::Key << "CastShadows" << YAML::Value << component.IsShadowCaster();
        emitter << YAML::Key << "ReceiveShadows" << YAML::Value << component.IsShadowReceiver();

        if ( const auto material{ component.GetMaterial() } ) {
            emitter << YAML::Key << "MaterialPath" << YAML::Value << materials.Save( material ).GetC_Str();
        }

        if constexpr ( std::is_same_v<T, CloudComponent> ) {
            emitter << YAML::Key << "BottomAltitude" << YAML::Value << component.GetBottomAltitude();
            emitter << YAML::Key << "LayerThickness" << YAML::Value << component.GetLayerThickness();
            emitter << YAML::Key << "WindDirection" << YAML::Value << YAML::Flow << YAML::BeginSeq
                    << component.GetWindDirection().x << component.GetWindDirection().y << YAML::EndSeq;
            emitter << YAML::Key << "WindSpeed" << YAML::Value << component.GetWindSpeed();

            if ( !component.GetPath().empty() ) {
                emitter << YAML::Key << "Path" << YAML::Value << YAML::BeginSeq;

                for ( const auto &point: component.GetPath() ) {
                    emitter << point;
                }

                emitter << YAML::EndSeq;
                emitter << YAML::Key << "PathWidth" << YAML::Value << component.GetPathWidth();
            }

            const auto &lightning{ component.GetLightning() };
            emitter << YAML::Key << "Lightning" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Enabled" << YAML::Value << lightning.mEnabled
                    << YAML::Key << "Automatic" << YAML::Value << lightning.mAutomatic
                    << YAML::Key << "Position" << YAML::Value << lightning.mPosition
                    << YAML::Key << "Color" << YAML::Value << lightning.mColor
                    << YAML::Key << "Intensity" << YAML::Value << lightning.mIntensity
                    << YAML::Key << "Radius" << YAML::Value << lightning.mRadius
                    << YAML::Key << "Interval" << YAML::Value << lightning.mInterval
                    << YAML::Key << "Duration" << YAML::Value << lightning.mDuration
                    << YAML::Key << "Seed" << YAML::Value << lightning.mSeed
                    << YAML::Key << "BoltsEnabled" << YAML::Value << lightning.mBoltsEnabled
                    << YAML::Key << "BoltLength" << YAML::Value << lightning.mBoltLength
                    << YAML::Key << "BoltWidth" << YAML::Value << lightning.mBoltWidth
                    << YAML::Key << "BoltBranches" << YAML::Value << lightning.mBoltBranches << YAML::EndMap;
        }
        emitter << YAML::EndMap;
    }

    template<typename T>
    static auto ReadVolumeComponent( const YAML::Node &node, ActorMaterialFiles &materials ) -> T {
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
                    if ( points.size() < renderer::kMaxCloudPathPoints ) {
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

    static auto WriteTerrainMaps( YAML::Emitter &emitter, const renderer::TerrainMaps &maps ) -> void {
        const auto writeBytes{ [&emitter]( const char *key, const void *data, const core::usize size ) {
            emitter << YAML::Key << key << YAML::Value << YAML::Binary{ static_cast<const unsigned char *>( data ), size };
        } };

        if ( const auto &heights{ maps.mHeights } ) {
            const auto range{ heights->GetRange() };
            emitter << YAML::Key << "SculptedHeightmap" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Width" << YAML::Value << heights->GetWidth()
                    << YAML::Key << "Height" << YAML::Value << heights->GetHeight()
                    << YAML::Key << "Range" << YAML::Value << YAML::Flow << YAML::BeginSeq << range.x << range.y << YAML::EndSeq;
            writeBytes( "Pixels", heights->GetData().data(), heights->GetData().size() );
            emitter << YAML::EndMap;
        }

        if ( const auto &paint{ maps.mPaint } ) {
            emitter << YAML::Key << "PaintMap" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Width" << YAML::Value << paint->mWidth
                    << YAML::Key << "Height" << YAML::Value << paint->mHeight;
            writeBytes( "Weights", paint->mWeights.data(), paint->mWeights.size() * sizeof( renderer::TerrainWeights ) );
            emitter << YAML::EndMap;
        }

        if ( const auto &holes{ maps.mHoles } ) {
            emitter << YAML::Key << "Holes" << YAML::Value << YAML::BeginMap
                    << YAML::Key << "Width" << YAML::Value << holes->mWidth
                    << YAML::Key << "Height" << YAML::Value << holes->mHeight;
            writeBytes( "Bits", holes->mBits.data(), holes->mBits.size() * sizeof( core::u32 ) );
            emitter << YAML::EndMap;
        }
    }

    static auto ReadTerrainMaps( const YAML::Node &node ) -> renderer::TerrainMaps {
        renderer::TerrainMaps maps{};
        const auto getSize{ []( const YAML::Node &map ) {
            const core::uint2 size{ map["Width"].as<core::u32>( 0 ), map["Height"].as<core::u32>( 0 ) };

            if ( glm::any( glm::lessThan( size, core::uint2{ 1 } ) ) || glm::any( glm::greaterThan( size, core::uint2{ asset::kMaxHeightmapSize } ) ) ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid terrain map dimensions." );
            }

            return size;
        } };

        if ( const auto edited{ node["SculptedHeightmap"] } ) {
            const auto size{ getSize( edited ) };
            const auto bytes{ edited["Pixels"].as<YAML::Binary>() };
            const auto range{ edited["Range"] };

            // Samples are floats when there are four bytes of each.
            const bool isFloat{ bytes.size() == core::usize{ size.x } * size.y * sizeof( core::f32 ) };
            maps.mHeights = eastl::make_shared<asset::Heightmap>( size.x, size.y, eastl::span<const core::ubyte>{ bytes.data(), bytes.size() },
                range ? core::float2{ range[0].as<float>(), range[1].as<float>() } : core::float2{ 0.0f, 1.0f },
                isFloat ? asset::HeightPrecision::e32Bit : asset::HeightPrecision::e16Bit );
        }

        if ( const auto painted{ node["PaintMap"] } ) {
            const auto size{ getSize( painted ) };
            const auto bytes{ painted["Weights"].as<YAML::Binary>() };
            const auto count{ core::usize{ size.x } * size.y };
            auto map{ eastl::make_shared<renderer::TerrainPaintMap>() };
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
            else if ( bytes.size() == count * sizeof( renderer::TerrainWeights ) ) {
                std::memcpy( map->mWeights.data(), bytes.data(), bytes.size() );
            }
            else {
                MKT_THROW_RUNTIME_ERROR( "Incomplete terrain paint map." );
            }

            maps.mPaint = map;
        }

        if ( const auto open{ node["Holes"] } ) {
            const auto size{ getSize( open ) };
            const auto bytes{ open["Bits"].as<YAML::Binary>() };
            auto map{ eastl::make_shared<renderer::TerrainHoleMap>() };
            map->mWidth = size.x;
            map->mHeight = size.y;
            map->mBits.resize( renderer::TerrainHoleMap::GetWordCount( size.x, size.y ) );

            if ( bytes.size() != map->mBits.size() * sizeof( core::u32 ) ) {
                MKT_THROW_RUNTIME_ERROR( "Incomplete terrain hole map." );
            }

            std::memcpy( map->mBits.data(), bytes.data(), bytes.size() );
            maps.mHoles = map;
        }

        return maps;
    }

    static auto WriteEditLayer( YAML::Emitter &emitter, const renderer::TerrainEditLayer &layer ) -> void {
        emitter << YAML::BeginMap
                << YAML::Key << "Name" << YAML::Value << layer.mName.c_str()
                << YAML::Key << "Kind" << YAML::Value << static_cast<core::u32>( layer.mKind )
                << YAML::Key << "Visible" << YAML::Value << layer.mIsVisible
                << YAML::Key << "Locked" << YAML::Value << layer.mIsLocked
                << YAML::Key << "Opacity" << YAML::Value << layer.mOpacity;

        switch ( layer.mKind ) {
            case renderer::TerrainEditLayerKind::ePath:
                emitter << YAML::Key << "Spline" << YAML::Value << layer.mSpline
                        << YAML::Key << "Width" << YAML::Value << layer.mWidth
                        << YAML::Key << "Falloff" << YAML::Value << layer.mFalloff
                        << YAML::Key << "Depth" << YAML::Value << layer.mDepth
                        << YAML::Key << "Paints" << YAML::Value << layer.mPaints
                        << YAML::Key << "PaintLayer" << YAML::Value << layer.mPaintLayer;
                break;

            case renderer::TerrainEditLayerKind::eErosion:
                emitter << YAML::Key << "Rain" << YAML::Value << layer.mIsRain
                        << YAML::Key << "Seconds" << YAML::Value << layer.mSeconds
                        << YAML::Key << "Angle" << YAML::Value << layer.mSlide.mAngle
                        << YAML::Key << "Depth" << YAML::Value << ( layer.mIsRain ? layer.mRain.mDepth : layer.mSlide.mDepth )
                        << YAML::Key << "Amount" << YAML::Value << layer.mRain.mRain
                        << YAML::Key << "Capacity" << YAML::Value << layer.mRain.mCapacity
                        << YAML::Key << "Softness" << YAML::Value << layer.mRain.mSoftness;
                break;

            default:
                WriteTerrainMaps( emitter, { .mHeights = layer.mHeights, .mPaint = layer.mPaint } );
                break;
        }

        emitter << YAML::EndMap;
    }

    static auto ReadEditLayer( const YAML::Node &node ) -> renderer::TerrainEditLayer {
        renderer::TerrainEditLayer layer{};
        layer.mName = node["Name"].as<std::string>( layer.mName.c_str() ).c_str();
        layer.mKind = static_cast<renderer::TerrainEditLayerKind>( glm::min( node["Kind"].as<core::u32>( 0 ), static_cast<core::u32>( renderer::TerrainEditLayerKind::eCount ) - 1 ) );
        layer.mIsVisible = node["Visible"].as<bool>( true );
        layer.mIsLocked = node["Locked"].as<bool>( false );
        layer.mOpacity = glm::clamp( node["Opacity"].as<float>( 1.0f ), 0.0f, 1.0f );

        if ( layer.mKind == renderer::TerrainEditLayerKind::ePath ) {
            layer.mSpline = node["Spline"].as<core::u64>( 0 );
            layer.mWidth = glm::max( node["Width"].as<float>( layer.mWidth ), 0.0f );
            layer.mFalloff = glm::max( node["Falloff"].as<float>( layer.mFalloff ), 0.0f );
            layer.mDepth = node["Depth"].as<float>( layer.mDepth );
            layer.mPaints = node["Paints"].as<bool>( false );
            layer.mPaintLayer = glm::min( node["PaintLayer"].as<core::u32>( 0 ), renderer::kTerrainSurfaceLayerCount - 1 );
            return layer;
        }

        if ( layer.mKind == renderer::TerrainEditLayerKind::eErosion ) {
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

    static auto ReadLandscapeColor( const YAML::Node &node, const char *key, core::float3 fallback ) -> core::float3 {
        const auto color{ node[key] };

        if ( !color ) {
            return fallback;
        }

        if ( !color.IsSequence() || color.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Terrain {} must contain three RGB values.", key ) );
        }

        return { color[0].as<float>(), color[1].as<float>(), color[2].as<float>() };
    }

    static auto SerializeComponent( const LandscapeComponent &landscape, YAML::Emitter &emitter, ActorMaterialFiles& materialFiles ) -> void {
        const auto world{ landscape.GetWorldDescription() };
        emitter << YAML::BeginMap;
        if ( const auto material{ landscape.GetMaterial() } ) {
            emitter << YAML::Key << "MaterialPath" << YAML::Value << materialFiles.Save( material ).GetC_Str();
        }
        emitter << YAML::Key << "Origin" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mOrigin.x << world.mOrigin.y << YAML::EndSeq;
        emitter << YAML::Key << "QuadsPerSection" << YAML::Value << world.mQuadsPerSection;
        emitter << YAML::Key << "SectionsPerComponent" << YAML::Value << world.mSectionsPerComponent;
        emitter << YAML::Key << "ComponentsX" << YAML::Value << world.mComponentsX;
        emitter << YAML::Key << "ComponentsY" << YAML::Value << world.mComponentsY;
        emitter << YAML::Key << "VertexSpacing" << YAML::Value << world.mVertexSpacing;
        emitter << YAML::Key << "HeightScale" << YAML::Value << world.mHeightScale;
        emitter << YAML::Key << "BaseElevation" << YAML::Value << world.mBaseElevation;
        emitter << YAML::Key << "LowColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mLowColor.x << world.mLowColor.y << world.mLowColor.z << YAML::EndSeq;
        emitter << YAML::Key << "MiddleColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mMiddleColor.x << world.mMiddleColor.y << world.mMiddleColor.z << YAML::EndSeq;
        emitter << YAML::Key << "HighColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << world.mHighColor.x << world.mHighColor.y << world.mHighColor.z << YAML::EndSeq;
        emitter << YAML::Key << "HeightBits" << YAML::Value << ( world.mPrecision == asset::HeightPrecision::e32Bit ? 32 : 16 );
        emitter << YAML::Key << "ShowGrid" << YAML::Value << landscape.IsGridVisible();
        emitter << YAML::Key << "ShowVertices" << YAML::Value << landscape.AreVerticesVisible();
        const auto &surface{ landscape.GetSurfaceSettings() };
        emitter << YAML::Key << "Surface" << YAML::Value << YAML::BeginMap;
        emitter << YAML::Key << "BlendWidth" << YAML::Value << surface.mBlendWidth;
        emitter << YAML::Key << "HeightBlendWidth" << YAML::Value << surface.mHeightBlendWidth;
        emitter << YAML::Key << "HeightBlend" << YAML::Value << surface.mHeightBlendEnabled;
        emitter << YAML::Key << "ElevationDebug" << YAML::Value << surface.mShowElevationColors;
        emitter << YAML::Key << "VirtualTexture" << YAML::Value << surface.mVirtualTexture;
        emitter << YAML::Key << "DecalLayers" << YAML::Value << ( surface.mDecalLayers & kDecalLayersAll );
        emitter << YAML::Key << "DecalChannels" << YAML::Value << ( surface.mDecalChannels & kDecalChannelAll );
        emitter << YAML::Key << "ElevationGradient" << YAML::Value << material::SerializeColorGradient( surface.mElevationGradient );
        const auto &grass{ surface.mGrass };
        emitter << YAML::Key << "Grass" << YAML::Value << YAML::BeginMap;
        emitter << YAML::Key << "Enabled" << YAML::Value << grass.mEnabled;
        emitter << YAML::Key << "UseCustomMesh" << YAML::Value << grass.mUseCustomMesh;
        emitter << YAML::Key << "ModelPath" << YAML::Value << grass.mMesh.GetPath().GetC_Str();
        emitter << YAML::Key << "MeshIndex" << YAML::Value << grass.mMeshIndex;
        emitter << YAML::Key << "MeshWeight" << YAML::Value << grass.mMeshWeight;
        emitter << YAML::Key << "MeshVariants" << YAML::Value << YAML::BeginSeq;
        for ( const auto &variant: grass.mMeshVariants ) {
            emitter << YAML::BeginMap
                    << YAML::Key << "ModelPath" << YAML::Value << variant.mMesh.GetPath().GetC_Str()
                    << YAML::Key << "MeshIndex" << YAML::Value << variant.mMeshIndex
                    << YAML::Key << "Weight" << YAML::Value << variant.mWeight
                    << YAML::Key << "HeightScale" << YAML::Value << variant.mHeightScale
                    << YAML::Key << "WidthScale" << YAML::Value << variant.mWidthScale << YAML::EndMap;
        }
        emitter << YAML::EndSeq;
        emitter << YAML::Key << "OcclusionEnabled" << YAML::Value << grass.mOcclusionEnabled;
        emitter << YAML::Key << "ClumpStrength" << YAML::Value << grass.mClumpStrength;
        emitter << YAML::Key << "HeightVariation" << YAML::Value << grass.mHeightVariation;
        emitter << YAML::Key << "FarLodDistance" << YAML::Value << grass.mFarLodDistance;
        emitter << YAML::Key << "MinDensity" << YAML::Value << grass.mMinDensity;
        emitter << YAML::Key << "WidthCompensation" << YAML::Value << grass.mWidthCompensation;
        emitter << YAML::Key << "WindFrequency" << YAML::Value << grass.mWindFrequency;
        emitter << YAML::Key << "WindFlutter" << YAML::Value << grass.mWindFlutter;
        emitter << YAML::Key << "WindDistance" << YAML::Value << grass.mWindDistance;
        emitter << YAML::Key << "Translucency" << YAML::Value << grass.mTranslucency;
        emitter << YAML::Key << "TranslucencyPower" << YAML::Value << grass.mTranslucencyPower;
        emitter << YAML::Key << "NormalRounding" << YAML::Value << grass.mNormalRounding;
        emitter << YAML::Key << "DryAmount" << YAML::Value << grass.mDryAmount;
        emitter << YAML::Key << "ColorVariation" << YAML::Value << grass.mColorVariation;
        emitter << YAML::Key << "Layer" << YAML::Value << grass.mLayer;
        emitter << YAML::Key << "Seed" << YAML::Value << grass.mSeed;
        emitter << YAML::Key << "Density" << YAML::Value << grass.mDensity;
        emitter << YAML::Key << "Height" << YAML::Value << grass.mHeight;
        emitter << YAML::Key << "Width" << YAML::Value << grass.mWidth;
        emitter << YAML::Key << "Bend" << YAML::Value << grass.mBend;
        emitter << YAML::Key << "ClumpSize" << YAML::Value << grass.mClumpSize;
        emitter << YAML::Key << "ViewDistance" << YAML::Value << grass.mViewDistance;
        emitter << YAML::Key << "LodDistance" << YAML::Value << grass.mLodDistance;
        emitter << YAML::Key << "MaxSlope" << YAML::Value << grass.mMaxSlope;
        emitter << YAML::Key << "MinElevation" << YAML::Value << grass.mMinElevation;
        emitter << YAML::Key << "MaxElevation" << YAML::Value << grass.mMaxElevation;
        emitter << YAML::Key << "WindSpeed" << YAML::Value << grass.mWindSpeed;
        emitter << YAML::Key << "WindStrength" << YAML::Value << grass.mWindStrength;
        emitter << YAML::Key << "AmbientOcclusion" << YAML::Value << grass.mAmbientOcclusion;
        emitter << YAML::Key << "SelfShadow" << YAML::Value << grass.mSelfShadow;
        emitter << YAML::Key << "CastShadows" << YAML::Value << grass.mCastShadows;
        emitter << YAML::Key << "ContactShadows" << YAML::Value << grass.mContactShadows;
        emitter << YAML::Key << "ShadowDensity" << YAML::Value << grass.mShadowDensity;
        emitter << YAML::Key << "Roughness" << YAML::Value << grass.mRoughness;
        emitter << YAML::Key << "WindDirection" << YAML::Value << YAML::Flow << YAML::BeginSeq << grass.mWindDirection.x << grass.mWindDirection.y << YAML::EndSeq;
        for ( const auto &[name, color]: { std::pair{ "RootColor", grass.mRootColor }, std::pair{ "MidColor", grass.mMidColor },
                  std::pair{ "TipColor", grass.mTipColor }, std::pair{ "DryColor", grass.mDryColor } } ) {
            emitter << YAML::Key << name << YAML::Value << YAML::Flow << YAML::BeginSeq << color.x << color.y << color.z << YAML::EndSeq;
        }
        emitter << YAML::EndMap;
        emitter << YAML::Key << "Layers" << YAML::Value << YAML::BeginSeq;
        for ( const auto &layer: surface.mLayers ) {
            emitter << YAML::BeginMap;
            emitter << YAML::Key << "Name" << YAML::Value << layer.mName.c_str();
            emitter << YAML::Key << "Tint" << YAML::Value << YAML::Flow << YAML::BeginSeq << layer.mTint.x << layer.mTint.y << layer.mTint.z << YAML::EndSeq;
            emitter << YAML::Key << "UVScale" << YAML::Value << YAML::Flow << YAML::BeginSeq << layer.mUVScale.x << layer.mUVScale.y << YAML::EndSeq;
            emitter << YAML::Key << "HeightRange" << YAML::Value << YAML::Flow << YAML::BeginSeq << layer.mHeightRange.x << layer.mHeightRange.y << YAML::EndSeq;
            emitter << YAML::Key << "Roughness" << YAML::Value << layer.mRoughness;
            emitter << YAML::Key << "NormalStrength" << YAML::Value << layer.mNormalStrength;
            emitter << YAML::Key << "SlopeInfluence" << YAML::Value << layer.mSlopeInfluence;
            emitter << YAML::Key << "Automatic" << YAML::Value << layer.mIsAutomatic;
            emitter << YAML::Key << "Relief" << YAML::Value << layer.mRelief;
            // Nested TexturePath keys use the scene's existing relative-path walker.
            for ( const auto &[key, reference]: { std::pair{ "Albedo", layer.mAlbedo },
                      std::pair{ "Normal", layer.mNormal }, std::pair{ "Height", layer.mHeight } } ) {
                emitter << YAML::Key << key << YAML::Value << YAML::BeginMap
                        << YAML::Key << "TexturePath" << YAML::Value << reference.GetPath().GetAbsolute().c_str() << YAML::EndMap;
            }
            emitter << YAML::EndMap;
        }
        emitter << YAML::EndSeq << YAML::EndMap;
        const renderer::TerrainMaps maps{ .mHeights = landscape.GetSculptedHeightmap(), .mPaint = landscape.GetPaintMap(), .mHoles = landscape.GetHoleMap() };
        WriteTerrainMaps( emitter, maps );

        if ( const auto &editLayers{ landscape.GetEditLayers() }; !editLayers.empty() ) {
            emitter << YAML::Key << "BelowEditLayers" << YAML::Value << YAML::BeginMap;
            WriteTerrainMaps( emitter, landscape.GetMapsBelowLayers() );
            emitter << YAML::EndMap;
            emitter << YAML::Key << "EditLayers" << YAML::Value << YAML::BeginSeq;

            for ( const auto &layer: editLayers ) {
                WriteEditLayer( emitter, layer );
            }

            emitter << YAML::EndSeq;
        }

        // TexturePath participates in the existing scene-relative asset path conversion.
        emitter << YAML::Key << "TexturePath" << YAML::Value << landscape.GetHeightmapReference().GetPath().GetAbsolute().c_str();

        if ( landscape.GetNoiseGeneration() ) {
            const auto noise{ landscape.GetNoiseSettings() };
            emitter << YAML::Key << "GeneratedNoise" << YAML::Value << YAML::BeginMap;
            emitter << YAML::Key << "Frequency" << YAML::Value << noise.mFBM.mFrequency;
            emitter << YAML::Key << "Amplitude" << YAML::Value << noise.mFBM.mAmplitude;
            emitter << YAML::Key << "Persistence" << YAML::Value << noise.mFBM.mPersistence;
            emitter << YAML::Key << "Lacunarity" << YAML::Value << noise.mFBM.mLacunarity;
            emitter << YAML::Key << "Octaves" << YAML::Value << noise.mFBM.mOctaves;
            emitter << YAML::Key << "PerlinFrequency" << YAML::Value << noise.mPerlinFrequency;
            emitter << YAML::Key << "PerlinAmplitude" << YAML::Value << noise.mPerlinAmplitude;
            emitter << YAML::Key << "PerlinBlend" << YAML::Value << noise.mPerlinBlend;
            emitter << YAML::Key << "Offset" << YAML::Value << YAML::Flow << YAML::BeginSeq << noise.mOffset.x << noise.mOffset.y << YAML::EndSeq;
            emitter << YAML::EndMap;
        }

        emitter << YAML::EndMap;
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

    static auto SerializeComponent( const SplineComponent &spline, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "Closed" << YAML::Value << spline.IsClosed();
        emitter << YAML::Key << "Points" << YAML::Value << YAML::BeginSeq;

        for ( const auto &point: spline.GetPoints() ) {
            emitter << core::float4{ point.mPosition, point.mWidth };
        }

        emitter << YAML::EndSeq << YAML::EndMap;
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

    static auto SerializeComponent( const RiverComponent &river, YAML::Emitter &emitter ) -> void {
        const auto &settings{ river.GetSettings() };
        emitter << YAML::BeginMap
                << YAML::Key << "Width" << YAML::Value << settings.mWidth
                << YAML::Key << "Depth" << YAML::Value << settings.mDepth
                << YAML::Key << "Speed" << YAML::Value << settings.mSpeed
                << YAML::Key << "BankFoam" << YAML::Value << settings.mBankFoam
                << YAML::Key << "RapidsFoam" << YAML::Value << settings.mRapidsFoam
                << YAML::Key << "JoinLength" << YAML::Value << settings.mJoinLength
                << YAML::Key << "FlowPath" << YAML::Value << river.GetFlowPath().GetC_Str()
                << YAML::EndMap;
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

    static auto SerializeComponent( const DryAreaComponent &area, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap
                << YAML::Key << "Shape" << YAML::Value << static_cast<core::u32>( area.mShape )
                << YAML::Key << "HalfExtents" << YAML::Value << area.mHalfExtents
                << YAML::Key << "Margin" << YAML::Value << area.mMargin
                << YAML::Key << "Enabled" << YAML::Value << area.mEnabled
                << YAML::EndMap;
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

    static auto SerializeComponent( const WaterRenderComponent &water, YAML::Emitter &emitter, ActorMaterialFiles &materialFiles ) -> void {
        const auto size{ water.GetPlaneDimensions() }, resolution{ water.GetPlaneResolution() };
        const auto debugColor{ water.GetDebugPreviewColor() };
        const auto &appearance{ water.GetAppearance() };
        emitter << YAML::BeginMap
                << YAML::Key << "Shape" << YAML::Value << static_cast<core::u32>( water.GetShape() )
                << YAML::Key << "Dimensions" << YAML::Value << YAML::Flow << YAML::BeginSeq << size.x << size.y << YAML::EndSeq
                << YAML::Key << "Resolution" << YAML::Value << YAML::Flow << YAML::BeginSeq << resolution.x << resolution.y << YAML::EndSeq
                << YAML::Key << "ShowGrid" << YAML::Value << water.IsGridVisible()
                << YAML::Key << "ShowVertices" << YAML::Value << water.AreVerticesVisible()
                << YAML::Key << "DebugPreviewColor" << YAML::Value << YAML::Flow << YAML::BeginSeq << debugColor.x << debugColor.y << debugColor.z << YAML::EndSeq
                << YAML::Key << "FoamTexture" << YAML::Value << YAML::BeginMap
                << YAML::Key << "TexturePath" << YAML::Value << water.GetFoamTexture().GetRef().GetPath().GetC_Str() << YAML::EndMap
                << YAML::Key << "DetailNormal" << YAML::Value << YAML::BeginMap
                << YAML::Key << "TexturePath" << YAML::Value << water.GetDetailNormalTexture().GetRef().GetPath().GetC_Str() << YAML::EndMap
                << YAML::Key << "FoamAmount" << YAML::Value << water.GetFoamAmount()
                << YAML::Key << "Appearance" << YAML::Value << YAML::BeginMap
                << YAML::Key << "InfiniteOcean" << YAML::Value << appearance.mInfiniteOcean
                << YAML::Key << "AdaptiveGeometry" << YAML::Value << appearance.mAdaptiveGeometry
                << YAML::Key << "QuadtreeGeometry" << YAML::Value << appearance.mQuadtreeGeometry
                << YAML::Key << "GeometryFocusRadius" << YAML::Value << appearance.mGeometryFocusRadius
                << YAML::Key << "DepthBasedRefraction" << YAML::Value << appearance.mDepthBasedRefractionEnabled
                << YAML::Key << "ScreenSpaceReflections" << YAML::Value << appearance.mScreenSpaceReflectionsEnabled
                << YAML::Key << "ScreenSpaceRefraction" << YAML::Value << appearance.mScreenSpaceRefractionEnabled
                << YAML::Key << "ScreenTraceDistance" << YAML::Value << appearance.mScreenTraceDistance
                << YAML::Key << "ScreenTraceThickness" << YAML::Value << appearance.mScreenTraceThickness
                << YAML::Key << "ShoreFoam" << YAML::Value << appearance.mShoreFoamEnabled
                << YAML::Key << "UnderwaterScattering" << YAML::Value << appearance.mUnderwaterScatteringEnabled
                << YAML::Key << "Caustics" << YAML::Value << appearance.mCausticsEnabled
                << YAML::Key << "ShoreFoamDepth" << YAML::Value << appearance.mShoreFoamDepth
                << YAML::Key << "ShoreFoamAmount" << YAML::Value << appearance.mShoreFoamAmount
                << YAML::Key << "FoamSpread" << YAML::Value << appearance.mFoamSpread
                << YAML::Key << "FoamWaveAdvection" << YAML::Value << appearance.mFoamWaveAdvection
                << YAML::Key << "Interactions" << YAML::Value << appearance.mInteractionsEnabled
                << YAML::Key << "RippleSpeed" << YAML::Value << appearance.mRippleSpeed
                << YAML::Key << "RippleDamping" << YAML::Value << appearance.mRippleDamping
                << YAML::Key << "DistantReflectionFiltering" << YAML::Value << appearance.mDistantReflectionFiltering
                << YAML::Key << "FoamTextureTiling" << YAML::Value << appearance.mFoamTextureTiling
                << YAML::Key << "FoamTextureStrength" << YAML::Value << appearance.mFoamTextureStrength
                << YAML::Key << "FoamTextureContrast" << YAML::Value << appearance.mFoamTextureContrast
                << YAML::Key << "DetailNormalTiling" << YAML::Value << appearance.mDetailNormalTiling
                << YAML::Key << "DetailNormalStrength" << YAML::Value << appearance.mDetailNormalStrength
                << YAML::Key << "TextureScrollX" << YAML::Value << appearance.mTextureScroll.x
                << YAML::Key << "TextureScrollY" << YAML::Value << appearance.mTextureScroll.y
                << YAML::Key << "FoamLifetime" << YAML::Value << appearance.mFoamLifetime
                << YAML::Key << "WaveDepth" << YAML::Value << appearance.mWaveDepth
                << YAML::Key << "ShoreWaveSpeed" << YAML::Value << appearance.mShoreWaveSpeed
                << YAML::Key << "Scattering" << YAML::Value << YAML::Flow << YAML::BeginSeq << appearance.mScattering.x << appearance.mScattering.y << appearance.mScattering.z << YAML::EndSeq
                << YAML::Key << "Anisotropy" << YAML::Value << appearance.mAnisotropy
                << YAML::Key << "MaximumDepth" << YAML::Value << appearance.mMaximumDepth
                << YAML::Key << "CausticsStrength" << YAML::Value << appearance.mCausticsStrength
                << YAML::Key << "CausticsScale" << YAML::Value << appearance.mCausticsScale
                << YAML::Key << "CausticsDepth" << YAML::Value << appearance.mCausticsDepth
                << YAML::Key << "WaveCaustics" << YAML::Value << appearance.mWaveCausticsEnabled
                << YAML::Key << "CrestLight" << YAML::Value << appearance.mCrestLight
                << YAML::Key << "UnderwaterBlend" << YAML::Value << appearance.mUnderwaterBlend
                << YAML::EndMap
                << YAML::Key << "MaterialPath" << YAML::Value << materialFiles.Save( water.GetMaterial() ).GetC_Str() << YAML::EndMap;
    }

    static auto SerializeComponent( const WaterInteractorComponent &interaction, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap
            << YAML::Key << "Enabled" << YAML::Value << interaction.mEnabled
            << YAML::Key << "Radius" << YAML::Value << interaction.mRadius
            << YAML::Key << "Strength" << YAML::Value << interaction.mStrength
            << YAML::Key << "FoamAmount" << YAML::Value << interaction.mFoamAmount
            << YAML::Key << "Offset" << YAML::Value << YAML::Flow << YAML::BeginSeq
            << interaction.mOffset.x << interaction.mOffset.y << interaction.mOffset.z << YAML::EndSeq
            << YAML::EndMap;
    }

    static auto SerializeComponent( const WaterSimulationComponent &water, YAML::Emitter &emitter ) -> void {
        const auto &fft{ water.GetFftSettings() };

        emitter << YAML::BeginMap
                << YAML::Key << "Type" << YAML::Value << static_cast<core::u32>( water.GetType() )
                << YAML::Key << "TimeScale" << YAML::Value << water.GetTimeScale()
                << YAML::Key << "Steepness" << YAML::Value << water.GetSteepness()
                << YAML::Key << "FFT" << YAML::Value << YAML::BeginMap
                << YAML::Key << "PatchLength" << YAML::Value << fft.mPatchLength
                << YAML::Key << "WindSpeed" << YAML::Value << fft.mWindSpeed
                << YAML::Key << "WindDirection" << YAML::Value << fft.mWindDirection
                << YAML::Key << "Amplitude" << YAML::Value << fft.mAmplitude
                << YAML::Key << "Choppiness" << YAML::Value << fft.mChoppiness
                << YAML::Key << "Seed" << YAML::Value << fft.mSeed
                << YAML::Key << "Spectrum" << YAML::Value << static_cast<core::u32>( fft.mSpectrum )
                << YAML::Key << "CascadeCount" << YAML::Value << fft.mCascadeCount
                << YAML::Key << "WindFetch" << YAML::Value << fft.mWindFetch
                << YAML::Key << "PeakEnhancement" << YAML::Value << fft.mPeakEnhancement
                << YAML::Key << "DirectionalSpread" << YAML::Value << fft.mDirectionalSpread
                << YAML::Key << "WaterDepth" << YAML::Value << fft.mWaterDepth
                << YAML::Key << "SwellHeight" << YAML::Value << fft.mSwellHeight
                << YAML::Key << "SwellPeriod" << YAML::Value << fft.mSwellPeriod
                << YAML::Key << "SwellDirection" << YAML::Value << fft.mSwellDirection
                << YAML::Key << "Spreading" << YAML::Value << static_cast<core::u32>( fft.mSpreading )
                << YAML::Key << "SwellElongation" << YAML::Value << fft.mSwellElongation
                << YAML::Key << "FoamThreshold" << YAML::Value << fft.mFoamThreshold
                << YAML::Key << "FoamGrowth" << YAML::Value << fft.mFoamGrowth
                << YAML::Key << "FoamDecay" << YAML::Value << fft.mFoamDecay
                << YAML::Key << "Spray" << YAML::Value << fft.mSpray
                << YAML::Key << "UseWorldWind" << YAML::Value << fft.mUseWorldWind << YAML::EndMap
                << YAML::Key << "Waves" << YAML::Value << YAML::BeginSeq;

        for ( const auto &wave: water.GetWaves() ) {
            emitter << YAML::BeginMap
                    << YAML::Key << "Direction" << YAML::Value << YAML::Flow << YAML::BeginSeq << wave.mDirection.x << wave.mDirection.y << YAML::EndSeq
                    << YAML::Key << "Amplitude" << YAML::Value << wave.mAmplitude
                    << YAML::Key << "Wavelength" << YAML::Value << wave.mWavelength
                    << YAML::Key << "Speed" << YAML::Value << wave.mSpeed
                    << YAML::Key << "PhaseOffset" << YAML::Value << wave.mPhaseOffset << YAML::EndMap;
        }

        emitter << YAML::EndSeq << YAML::EndMap;
    }

    static auto ReadCloudInteraction( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &interaction{ reader.mNode };
        CloudInteractionComponent result{};
        result.SetEnabled( interaction["Enabled"].as<bool>( true ) );
        result.SetShape( core::as<renderer::CloudInteractionShape>( interaction["Shape"].as<core::u32>( 0 ) ) );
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
        renderer::WorldDescription world{};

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

        if ( !renderer::IsTerrainDescriptionValid( world ) ) {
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
            renderer::TerrainNoiseSettings noise{};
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
                for ( core::u32 index{}; index < glm::min<core::u32>( core::as<core::u32>( layers.size() ), renderer::kTerrainSurfaceLayerCount ); ++index ) {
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
                    target.mRelief = glm::clamp( layer["Relief"].as<core::f32>( 0.0f ), 0.0f, renderer::kLargestTerrainRelief );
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
                grass.mLayer = glm::min( value["Layer"].as<core::u32>( 1 ), renderer::kTerrainSurfaceLayerCount - 1 );
                grass.mSeed = value["Seed"].as<core::u32>( 721 );
                grass.mDensity = glm::clamp( value["Density"].as<float>( grass.mDensity ), .1f, 100.0f );
                grass.mHeight = glm::clamp( value["Height"].as<float>( grass.mHeight ), .05f, 4.0f );
                grass.mWidth = glm::clamp( value["Width"].as<float>( grass.mWidth ), .002f, .3f );
                grass.mBend = glm::clamp( value["Bend"].as<float>( grass.mBend ), 0.0f, 1.5f );
                grass.mClumpSize = glm::clamp( value["ClumpSize"].as<float>( grass.mClumpSize ), .2f, 20.0f );
                grass.mViewDistance = glm::clamp( value["ViewDistance"].as<float>( grass.mViewDistance ), 5.0f, renderer::kMaxGrassViewDistance );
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
                grass.mWindDistance = glm::clamp( value["WindDistance"].as<float>( grass.mWindDistance ), 1.0f, renderer::kMaxGrassViewDistance );
                grass.mTranslucency = glm::clamp( value["Translucency"].as<float>( grass.mTranslucency ), 0.0f, 1.0f );
                grass.mTranslucencyPower = glm::clamp( value["TranslucencyPower"].as<float>( grass.mTranslucencyPower ), 1.0f, 8.0f );
                grass.mNormalRounding = glm::clamp( value["NormalRounding"].as<float>( grass.mNormalRounding ), 0.0f, .5f );
                grass.mDryAmount = glm::clamp( value["DryAmount"].as<float>( grass.mDryAmount ), 0.0f, 1.0f );
                grass.mColorVariation = glm::clamp( value["ColorVariation"].as<float>( grass.mColorVariation ), 0.0f, 1.0f );
            }
            landscape.SetSurfaceSettings( surface );
        }
        auto maps{ ReadTerrainMaps( node ) };
        eastl::vector<renderer::TerrainEditLayer> editLayers{};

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
