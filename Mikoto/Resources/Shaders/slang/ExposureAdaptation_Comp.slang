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

#include "base/Exposure_Helpers.slang"

MKT_DECLARE_PUSH_CONSTANT( ExposureParameters, parameters );
groupshared float mCumulative[kExposureHistogramBins];
groupshared float mWeightedLog[kExposureHistogramBins];
groupshared float mWeights[kExposureHistogramBins];

// Percentile clipping follows UE's middle-grey histogram interpretation;
// temporal filtering uses Hennessy's exponential adaptation, independently of FPS.
// https://www.unrealengine.com/tech-blog/how-epic-games-is-handling-auto-exposure-in-4-25
// https://placeholderart.wordpress.com/2014/12/15/implementing-a-physically-based-camera-automatic-exposure/
// History belongs to this renderer/view and is advanced only by this GPU pass.
[shader( "compute" )]
[numthreads( kExposureHistogramBins, 1, 1 )]
void main( uint index : SV_GroupIndex ) {
    if ( parameters.mEnabled == 0 ) {
        if ( index == 0 ) {
            StoreBufferValue<float4>( parameters.mHistory, 0, float4( 0.0, 0.0, 1.0, 0.0 ) );
        }
        return;
    }
    if ( parameters.mMetering == kExposurePhysicalCamera ) {
        if ( index == 0 ) {
            float ev = clamp( GetPhysicalCameraEv100( parameters ), parameters.mMinimumEv, parameters.mMaximumEv );
            float exposure = exp2( parameters.mCompensation - ev ) * parameters.mLensTransmission / kExposureSaturationCalibration / parameters.mPreExposure;
            StoreBufferValue<float4>( parameters.mHistory, 0, float4( ev, ev, exposure, 0.0 ) );
        }
        return;
    }
    float count = index == 0 ? 0.0 : float( ( ( BufferReference<uint> )parameters.mHistogram )[index] );
    mCumulative[index] = count;
    GroupMemoryBarrierWithGroupSync();
    for ( uint offset = 1; offset < kExposureHistogramBins; offset <<= 1 ) {
        float previous = index >= offset ? mCumulative[index - offset] : 0.0;
        GroupMemoryBarrierWithGroupSync();
        mCumulative[index] += previous;
        GroupMemoryBarrierWithGroupSync();
    }
    float total = mCumulative[kExposureHistogramBins - 1];
    float low = total * parameters.mLowPercentile;
    float high = total * parameters.mHighPercentile;
    float before = mCumulative[index] - count;
    float weight = max( 0.0, min( mCumulative[index], high ) - max( before, low ) );
    float binCenter = index == kExposureHistogramBins - 1 ? 1.0 : ( float( index ) - 0.5 ) / float( kExposureInteriorBins );
    mWeightedLog[index] = weight * ( parameters.mMinimumLog + binCenter * parameters.mLogRange );
    mWeights[index] = weight;
    GroupMemoryBarrierWithGroupSync();
    for ( uint stride = kExposureHistogramBins / 2; stride > 0; stride >>= 1 ) {
        if ( index < stride ) {
            mWeightedLog[index] += mWeightedLog[index + stride];
            mWeights[index] += mWeights[index + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if ( index == 0 ) {
        // This is a storage read/modify/write, matching the graph's eWrite
        // declaration and the paired UAV descriptor in the D3D12 backend.
        float4 previous = parameters.mReset != 0 ? float4( 0.0, 0.0, 1.0, 0.0 ) : LoadRWBufferValue<float4>( parameters.mHistory, 0 );
        if ( mWeights[0] == 0.0 ) {
            StoreBufferValue<float4>( parameters.mHistory, 0, previous );
            return;// A black/empty frame must not drive exposure toward infinity.
        }
        float luminance = exp2( mWeightedLog[0] / mWeights[0] );
        float targetEv = clamp( log2( luminance * 100.0 / kExposureMeterCalibration ), parameters.mMinimumEv, parameters.mMaximumEv );
        float speed = targetEv > previous.x ? parameters.mSpeedUp : parameters.mSpeedDown;
        float blend = 1.0 - exp( -parameters.mDeltaTime * speed );
        float ev = clamp( parameters.mReset != 0 ? targetEv : lerp( previous.x, targetEv, blend ),
            parameters.mMinimumEv, parameters.mMaximumEv );
        // Metered EV follows the standard reflected-light calibration. The key
        // converts that EV back to unitless middle grey; compensation is in stops.
        float exposure = parameters.mMiddleGrey * 100.0 / kExposureMeterCalibration * exp2( parameters.mCompensation - ev ) / parameters.mPreExposure;
        StoreBufferValue<float4>( parameters.mHistory, 0, float4( ev, targetEv, exposure, luminance ) );
    }
}
