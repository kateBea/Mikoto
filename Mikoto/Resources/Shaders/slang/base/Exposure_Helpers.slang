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
static const uint kExposureInteriorBins = kExposureHistogramBins - 2;

// The histogram's span in log2 nits: starlight to well above the sun on white paper.
static const float kExposureMinimumLog = -12.0;
static const float kExposureLogRange = 32.0;

// A reflected-light meter reads L = 2^EV * 12.5 / 100 nits ( ISO 2720 ). scene::GetExposureScale does the same.
static const float kExposureMeterCalibration = 12.5;
static const float kExposureMiddleGrey = 0.18;

// scene::ExposureSettings::mNightAndDay: stops at EV -4, 0, 4, 8, 12 and 16.
static const uint kNightAndDayPoints = 6;
static const float kNightAndDayFirstEv = -4.0;
static const float kNightAndDayEvStep = 4.0;

struct ExposureParameters {
    Pointer mHistogram;
    Pointer mHistory;

    uint mSource;
    uint mWidth;
    uint mHeight;
    uint mReset;

    uint mCenterWeighted;
    float mLowPercentile;
    float mHighPercentile;
    float mPerceivedLightness;// 0 meters luminance, 1 how bright colours look ( Lightness.slang )

    float mMinimumEv;
    float mMaximumEv;
    float mCompensation;
    float mPreExposure;// the radiance's fixed scale ( kPhotometricScale ): shader units = nits × mPreExposure

    float mDeltaTime;
    float mSpeedUp;
    float mSpeedDown;
    uint mPadding;

    float4 mNightAndDay;    // stops at the first four points
    float2 mNightAndDayRest;// and the last two
};

float GetExposureScale( float ev, float compensation, float preExposure ) {
    return kExposureMiddleGrey * 100.0 / kExposureMeterCalibration * exp2( compensation - ev ) / preExposure;
}

#endif
