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

#ifndef MIKOTO_EXPOSURE_HELPERS
#define MIKOTO_EXPOSURE_HELPERS

#include "Base.slang"
#include "Memory_Helpers.slang"

static const uint kExposureHistogramBins = 256;
static const uint kExposureHistogramGroupSize = 16;
static const float kExposureMeterCalibration = 12.5;
static const float kExposureSaturationCalibration = 0.78;
// Match scene::ExposureMetering; bin zero excludes black, bins 1..255 meter light.
static const uint kExposureCenterWeightedHistogram = 1;
static const uint kExposurePhysicalCamera = 2;
static const uint kExposureInteriorBins = kExposureHistogramBins - 2;

struct ExposureParameters {
    Pointer mHistogram;
    Pointer mHistory;
    uint mSource;
    uint mWidth;
    uint mHeight;
    uint mEnabled;
    uint mMetering;
    uint mReset;
    float mMinimumLog;
    float mLogRange;
    float mLowPercentile;
    float mHighPercentile;
    float mMinimumEv;
    float mMaximumEv;
    float mCompensation;
    float mMiddleGrey;
    float mDeltaTime;
    float mSpeedUp;
    float mSpeedDown;
    float mAperture;
    float mShutterSeconds;
    float mIso;
    float mLensTransmission;
    float mPreExposure;// the radiance's fixed scale ( kPhotometricScale ): shader units = nits × mPreExposure
    float mPerceivedLightness;// 0 meters luminance, 1 how bright colours look ( Lightness.slang )
    uint mPadding;
};

// Physical camera exposure value at ISO 100 for aperture N, shutter time t and sensitivity S:
//
//   EV100 = log2( N^2 / t * 100 / S )
//
// The saturation-based exposure scale is then H = q / ( 2^( EV100 - compensation ) * 0.78 ),
// with q the lens transmission (kExposureSaturationCalibration = 0.78). Auto exposure
// meters the average luminance L instead: EV100 = log2( L * 100 / K ), K = 12.5.
// Luminance is metered in nits, so EV100 is a real camera's: rendered radiance carries a fixed
// pre-exposure p ( kPhotometricScale ), divided out before metering ( L = L_shader / p ) and folded into
// the exposure the tone mapper applies to shader units ( H / p ).
// PBRT supplies the physical camera measurement model (aperture, shutter, ISO),
// not a post-process auto-metering implementation.
// https://google.github.io/filament/main/filament.html#imagingpipeline/physicallybasedcamera/exposure
// https://pbr-book.org/4ed/Cameras_and_Film/Film_and_Imaging
// https://placeholderart.wordpress.com/2014/12/15/implementing-a-physically-based-camera-automatic-exposure/
float GetPhysicalCameraEv100( ExposureParameters p ) {
    return log2( p.mAperture * p.mAperture / p.mShutterSeconds * 100.0 / p.mIso );
}

#endif
