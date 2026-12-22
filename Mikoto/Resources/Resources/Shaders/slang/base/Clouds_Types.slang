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

// Cloud records and per-frame data shared by every cloud pass, mirrored by Renderer/Clouds/Clouds.hh.
// Each cloud is a box in its own local space [ -0.5, 0.5 ]^3; extinction and every distance
// along a ray are in world metres.
//
// The data flow follows Nubis³: a voxel field per cloud, a separate light cache, and a
// camera march that reads both.
// Schneider, "Nubis Cubed", SIGGRAPH 2023 Advances in Real-Time Rendering.

#pragma once

#include "Memory_Helpers.slang"
#include "ColorGradient_Helpers.slang"
#include "MaterialGraph_Helpers.slang"

// CloudRecord::mFlags.
static const uint kCloudCastsShadows = 1u;
static const uint kCloudReceivesShadows = 2u;
static const uint kCloudAuthoredVoxels = 4u;// The grid holds profile, detail type and density per voxel.

// CloudRecord::mShape, matching scene::CloudShape.
static const uint kCloudShapeSkyLayer = 0u;
static const uint kCloudShapeBox = 1u;
static const uint kCloudShapeSphere = 2u;

// CloudRecord::mModel, matching material::VolumeDensityModel.
static const uint kCloudModelHomogeneous = 0u;
static const uint kCloudModelExponentialHeight = 1u;
static const uint kCloudModelFormations = 2u;// Seeded procedural formations baked into the voxel field.
static const uint kCloudModelGrid = 3u;      // An authored or imported voxel grid.
static const uint kCloudModelCloudscape = 4u;// A weather-map cloudscape evaluated per sample, no voxel field.

// The voxel field and light cache start at byte 16 of the model buffer; the records follow.
static const uint kCloudRecordsOffset = 16u;

// A box this close to degenerate has no volume to march.
static const float kCloudEpsilon = 1e-6;

struct CloudRecord {
    float4x4 mWorldToLocal;
    float4x4 mLocalToWorld;
    float4 mExtinction;// rgb: sigma_t per metre at density 1.
    float4 mScattering;// rgb: sigma_s per metre at density 1; w: legacy Henyey-Greenstein g.
    float4 mExtent;    // xyz: box size in metres; w: field guard in metric units ( see CloudField ).
    float4 mWind;      // xyz: world velocity in m/s; w: droplet diameter in micrometres.

    float mDensity;         // Material density times the component's multiplier.
    float mShapeFrequency;  // Base-shape noise frequency, per metre.
    float mErosionFrequency;// Detail-noise frequency, per metre.
    float mErosion;         // Detail erosion amount, [ 0, 1 ].

    float mCoverage;     // [ 0, 1 ].
    float mDetailType;   // 0 wispy, 1 billowy.
    float mDistanceScale;// Metres per metric unit: the shortest box side over its metric size.
    float mProfileDepth; // Generated profile ramp, as a fraction of the shortest box side.

    float4 mWeather;  // Weather frequency per metre, coverage, type and height variation.
    float4 mFormation;// Formation count, scale, variation; w: cloud form ( 0 stratus .. 3 cirrus ).

    float2 mShearAxis;// Unit wind direction in the cloud's metric XZ.
    float mShear;     // Wind shear at the cloud top, metres.
    uint mSeed;

    uint mShape;
    uint mModel;
    uint mFlags;
    uint mGridOffset;// Byte offset of the authored grid in the model buffer, 0 when absent.

    uint3 mGridSize;
    uint mDistanceOffset;// First byte of this cloud's packed skip distances.

    uint mFieldTexture;     // Signed distance, detail type, density scale, profile.
    uint mLightTexture;     // rgb: sun optical depth; a: optical depth towards the sky.
    uint mLocalLightTexture;// rgb: in-scattered local-light radiance.
    uint mDistanceEnabled;

    uint mPathOffset;// First point in the path buffer.
    uint mPathCount;
    float mPathWidth;// Metres from the polyline where density reaches zero.
    uint mPathPadding;

    float4 mLightningPositionRadius;
    float4 mLightningColorIntensity;
    ColorGradientSettings mColorGradient;
    MaterialGraphBinding mGraph;
    uint4 mGraphSampler;// x: repeat sampler for graph textures.
};

// The cloud shadow map: sun-space cascades of total optical depth through every cloud
// that casts shadows, with the depth range the extinction spans. Receivers load only this
// record, at the start of the frame buffer.
static const uint kCloudShadowCascades = 3u;

struct CloudShadowRecord {
    float4 mCascades[kCloudShadowCascades];// xyz: centre in world space; w: half extent in metres.
    float4 mRight;                         // Sun-space axes; mToSun points towards the sun.
    float4 mUp;
    float4 mToSun;
    uint mOpticalDepth;// Atlas of the cascades side by side: rgb optical depth.
    uint mDepth;       // Same atlas: rg = top and bottom of the extinction, along mToSun from the centre.
    uint mSampler;     // Clamped linear.
    uint mEnabled;
};

struct CloudsFrameData {
    CloudShadowRecord mShadow;

    float4x4 mPreviousViewProjection;
    float4 mCamera;// xyz: position; w: 1 for orthographic projections.
    float4 mPreviousCamera;
    float4 mBoundsMin;// Union of every cloud box.
    float4 mBoundsMax;
    float4 mSunDirection;// Towards the sun.
    float4 mSunColor;    // Illuminance when there is no atmosphere.
    float4 mAmbientColor;// Legacy constant sky colour; w: ambient intensity.

    float2 mScreenSize;
    float2 mTraceSize;

    float mStepLength;
    float mMaxDistance;
    float mHistoryWeight;
    float mMultipleScattering;

    float mTime;
    float mElapsed;
    float mDetailStrength;
    float mTransmittanceCutoff;

    float mEdgeDarkening;
    float mInnerGlow;
    float mDetailMipBias;
    float mAnimatedJitterDistance;

    uint mCloudCount;
    uint mFrameIndex;
    uint mHistoryValid;
    uint mDebugView;

    uint3 mFieldSize;
    uint mSunSteps;

    uint mViewSteps;
    uint mResetLighting;
    uint mAtmosphereEnabled;
    uint mAerialEnabled;

    uint mLocalLightCount;
    uint mBoltCount;
    uint mInteractionCount;
    uint mCastSurfaceShadows;

    uint mDetailNoise;
    uint mShapeNoise;
    uint mWeatherMap;
    uint mClampSampler;

    uint mRepeatSampler;
    uint mNoiseSide;
    uint mNoiseMips;
    uint mPhaseModel;// 38b: 0 the two-lobe Henyey-Greenstein, 1 the droplet ( HG + Draine ) fit.

    uint mAtmosphereTransmittance;
    uint mAerialRadiance;
    uint mAerialTransmittance;
    uint mAtmosphereSampler;

    uint mFogRadiance;
    uint mFogTransmittance;
    uint mFogSampler;
    uint mAmbientModel;// 38c: 0 the constant sky colour, 1 sky and ground irradiance from the atmosphere.

    uint mAerialModel;// 38d: 0 at the cloud's mean distance, 1 per march segment.
    uint mJitterModel;// 0 golden-ratio rotation, 1 interleaved gradient noise, 2 spatiotemporal blue noise.
    float mNearDetailFootprint;// 38f: metres per detail texel below which near-camera detail fades in.
    float mSplitDistance;      // 38e: near/far split distance in metres, 0 when off.

    float2 mNearTraceSize;// Texels of the near layer's trace, 0 when one march covers everything.
    uint2 mNearSample;    // The pixel of every block the near layer traces this frame.

    float mLayerDistance;// Metres where the near layer ends and the far one starts.
    float mEdgeSharpness;// How fast density rises from a cloud's edge, 0 to 1.
    float mBaseFlatness; // How flat the bases of sky layers are, 0 to 1.
    float mBaseDarkness; // How much ambient light the bases lose, 0 to 1.

    uint64_t mModels;
    uint64_t mInteractions;
    uint64_t mLocalLights;
    uint64_t mMeshShadows;
    uint64_t mBolts;
    uint64_t mAtmosphere;
    uint64_t mFogFrame;
    uint64_t mDistanceFields;// Packed conservative skip distances, one byte per field voxel.
    uint64_t mTerrainVertices;
    uint64_t mTerrainRecords;
    uint64_t mTerrainBounds;
    uint64_t mAmbient;// 38c: CloudAmbientLight, written on the GPU each frame.
    uint64_t mPaths;  // 38j: path points, xyz in cloud-local units.
    uint64_t mBlueNoise;// Spatiotemporal blue noise, a byte a texel; 0 when its file is missing.
};

// Sky irradiance above and ground irradiance below the clouds, from the atmosphere.
struct CloudAmbientLight {
    float4 mSky;   // rgb: irradiance from the upper hemisphere, divided by pi ( a radiance ).
    float4 mGround;// rgb: light bounced up by the ground, divided by pi.
};

MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) cloudVolumes;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) cloudImages2D;
MKT_DECLARE_SAMPLERS cloudSamplers;

CloudsFrameData LoadCloudsFrame( uint64_t address ) {
    return LoadBufferValue<CloudsFrameData>( address, 0 );
}

CloudRecord LoadCloud( CloudsFrameData frame, uint index ) {
    return LoadBufferValue<CloudRecord>( frame.mModels, kCloudRecordsOffset + index * sizeof( CloudRecord ) );
}

bool HasCloudFlag( CloudRecord cloud, uint flag ) {
    return ( cloud.mFlags & flag ) != 0;
}

// A cloud with a voxel field and light cache; cloudscapes are evaluated per sample instead.
bool HasCloudField( CloudRecord cloud ) {
    return cloud.mModel != kCloudModelCloudscape;
}

// Slab test: the ray's entry and exit distances through an axis-aligned box. The direction's
// components are kept away from zero with their sign, so a ray parallel to a slab stays finite.
bool CloudBoxInterval( float3 origin, float3 direction, float3 minimum, float3 maximum, out float2 interval ) {
    float3 inverse = ( 2 * step( float3( 0 ), direction ) - 1 ) / max( abs( direction ), 1e-9 );
    float3 a = ( minimum - origin ) * inverse;
    float3 b = ( maximum - origin ) * inverse;
    float3 nearest = min( a, b );
    float3 farthest = max( a, b );

    interval = float2( max( nearest.x, max( nearest.y, nearest.z ) ), min( farthest.x, min( farthest.y, farthest.z ) ) );

    return interval.y >= max( interval.x, 0 );
}

// The same slab test for a whole line: the interval may lie behind the origin.
bool CloudLineInterval( float3 origin, float3 direction, out float2 interval ) {
    float3 inverse = ( 2 * step( float3( 0 ), direction ) - 1 ) / max( abs( direction ), 1e-9 );
    float3 a = ( -0.5 - origin ) * inverse;
    float3 b = ( 0.5 - origin ) * inverse;
    float3 nearest = min( a, b );
    float3 farthest = max( a, b );

    interval = float2( max( nearest.x, max( nearest.y, nearest.z ) ), min( farthest.x, min( farthest.y, farthest.z ) ) );

    return interval.y >= interval.x;
}

// The world ray's interval through a cloud's unit box. The local direction keeps the world
// ray's parameter, so the interval is in world metres.
bool CloudInterval( CloudRecord cloud, float3 origin, float3 direction, out float2 interval ) {
    float3 localOrigin = mul( cloud.mWorldToLocal, float4( origin, 1 ) ).xyz;
    float3 localDirection = mul( cloud.mWorldToLocal, float4( direction, 0 ) ).xyz;

    return CloudBoxInterval( localOrigin, localDirection, -0.5, 0.5, interval );
}

// Exact signed distance to the unit box, in local units; negative inside.
float CloudBoxSdf( float3 p ) {
    float3 q = abs( p ) - 0.5;

    return length( max( q, 0 ) ) + min( max( q.x, max( q.y, q.z ) ), 0 );
}

float3 CloudLocalPosition( CloudRecord cloud, float3 world ) {
    return mul( cloud.mWorldToLocal, float4( world, 1 ) ).xyz;
}

// Local position in metres: shapes and noise are authored at world frequencies.
float3 CloudMetres( CloudRecord cloud, float3 local ) {
    return local * cloud.mExtent.xyz;
}

// Box size relative to its shortest side. Profiles and distances use the shortest side as their
// unit, so a wide, thin sky layer keeps its vertical detail.
float3 CloudMetricExtent( CloudRecord cloud ) {
    return cloud.mExtent.xyz / max( min( cloud.mExtent.x, min( cloud.mExtent.y, cloud.mExtent.z ) ), kCloudEpsilon );
}

// Height in the box, 0 at the bottom and 1 at the top.
float CloudHeightFraction( float3 local ) {
    return saturate( local.y + 0.5 );
}
