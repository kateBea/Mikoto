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

// Sampling ABI mirrors renderer::LensDistortionParameters.
struct LensDistortionData {
    float4 mCoefficients;// Artistic kx/ky/unused or calibrated k1/k2/k3; w enables.
    float4 mTangentialCenter;// p1, p2, UV center.
    float4 mScale;// Radius metric or focal scale, zoom, calibration flag.
};

static const uint kLensInverseIterations = 8;
static const float kLensMinimumJacobianDeterminant = 1e-6;
static const float kLensInverseTolerance = 0.0001;

// Brown-Conrady forward model on normalized image coordinates ( x, y ), r^2 = x^2 + y^2:
//
//   R  = 1 + k1 r^2 + k2 r^4 + k3 r^6
//   x' = x R + 2 p1 x y + p2 ( r^2 + 2 x^2 )
//   y' = y R + p1 ( r^2 + 2 y^2 ) + 2 p2 x y
float2 BrownConradyDistort( float2 point, LensDistortionData settings ) {
    float radiusSquared = dot( point, point );
    float radial = 1.0 + radiusSquared * ( settings.mCoefficients.x + radiusSquared * ( settings.mCoefficients.y + radiusSquared * settings.mCoefficients.z ) );
    float p1 = settings.mTangentialCenter.x;
    float p2 = settings.mTangentialCenter.y;

    return point * radial + float2(
        2.0 * p1 * point.x * point.y + p2 * ( radiusSquared + 2.0 * point.x * point.x ),
        p1 * ( radiusSquared + 2.0 * point.y * point.y ) + 2.0 * p2 * point.x * point.y );
}

// Source UV to sample for a destination pixel. Returns false where a calibrated
// lens has no inverse (folded or non-converging), so the caller can mask the pixel.
bool GetLensDistortionUv( float2 destination, LensDistortionData settings, out float2 source ) {
    source = destination;
    if ( settings.mCoefficients.w == 0 ) {
        return true;
    }

    float2 center = settings.mTangentialCenter.zw;

    if ( settings.mScale.w == 0.0 ) {
        // Artistic mode, a direct radial mapping per axis with o = ( uv - c ) / zoom:
        //
        //   source = c + o ( 1 + k_xy | o * m |^2 ),   m = mScale.xy, the radius metric
        //
        // Adapted from ycw/three-lens-distortion (MIT); Mikoto adds bounded coefficients,
        // aspect normalization and a CPU-fitted crop. No per-pixel inverse is needed.
        // https://github.com/ycw/three-lens-distortion/blob/main/src/LensDistortionShader.js
        float2 offset = ( destination - center ) / settings.mScale.z;
        float2 radiusPoint = offset * settings.mScale.xy;
        float radiusSquared = dot( radiusPoint, radiusPoint );
        source = center + offset * ( 1.0 + settings.mCoefficients.xy * radiusSquared );

        return true;
    }

    // Calibrated mode keeps the authored Brown-Conrady model and its direction, and
    // inverts it with Newton's method: solve f( p ) = t for t = ( uv - c ) / focal,
    //
    //   p <- p - J^-1 ( f( p ) - t ),   J = [ dx'/dx  dx'/dy ; dy'/dx  dy'/dy ]
    //
    // where, with D = k1 + 2 k2 r^2 + 3 k3 r^4 ( so dR/dx = 2 x D ),
    //
    //   dx'/dx = R + 2 x^2 D + 2 p1 y + 6 p2 x
    //   dy'/dy = R + 2 y^2 D + 6 p1 y + 2 p2 x
    //   dx'/dy = dy'/dx = 2 x y D + 2 p1 x + 2 p2 y
    //
    // Lambers et al., Realistic Lens Distortion Rendering (2018), postprocessing:
    // http://wscg.zcu.cz/WSCG2018/2018-papers/!!_CSRN-2803-4.pdf
    float2 focal = settings.mScale.xy;
    float2 target = ( destination - center ) / focal;
    float2 point = target;

    for ( uint iteration = 0; iteration < kLensInverseIterations; ++iteration ) {
        float radiusSquared = dot( point, point );
        float radial = 1.0 + radiusSquared * ( settings.mCoefficients.x + radiusSquared * ( settings.mCoefficients.y + radiusSquared * settings.mCoefficients.z ) );
        float derivative = settings.mCoefficients.x + radiusSquared * ( 2.0 * settings.mCoefficients.y + 3.0 * radiusSquared * settings.mCoefficients.z );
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

    source = center + point * focal / settings.mScale.z;
    // Check bounds after blending maps, so a partially weighted volume does
    // not mask pixels that are still covered by the final source coordinate.
    return true;
}

/*
Direct radial mapping reference: Copyright (c) 2021 ycw, MIT License.
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#endif
