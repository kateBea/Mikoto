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

// Bindings shared by the cloud compute passes, camera-ray reconstruction and the depth and
// aerial-perspective conventions of the trace, temporal and composite passes.

#pragma once

#include "base/Base.slang"
#include "base/Camera_Helpers.slang"
#include "base/Clouds_Lighting.slang"

struct CloudsParameters {
    Pointer mFrame;
    Pointer mCamera;
    uint mOutput;
    uint mMetadata;
    uint mInput;
    uint mInputMetadata;
    uint mHistory;
    uint mHistoryMetadata;
    uint mDepth;
    uint mVolume;
    uint mNear;
    uint mNearMetadata;
    uint mLayer;
};

MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) cloudOutputs;
MKT_DECLARE_TEXTURE_UAV( RWTexture3D<float4> ) cloudVolumeOutputs;
MKT_DECLARE_PUSH_CONSTANT( CloudsParameters, parameters );

CloudsFrameData LoadFrame() {
    return LoadCloudsFrame( parameters.mFrame );
}

// The view targets are half floats: their distances are kept in kilometres, within a half's range
// and with eleven significant bits at any distance.
static const float kCloudMetresPerUnit = 1000.0;

float StoreCloudDistance( float metres ) {
    return metres / kCloudMetresPerUnit;
}

float LoadCloudDistance( float stored ) {
    return stored * kCloudMetresPerUnit;
}

// The layer a march covers. Traced apart ( CloudTraceResolution::eNearQuarter ), the near layer
// ends at the layer distance and the far one starts there; otherwise one march covers everything.
static const uint kCloudLayerAll = 0u;
static const uint kCloudLayerNear = 1u;
static const uint kCloudLayerFar = 2u;

// The near layer traces one pixel of every block of this many pixels a side.
static const uint kCloudNearBlock = 4u;

bool HasNearCloudLayer( CloudsFrameData frame ) {
    return frame.mNearTraceSize.x > 0;
}

// The screen pixel a near-layer texel traces this frame.
uint2 CloudNearSamplePixel( CloudsFrameData frame, uint2 texel ) {
    return min( texel * kCloudNearBlock + frame.mNearSample, uint2( frame.mScreenSize ) - 1 );
}

// How well a sample belongs to a pixel, by the surfaces behind them:
// exp( -| d_sample - d_pixel | / max( 1 m, 1% of d_pixel ) ).
static const float kCloudDepthWeightMetres = 1.0;
static const float kCloudDepthWeightFraction = 0.01;

float CloudDepthWeight( float sampleSurface, float surface ) {
    return exp( -abs( sampleSurface - surface ) / max( kCloudDepthWeightMetres, surface * kCloudDepthWeightFraction ) );
}

// Catmull-Rom weights of the four texels around a sample at fraction f, per axis.
void CloudCatmullRomWeights( float2 f, out float2 w0, out float2 w1, out float2 w2, out float2 w3 ) {
    w0 = f * ( -0.5 + f * ( 1.0 - 0.5 * f ) );
    w1 = 1.0 + f * f * ( -2.5 + 1.5 * f );
    w2 = f * ( 0.5 + f * ( 2.0 - 1.5 * f ) );
    w3 = f * f * ( -0.5 + 0.5 * f );
}

// Distance along the camera ray to the opaque surface at a pixel. The far plane ( 0 with reversed
// depth, 1 otherwise ) is the sky: the march may run to its maximum distance.
static const float kCloudFarDepthTolerance = 1e-6;

float CloudSurfaceDistance( CloudsFrameData frame, CameraInfo camera, float2 uv, float depth ) {
    float4 nearClip = mul( camera.mProjection, float4( 0, 0, -camera.mPlanes.x, 1 ) );
    float farDepth = nearClip.z / nearClip.w > 0.5 ? 0 : 1;

    if ( abs( depth - farDepth ) < kCloudFarDepthTolerance ) {
        return frame.mMaxDistance;
    }

    float4 view = mul( camera.mInverseProjection, float4( uv.x * 2 - 1, 1 - uv.y * 2, depth, 1 ) );
    float3 point = view.xyz / view.w;
    float distance = camera.mProjection[3][3] != 0 ? abs( point.z ) : length( point );

    return min( frame.mMaxDistance, max( 0, distance ) );
}
