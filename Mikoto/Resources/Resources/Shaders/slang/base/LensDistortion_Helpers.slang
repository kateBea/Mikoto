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

#ifndef MIKOTO_LENS_DISTORTION_HELPERS
#define MIKOTO_LENS_DISTORTION_HELPERS

// Lambers, Sommerhoff, Kolb, "Realistic Lens Distortion Rendering" (2018),
// image postprocessing approach, OpenCV radial/tangential camera model.
// http://wscg.zcu.cz/WSCG2018/2018-papers/!!_CSRN-2803-4.pdf
// https://www.cg.informatik.uni-siegen.de/publicationPDFbyID?ID=964
// Destination pixels are distorted coordinates. Invert the forward calibrated
// map to sample undistorted scene color; applying the forward map here would
// reverse barrel/pincushion behavior. Uncovered borders are explicitly black.
struct LensDistortionData {
    float4 mRadial;// k1, k2, k3, enabled.
    float4 mTangentialCenter;// p1, p2, cx, cy.
    float4 mFocalScale;// fx, fy, crop scale, padding.
};

static const uint kLensInverseIterations = 8;
static const float kLensMinimumJacobianDeterminant = 1e-6;
static const float kLensInverseTolerance = 0.0001;

float2 BrownConradyDistort( float2 point, LensDistortionData settings ) {
    float radiusSquared = dot( point, point );
    float radial = 1.0 + radiusSquared * ( settings.mRadial.x + radiusSquared * ( settings.mRadial.y + radiusSquared * settings.mRadial.z ) );
    float p1 = settings.mTangentialCenter.x;
    float p2 = settings.mTangentialCenter.y;
    return point * radial + float2(
        2.0 * p1 * point.x * point.y + p2 * ( radiusSquared + 2.0 * point.x * point.x ),
        p1 * ( radiusSquared + 2.0 * point.y * point.y ) + 2.0 * p2 * point.x * point.y );
}

bool GetLensDistortionUv( float2 destination, LensDistortionData settings, out float2 source ) {
    source = destination;
    if ( settings.mRadial.w == 0 ) {
        return true;
    }
    float2 focal = settings.mFocalScale.xy;
    float2 center = settings.mTangentialCenter.zw;
    float2 target = ( destination - center ) / focal;
    float2 point = target;
    for ( uint iteration = 0; iteration < kLensInverseIterations; ++iteration ) {
        float radiusSquared = dot( point, point );
        float radial = 1.0 + radiusSquared * ( settings.mRadial.x + radiusSquared * ( settings.mRadial.y + radiusSquared * settings.mRadial.z ) );
        float derivative = settings.mRadial.x + radiusSquared * ( 2.0 * settings.mRadial.y + 3.0 * radiusSquared * settings.mRadial.z );
        float p1 = settings.mTangentialCenter.x;
        float p2 = settings.mTangentialCenter.y;
        float xx = radial + 2.0 * point.x * point.x * derivative + 2.0 * p1 * point.y + 6.0 * p2 * point.x;
        float yy = radial + 2.0 * point.y * point.y * derivative + 6.0 * p1 * point.y + 2.0 * p2 * point.x;
        float xy = 2.0 * point.x * point.y * derivative + 2.0 * p1 * point.x + 2.0 * p2 * point.y;
        float determinant = xx * yy - xy * xy;
        if ( determinant <= kLensMinimumJacobianDeterminant ) {
            return false;// Folded/non-invertible calibration.
        }
        float2 error = BrownConradyDistort( point, settings ) - target;
        point -= float2( yy * error.x - xy * error.y, xx * error.y - xy * error.x ) / determinant;
    }
    if ( length( BrownConradyDistort( point, settings ) - target ) > kLensInverseTolerance ) {
        return false;
    }
    source = center + point * focal / settings.mFocalScale.z;
    return all( source >= 0.0 ) && all( source <= 1.0 );
}

#endif
