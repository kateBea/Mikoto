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

// Why the room goes dark around something bright
//
// A camera has one exposure for the whole picture. When something bright fills it, the exposure goes down so that this
// doesn't burn out, and everything else gets darker with it, although the same light falls on it as before. Our eyes hide
// this from us: they see a wider range, and adapt again wherever we look. A flash adds to it. Its light falls with the
// square of the distance, so what is behind the subject gets little of it.
//
// Automatic exposure does what the camera does: ExposureHistogram_Comp measures the picture, and ExposureAdaptation_Comp
// turns that into its exposure over time. Local exposure ( "Hold back highlights", "Lift shadows" ) goes a little of the
// way back to what the eye sees.
//
// Cameras and eyes: https://fstoppers.com/education/why-cameras-still-cannot-see-what-your-eyes-see-903659
// Dark backgrounds with a flash: https://petapixel.com/2015/05/20/achieving-black-backgrounds-in-macro-photos
// Light falls off, with numbers: https://scantips.com/lights/flashbasics1.html
// BeamNG docs: https://documentation.beamng.com/modding/lighting/exposure/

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
    uint mSurfaceColors;// what raster leaves of each pixel's surface ( SurfaceGuides.slang )

    float4 mNightAndDay;    // stops at the first four points
    float2 mNightAndDayRest;// and the last two
};

// Pixels darker than this, in nits, are black to the meter: 0.01, or less for views that adapt to darker scenes.
float GetDarkestMetered( float minimumEv ) {
    static const float kDarkest = 0.01;
    static const float kStopsBelow = 1.66;
    return min( kDarkest, exp2( minimumEv - kStopsBelow ) * kExposureMeterCalibration / 100.0 );
}

float GetExposureScale( float ev, float compensation, float preExposure ) {
    return kExposureMiddleGrey * 100.0 / kExposureMeterCalibration * exp2( compensation - ev ) / preExposure;
}

#endif
