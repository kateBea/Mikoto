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

// The RGB-to-spectrum table ( PBRT 4.6.6, after Jakob and Hanika, "A Low-Dimensional Function
// Space for Efficient Spectral Upsampling", 2019 ). For each table colour, Gauss-Newton finds the
// sigmoid polynomial s( u ) = S( c0 u^2 + c1 u + c2 ), u the wavelength mapped to [ 0, 1 ] over the
// visible range, whose colour under D65 matches the target in CIELAB:
//
//   rgb( c ) = integral M_XYZ->sRGB xyz_bar( lambda ) D65( lambda ) s( lambda ) d lambda
//   residual( c ) = Lab( rgb_target ) - Lab( rgb( c ) ),   c <- c - J^-1 residual
//
// The integral uses Simpson's 3/8 rule with three points per 5 nm CIE interval. PBRT's optimizer
// works in double precision with a finite-difference Jacobian; the GPU builds the table in float,
// so the Jacobian here is analytic:
//
//   d rgb / d c_i = integral T( lambda ) S'( x ) u^( 2 - i ),   S'( x ) = 1 / ( 2 ( 1 + x^2 )^( 3/2 ) )
//   d Lab / d rgb from L = 116 f( Y / Y_w ) - 16, a = 500 ( f( X / X_w ) - f( Y / Y_w ) ),
//                       b = 200 ( f( Y / Y_w ) - f( Z / Z_w ) ),  f( t ) = t^( 1/3 ) above ( 6/29 )^3
//
// Each column of the table ( one largest component, one x and y ) walks the brightness nodes up
// and down from a fifth of the range, starting each solve from its neighbour's solution, exactly
// as rgb2spec_opt does. Coefficients are stored for lambda in nm:
//
//   c0' = c0 k^2,   c1' = c1 k - 2 c0 lambda_min k^2,   c2' = c2 - c1 lambda_min k + c0 ( lambda_min k )^2,
//   k = 1 / ( lambda_max - lambda_min )

#pragma once

#include "Spectrum.slang"

// Quadrature points: three per CIE interval plus the last.
static const uint kFitQuadratureSamples = ( kCieTableSamples - 1 ) * 3 + 1;

// Simpson's 3/8 rule over consecutive triples of intervals: end points weigh 1, every third
// interior point 2, the others 3, all times 3/8 h.
static const float kSimpsonThreeEighths = 3.0 / 8.0;
static const float kSimpsonSharedWeight = 2.0;
static const float kSimpsonInteriorWeight = 3.0;

// Rgb2spec_opt's solver limits: iterations per colour, the squared CIELAB residual that counts
// as converged, and the coefficient magnitude it rescales beyond.
static const uint kFitMaxIterations = 15;
static const float kFitResidualTolerance = 1e-6;
static const float kFitMaxCoefficient = 200.0;

// Solves start at the brightness node a fifth of the way up ( rgb2spec_opt's res / 5 ).
static const uint kFitStartDivisor = 5;

// CIELAB ( CIE 15 ): the linear segment below ( 6/29 )^3, and the L, a, b scales.
static const float kLabDelta = 6.0 / 29.0;
static const float kLabOffset = 4.0 / 29.0;
static const float kLabLightnessScale = 116.0;
static const float kLabLightnessOffset = 16.0;
static const float kLabAScale = 500.0;
static const float kLabBScale = 200.0;

// Pivots below this leave the 3x3 Gauss-Newton system unsolved for that step.
static const float kFitMinPivot = 1e-20;

// Linear sRGB to XYZ ( D65 ), the inverse of kXyzToSrgb in Spectrum.slang.
static const float3 kSrgbToXyzRow0 = float3( 0.412453, 0.357580, 0.180423 );
static const float3 kSrgbToXyzRow1 = float3( 0.212671, 0.715160, 0.072169 );
static const float3 kSrgbToXyzRow2 = float3( 0.019334, 0.119193, 0.950227 );

/** CIE 1931 2-degree colour matching functions x_bar, y_bar, z_bar and CIE D65 at 5 nm from 360
 *  to 830 nm. D65 is divided by 10566.864, its integral against y_bar, so it has unit luminance. */
static const float4 kCieTable[kCieTableSamples] = {
    float4( 0.0001299, 3.917e-06, 0.0006061, 0.00441363682 ),
    float4( 0.0002321, 6.965e-06, 0.001086, 0.00467155629 ),
    float4( 0.0004149, 1.239e-05, 0.001946, 0.00492947576 ),
    float4( 0.0007416, 2.202e-05, 0.003486, 0.00482946501 ),
    float4( 0.001368, 3.9e-05, 0.006450001, 0.00472945426 ),
    float4( 0.002236, 6.4e-05, 0.01054999, 0.00495055108 ),
    float4( 0.004243, 0.00012, 0.02005001, 0.00517165736 ),
    float4( 0.00765, 0.000217, 0.03621, 0.00650159782 ),
    float4( 0.01431, 0.000396, 0.06785001, 0.00783154775 ),
    float4( 0.02319, 0.00064, 0.1102, 0.00824467883 ),
    float4( 0.04351, 0.00121, 0.2074, 0.00865781938 ),
    float4( 0.07763, 0.00218, 0.3713, 0.00874989022 ),
    float4( 0.13438, 0.004, 0.6456, 0.00884196105 ),
    float4( 0.21477, 0.0073, 1.0390501, 0.00852258532 ),
    float4( 0.2839, 0.0116, 1.3856, 0.00820321904 ),
    float4( 0.3285, 0.01684, 1.62296, 0.00906357837 ),
    float4( 0.34828, 0.023, 1.74706, 0.00992394716 ),
    float4( 0.34806, 0.0298, 1.7826, 0.010498479 ),
    float4( 0.3362, 0.038, 1.77211, 0.0110731055 ),
    float4( 0.3187, 0.048, 1.7441, 0.011111149 ),
    float4( 0.2908, 0.06, 1.6692, 0.0111491924 ),
    float4( 0.2511, 0.0739, 1.5281, 0.0110095105 ),
    float4( 0.19536, 0.09098, 1.28764, 0.0108699232 ),
    float4( 0.1421, 0.1126, 1.0419, 0.0109201746 ),
    float4( 0.09564, 0.13902, 0.8129501, 0.010970426 ),
    float4( 0.05795001, 0.1693, 0.6162, 0.0106339024 ),
    float4( 0.03201, 0.20802, 0.46518, 0.0102973787 ),
    float4( 0.0147, 0.2586, 0.3533, 0.0103230249 ),
    float4( 0.0049, 0.323, 0.272, 0.0103487657 ),
    float4( 0.0024, 0.4073, 0.2123, 0.0102753286 ),
    float4( 0.0093, 0.503, 0.1582, 0.0102018915 ),
    float4( 0.0291, 0.6082, 0.1117, 0.0100593705 ),
    float4( 0.06327, 0.71, 0.07824999, 0.0099168495 ),
    float4( 0.1096, 0.7932, 0.05725001, 0.0100539763 ),
    float4( 0.1655, 0.862, 0.04216, 0.0101911977 ),
    float4( 0.2257499, 0.9148501, 0.02984, 0.0100358063 ),
    float4( 0.2904, 0.954, 0.0203, 0.00988041485 ),
    float4( 0.3597, 0.9803, 0.0134, 0.00986338046 ),
    float4( 0.4334499, 0.9949501, 0.008749999, 0.00984644072 ),
    float4( 0.5120501, 1, 0.005749999, 0.00965499319 ),
    float4( 0.5945, 0.995, 0.0039, 0.00946354566 ),
    float4( 0.6784, 0.9786, 0.002749999, 0.00929008833 ),
    float4( 0.7621, 0.952, 0.0021, 0.009116631 ),
    float4( 0.8425, 0.9154, 0.0018, 0.00909078606 ),
    float4( 0.9163, 0.87, 0.001650001, 0.00906494112 ),
    float4( 0.9786, 0.8163, 0.0014, 0.00872887168 ),
    float4( 1.0263, 0.757, 0.0011, 0.00839280225 ),
    float4( 1.0567, 0.6949, 0.001, 0.00845529004 ),
    float4( 1.0622, 0.631, 0.0008, 0.00851777783 ),
    float4( 1.0456, 0.5668, 0.0006, 0.00849851006 ),
    float4( 1.0026, 0.503, 0.00034, 0.00847925174 ),
    float4( 0.9384, 0.4412, 0.00024, 0.00838932913 ),
    float4( 0.8544499, 0.381, 0.00019, 0.00829940652 ),
    float4( 0.7514, 0.321, 0.0001, 0.00809072587 ),
    float4( 0.6424, 0.265, 4.999999e-05, 0.00788205469 ),
    float4( 0.5419, 0.217, 3e-05, 0.00790148335 ),
    float4( 0.4479, 0.175, 2e-05, 0.00792091201 ),
    float4( 0.3608, 0.1382, 1e-05, 0.00774714238 ),
    float4( 0.2835, 0.107, 0, 0.00757337276 ),
    float4( 0.2187, 0.0816, 0, 0.00758225903 ),
    float4( 0.1649, 0.061, 0, 0.0075911453 ),
    float4( 0.1212, 0.04458, 0, 0.00768877123 ),
    float4( 0.0874, 0.032, 0, 0.00778639717 ),
    float4( 0.0636, 0.0232, 0, 0.00759742909 ),
    float4( 0.04677, 0.017, 0, 0.00740846101 ),
    float4( 0.0329, 0.01192, 0, 0.0070032793 ),
    float4( 0.0227, 0.00821, 0, 0.00659810706 ),
    float4( 0.01584, 0.005723, 0, 0.00668743347 ),
    float4( 0.01135916, 0.004102, 0, 0.00677675988 ),
    float4( 0.008110916, 0.002929, 0, 0.00690640099 ),
    float4( 0.005790346, 0.002091, 0, 0.00703605156 ),
    float4( 0.004109457, 0.001484, 0, 0.00643298712 ),
    float4( 0.002899327, 0.001047, 0, 0.00582992267 ),
    float4( 0.00204919, 0.00074, 0, 0.00622178917 ),
    float4( 0.001439971, 0.00052, 0, 0.00661365567 ),
    float4( 0.0009999493, 0.0003611, 0, 0.0068597741 ),
    float4( 0.0006900786, 0.0002492, 0, 0.00710589253 ),
    float4( 0.0004760213, 0.0001719, 0, 0.00656200363 ),
    float4( 0.0003323011, 0.00012, 0, 0.0060181242 ),
    float4( 0.0002348261, 8.48e-05, 0, 0.00520546114 ),
    float4( 0.0001661505, 6e-05, 0, 0.00439280755 ),
    float4( 0.000117413, 4.24e-05, 0, 0.00535748354 ),
    float4( 8.307527e-05, 3e-05, 0, 0.00632215953 ),
    float4( 5.870652e-05, 2.12e-05, 0, 0.00616020988 ),
    float4( 4.150994e-05, 1.499e-05, 0, 0.00599826022 ),
    float4( 2.935326e-05, 1.06e-05, 0, 0.00604184931 ),
    float4( 2.067383e-05, 7.4657e-06, 0, 0.0060854384 ),
    float4( 1.455977e-05, 5.2578e-06, 0, 0.00585584332 ),
    float4( 1.025398e-05, 3.7029e-06, 0, 0.0056262577 ),
    float4( 7.221456e-06, 2.6078e-06, 0, 0.00527170596 ),
    float4( 5.085868e-06, 1.8366e-06, 0, 0.00491716369 ),
    float4( 3.581652e-06, 1.2934e-06, 0, 0.00517654055 ),
    float4( 2.522525e-06, 9.1093e-07, 0, 0.00543591741 ),
    float4( 1.776509e-06, 6.4153e-07, 0, 0.00557180446 ),
    float4( 1.251141e-06, 4.5181e-07, 0, 0.00570770098 )
};

// Jakob and Hanika's cie_interp: the CIE row linearly interpolated at lambda.
float4 InterpolateCieTable( float lambda ) {
    float position = clamp( ( lambda - kVisibleLambdaMin ) / kCieTableSpacing, 0.0, float( kCieTableSamples - 1 ) );
    uint index = min( uint( position ), kCieTableSamples - 2u );
    return lerp( kCieTable[index], kCieTable[index + 1u], position - float( index ) );
}

/** One quadrature point k: its weight T_k = w_k M_XYZ->sRGB xyz_bar D65, and through `white` its
 *  share w_k xyz_bar D65 of the reference white. */
float3 GetFitQuadraturePoint( uint k, out float3 white ) {
    float spacing = ( kVisibleLambdaMax - kVisibleLambdaMin ) / float( kFitQuadratureSamples - 1 );
    float4 cie = InterpolateCieTable( kVisibleLambdaMin + float( k ) * spacing );
    float weight = kSimpsonThreeEighths * spacing;

    if ( k != 0 && k != kFitQuadratureSamples - 1 ) {
        weight *= ( k - 1 ) % 3 == 2 ? kSimpsonSharedWeight : kSimpsonInteriorWeight;
    }

    float3 xyz = cie.xyz * cie.w * weight;
    white = xyz;
    return float3( dot( kXyzToSrgbRow0, xyz ), dot( kXyzToSrgbRow1, xyz ), dot( kXyzToSrgbRow2, xyz ) );
}

/** Where the fit reads its quadrature: the GPU keeps it in group-shared memory. */
interface IFitQuadrature {
    // T_k ( GetFitQuadraturePoint ).
    float3 Weight( uint k );

    // The integral of xyz_bar D65, CIELAB's reference white.
    float3 White();
};

// CIELAB's f( t ) and its derivative.
float LabCurve( float t ) {
    return t > kLabDelta * kLabDelta * kLabDelta ? pow( t, 1.0 / 3.0 ) : t / ( 3.0 * kLabDelta * kLabDelta ) + kLabOffset;
}

float LabCurveDerivative( float t ) {
    return t > kLabDelta * kLabDelta * kLabDelta ? 1.0 / ( 3.0 * pow( t, 2.0 / 3.0 ) ) : 1.0 / ( 3.0 * kLabDelta * kLabDelta );
}

float3 RgbToLab( float3 rgb, float3 white ) {
    float3 t = float3( dot( kSrgbToXyzRow0, rgb ), dot( kSrgbToXyzRow1, rgb ), dot( kSrgbToXyzRow2, rgb ) ) / white;
    float3 f = float3( LabCurve( t.x ), LabCurve( t.y ), LabCurve( t.z ) );
    return float3( kLabLightnessScale * f.y - kLabLightnessOffset, kLabAScale * ( f.x - f.y ), kLabBScale * ( f.y - f.z ) );
}

// d Lab / d rgb, rows L, a, b.
float3x3 RgbToLabJacobian( float3 rgb, float3 white ) {
    float3 t = float3( dot( kSrgbToXyzRow0, rgb ), dot( kSrgbToXyzRow1, rgb ), dot( kSrgbToXyzRow2, rgb ) ) / white;
    float3 dX = kSrgbToXyzRow0 * ( LabCurveDerivative( t.x ) / white.x );
    float3 dY = kSrgbToXyzRow1 * ( LabCurveDerivative( t.y ) / white.y );
    float3 dZ = kSrgbToXyzRow2 * ( LabCurveDerivative( t.z ) / white.z );
    return float3x3( kLabLightnessScale * dY, kLabAScale * ( dX - dY ), kLabBScale * ( dY - dZ ) );
}

/** The colour of the sigmoid polynomial c ( u in [ 0, 1 ] ) and its derivatives d rgb / d c, as
 *  columns i = 0, 1, 2 for c0, c1, c2. */
float3 EvaluateFitColor<Q : IFitQuadrature>( Q quadrature, float3 c, out float3x3 jacobian ) {
    float3 rgb = float3( 0.0 );
    float3 d0 = float3( 0.0 );
    float3 d1 = float3( 0.0 );
    float3 d2 = float3( 0.0 );

    for ( uint k = 0; k < kFitQuadratureSamples; ++k ) {
        float u = float( k ) / float( kFitQuadratureSamples - 1 );
        float x = ( c.x * u + c.y ) * u + c.z;
        float onePlusSquare = 1.0 + x * x;
        float slope = 0.5 / ( onePlusSquare * sqrt( onePlusSquare ) );
        float3 weight = quadrature.Weight( k );

        rgb += weight * SigmoidOfPolynomial( x );
        d2 += weight * slope;
        d1 += weight * ( slope * u );
        d0 += weight * ( slope * u * u );
    }

    jacobian = float3x3( d0.x, d1.x, d2.x, d0.y, d1.y, d2.y, d0.z, d1.z, d2.z );
    return rgb;
}

// Solves A x = b by Gaussian elimination with partial pivoting; false if A is singular.
bool SolveLinear3( float3x3 a, float3 b, out float3 x ) {
    x = float3( 0.0 );

    for ( uint column = 0; column < 3; ++column ) {
        uint pivot = column;

        for ( uint row = column + 1; row < 3; ++row ) {
            pivot = abs( a[row][column] ) > abs( a[pivot][column] ) ? row : pivot;
        }

        if ( abs( a[pivot][column] ) < kFitMinPivot ) {
            return false;
        }

        float3 rowA = a[column];
        a[column] = a[pivot];
        a[pivot] = rowA;
        float rowB = b[column];
        b[column] = b[pivot];
        b[pivot] = rowB;

        for ( uint row = column + 1; row < 3; ++row ) {
            float factor = a[row][column] / a[column][column];
            a[row] -= factor * a[column];
            b[row] -= factor * b[column];
        }
    }

    for ( int row = 2; row >= 0; --row ) {
        float sum = b[row];

        for ( uint column = uint( row ) + 1; column < 3; ++column ) {
            sum -= a[row][column] * x[column];
        }

        x[row] = sum / a[row][row];
    }

    return true;
}

/** Rgb2spec_opt's gauss_newton: refines c ( for u in [ 0, 1 ] ) towards rgb. */
float3 FitSigmoidPolynomial<Q : IFitQuadrature>( Q quadrature, float3 rgb, float3 c ) {
    float3 white = quadrature.White();
    float3 target = RgbToLab( rgb, white );

    for ( uint iteration = 0; iteration < kFitMaxIterations; ++iteration ) {
        float3x3 colorJacobian;
        float3 fitted = EvaluateFitColor( quadrature, c, colorJacobian );
        float3 residual = target - RgbToLab( fitted, white );

        // residual = Lab( target ) - Lab( rgb( c ) ) has the Jacobian -d Lab / d c, so the Newton step
        // c - J^-1 residual is c + ( d Lab / d c )^-1 residual.
        float3x3 labJacobian = mul( RgbToLabJacobian( fitted, white ), colorJacobian );
        float3 step;

        if ( !SolveLinear3( labJacobian, residual, step ) ) {
            break;
        }

        c += step;
        float largest = max( c.x, max( c.y, c.z ) );

        if ( largest > kFitMaxCoefficient ) {
            c *= kFitMaxCoefficient / largest;
        }

        if ( dot( residual, residual ) < kFitResidualTolerance ) {
            break;
        }
    }

    return c;
}

// The coefficients for lambda in nm, from those for u = ( lambda - lambda_min ) k.
float3 ToWavelengthCoefficients( float3 c ) {
    float k = 1.0 / ( kVisibleLambdaMax - kVisibleLambdaMin );
    float offset = kVisibleLambdaMin * k;
    return float3( c.x * k * k, c.y * k - 2.0 * c.x * offset * k, c.z - c.y * offset + c.x * offset * offset );
}

// The colour of table cell ( largest component, brightness node z, y, x ).
float3 GetTableColor( uint maxComponent, uint z, uint y, uint x ) {
    float brightness = RgbToSpectrumNode( z );
    float3 rgb;
    rgb[maxComponent] = brightness;
    rgb[( maxComponent + 1u ) % 3u] = float( x ) / float( kRgbToSpectrumResolution - 1 ) * brightness;
    rgb[( maxComponent + 2u ) % 3u] = float( y ) / float( kRgbToSpectrumResolution - 1 ) * brightness;
    return rgb;
}

/** Where the fit writes each cell's coefficients ( for lambda in nm ). */
interface IFitStore {
    void Store( uint maxComponent, uint z, uint y, uint x, float3 coefficients );
};

/** Fits one table column: every brightness node of ( maxComponent, y, x ), upwards and then
 *  downwards from the start node, each from the previous solution. */
void FitTableColumn<Q : IFitQuadrature, S : IFitStore>( Q quadrature, S store, uint maxComponent, uint y, uint x ) {
    uint start = kRgbToSpectrumResolution / kFitStartDivisor;
    float3 c = float3( 0.0 );

    for ( uint z = start; z < kRgbToSpectrumResolution; ++z ) {
        c = FitSigmoidPolynomial( quadrature, GetTableColor( maxComponent, z, y, x ), c );
        store.Store( maxComponent, z, y, x, ToWavelengthCoefficients( c ) );
    }

    c = float3( 0.0 );

    for ( int z = int( start ); z >= 0; --z ) {
        c = FitSigmoidPolynomial( quadrature, GetTableColor( maxComponent, uint( z ), y, x ), c );
        store.Store( maxComponent, uint( z ), y, x, ToWavelengthCoefficients( c ) );
    }
}
