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

// The opening a lens diaphragm leaves: N straight blades that round towards a circle.
// Shared by the raster depth of field and the path tracer's thin lens, so both blur alike.

#pragma once

static const float kAperturePi = 3.141592653589793;

// Newton steps that invert the area integral; three leave less than 1e-5 of a radian.
static const uint kApertureNewtonSteps = 3;
static const float kMinimumBladeCount = 3.0;

struct Aperture {
    float mBladeCount;
    float mBladeCurvature;// 0 straight blades, 1 a circle
    float mBladeRotation; // radians
};

float GetApertureSector( Aperture aperture ) {
    return 2.0 * kAperturePi / max( aperture.mBladeCount, kMinimumBladeCount );
}

// The opening's radius at polar angle theta, relative to the enclosing unit disk. For N blades,
// sector s = 2 pi / N and the angle t from the middle of the nearest blade ( |t| <= s / 2 ):
//
//   r_polygon = cos( s / 2 ) / cos( t ),   r = lerp( r_polygon, 1, curvature )
//
// The polygon's edges are nearest the centre in the middle of a blade; curvature rounds them out.
float GetApertureRadius( float theta, Aperture aperture ) {
    float sector = GetApertureSector( aperture );
    float local = theta - aperture.mBladeRotation;
    local -= sector * floor( local / sector + 0.5 );

    float polygon = cos( 0.5 * sector ) / max( cos( local ), 1e-4 );

    return lerp( polygon, 1.0, saturate( aperture.mBladeCurvature ) );
}

// Twice the area swept from the middle of a blade to angle t. With r = a sec t + b, where
// a = ( 1 - curvature ) cos( s / 2 ) and b = curvature:
//
//   F( t ) = integral r^2 dt = a^2 tan t + 2 a b ln( sec t + tan t ) + b^2 t
float GetApertureSweep( float t, float a, float b ) {
    float tangent = tan( t );
    return a * a * tangent + 2.0 * a * b * log( rcp( cos( t ) ) + tangent ) + b * b * t;
}

// The opening's area as a fraction of the enclosing disk: 2 N halves of a blade, each F( s / 2 ) / 2,
// over pi.
float GetApertureArea( Aperture aperture ) {
    float halfSector = 0.5 * GetApertureSector( aperture );
    float curvature = saturate( aperture.mBladeCurvature );
    return GetApertureSweep( halfSector, ( 1.0 - curvature ) * cos( halfSector ), curvature ) / halfSector;
}

// Maps the unit square to a point spread evenly over the opening, in units of the enclosing disk.
// sample.x picks a blade, a side of its middle, and the angle t that leaves an even share of the
// area behind it: F( t ) = u F( s / 2 ), solved by Newton steps t -= ( F( t ) - u F( s / 2 ) ) / r( t )^2.
// sample.y picks the distance, r( t ) sqrt( u ), as on a disk.
float2 SampleAperture( float2 sample, Aperture aperture ) {
    float sector = GetApertureSector( aperture );
    float halfSector = 0.5 * sector;
    float curvature = saturate( aperture.mBladeCurvature );
    float a = ( 1.0 - curvature ) * cos( halfSector );
    float b = curvature;

    float scaled = sample.x * max( aperture.mBladeCount, kMinimumBladeCount );
    float blade = floor( scaled );
    float side = 2.0 * ( scaled - blade ) - 1.0;

    float target = abs( side ) * GetApertureSweep( halfSector, a, b );
    float t = abs( side ) * halfSector;

    for ( uint step = 0; step < kApertureNewtonSteps; ++step ) {
        float radius = a / cos( t ) + b;
        t = clamp( t - ( GetApertureSweep( t, a, b ) - target ) / ( radius * radius ), 0.0, halfSector );
    }

    float theta = aperture.mBladeRotation + blade * sector + ( side < 0.0 ? -t : t );
    return ( a / cos( t ) + b ) * sqrt( sample.y ) * float2( cos( theta ), sin( theta ) );
}
