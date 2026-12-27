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


// What the pass that traces the suns' shadows needs beside the scene ( SunShadowRays_Comp, renderer/SunShadowModule ).

#pragma once

static const uint kSunLayers = 2;

struct SunShadowRay {
    float3 mToLight;
    float mTangent; // of half the angle that the sun takes in the sky
    uint mOutput;   // R visibility, G the width of the shadow's edge in pixels
    uint mPadding0;
    uint mPadding1;
    uint mPadding2;
};

struct SunShadowRayFrame {
    uint64_t mCamera;
    uint mDepth;
    uint mCount;  // suns
    uint mSamples;// rays for each sun and pixel
    uint mFrame;
    uint2 mSize;
    uint mMeshDistance;
    uint mPadding[3];
    SunShadowRay mSuns[kSunLayers];
};
