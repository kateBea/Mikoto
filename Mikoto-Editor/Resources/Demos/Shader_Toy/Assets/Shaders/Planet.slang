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

// A planet with seas, land, clouds and air, made of noise. Drag to turn it.

#include "ShaderToy.slang"

float getChance( vec3 cell ) {
    return fract( sin( dot( cell, vec3( 127.1, 311.7, 74.7 ) ) ) * 43758.5453 );
}

float getNoise( vec3 p ) {
    vec3 cell = floor( p );
    vec3 f = fract( p );
    f = f * f * ( 3.0 - 2.0 * f );
    vec2 e = vec2( 1.0, 0.0 );
    vec4 low = vec4( getChance( cell ), getChance( cell + e.xyy ), getChance( cell + e.yxy ), getChance( cell + e.xxy ) );
    vec4 high = vec4( getChance( cell + e.yyx ), getChance( cell + e.xyx ), getChance( cell + e.yxx ), getChance( cell + e.xxx ) );
    vec4 at = mix( low, high, f.z );
    return mix( mix( at.x, at.y, f.x ), mix( at.z, at.w, f.x ), f.y );
}

float getLayers( vec3 p, int count ) {
    float sum = 0.0;
    float share = 0.5;

    for ( int i = 0; i < count; ++i ) {
        sum += share * getNoise( p );
        p = p.yzx * 2.03 + 11.3;
        share *= 0.5;
    }

    return sum;
}

float getLand( vec3 p ) {
    return getLayers( p * 1.7 + 0.5 * getLayers( p * 3.0, 3 ), 7 );
}

float getClouds( vec3 p ) {
    vec3 q = p * vec3( 2.2, 3.4, 2.2 ) + vec3( iTime * 0.02, 0.0, 0.0 );
    return smoothstep( 0.52, 0.80, getLayers( q + 0.9 * getLayers( q * 1.4 + 5.0, 4 ), 6 ) );
}

vec3 turnAround( vec3 p, float angle ) {
    p.xz = mat2( cos( angle ), sin( angle ), -sin( angle ), cos( angle ) ) * p.xz;
    return p;
}

void mainImage( out vec4 fragColor, in vec2 fragCoord ) {
    vec2 p = ( 2.0 * fragCoord - iResolution.xy ) / iResolution.y;
    vec3 eye = vec3( 0.0, 0.0, -3.3 );
    vec3 direction = normalize( vec3( p, 2.35 ) );
    vec3 sun = normalize( vec3( -0.75, 0.38, -0.50 ) );

    // Stars behind everything.
    vec2 cell = floor( p * 48.0 );
    float chance = getChance( vec3( cell, 1.0 ) );
    vec2 off = fract( p * 48.0 ) - 0.5 - 0.3 * vec2( sin( chance * 50.0 ), cos( chance * 80.0 ) );
    vec3 color = step( 0.93, chance ) * exp( -80.0 * dot( off, off ) ) * vec3( 0.75, 0.85, 1.0 );

    float half = dot( eye, direction );
    vec3 closest = eye - direction * half;
    float away = length( closest );
    float inside = half * half - dot( eye, eye ) + 1.0;

    if ( inside > 0.0 ) {
        vec3 normal = eye + direction * ( -half - sqrt( inside ) );
        float tip = 0.35 + 2.0 * iDrag.y;
        vec3 place = normal;
        place.yz = mat2( cos( tip ), sin( tip ), -sin( tip ), cos( tip ) ) * place.yz;
        place = turnAround( place, iTime * 0.06 + 6.2831 * iDrag.x );

        float land = getLand( place );
        float shore = smoothstep( 0.500, 0.508, land );
        float cold = smoothstep( 0.76, 0.92, abs( place.y ) + 0.25 * ( land - 0.5 ) );

        // Hills: what the land does a little closer to the sun.
        vec3 toSun = sun;
        toSun.yz = mat2( cos( tip ), sin( tip ), -sin( tip ), cos( tip ) ) * toSun.yz;
        toSun = turnAround( toSun, iTime * 0.06 + 6.2831 * iDrag.x );
        float slope = ( land - getLand( normalize( place + 0.012 * toSun ) ) ) * shore;

        vec3 sea = mix( vec3( 0.010, 0.045, 0.14 ), vec3( 0.02, 0.22, 0.30 ), smoothstep( 0.42, 0.50, land ) );
        vec3 earth = mix( vec3( 0.07, 0.18, 0.05 ), vec3( 0.42, 0.32, 0.17 ), smoothstep( 0.52, 0.66, land + 0.18 * ( 0.45 - abs( place.y ) ) ) );
        earth = mix( earth, vec3( 0.75, 0.74, 0.72 ), smoothstep( 0.68, 0.74, land ) );
        vec3 ground = mix( mix( sea, earth, shore ), vec3( 0.88, 0.92, 0.96 ), cold );

        float day = dot( normal, sun );
        float lit = smoothstep( -0.10, 0.25, day ) * max( day + 0.12, 0.0 );
        float clouds = getClouds( place );
        float shade = getClouds( normalize( place + 0.030 * toSun ) );

        color = ground * lit * ( 1.0 + 9.0 * slope ) * ( 1.0 - 0.55 * shade );
        color += vec3( 1.0, 0.85, 0.6 ) * 0.75 * pow( max( dot( reflect( direction, normal ), sun ), 0.0 ), 30.0 ) * ( 1.0 - shore ) * ( 1.0 - clouds ) * lit;

        // At night people switch their lamps on.
        float lamps = smoothstep( 0.60, 0.80, getLayers( place * 26.0, 3 ) ) * shore * ( 1.0 - cold ) * smoothstep( 0.66, 0.54, land );
        color += vec3( 1.0, 0.58, 0.22 ) * 1.6 * lamps * smoothstep( 0.05, -0.18, day ) * ( 1.0 - 0.8 * clouds );

        vec3 white = mix( vec3( 1.0, 0.55, 0.32 ), vec3( 1.0 ), smoothstep( 0.0, 0.35, day ) );
        color = mix( color, white * ( lit * 1.05 + 0.006 ), 0.92 * clouds );

        // Air, which is thickest at the edge.
        float edge = pow( 1.0 - max( dot( normal, -direction ), 0.0 ), 3.2 );
        color += vec3( 0.28, 0.55, 1.0 ) * ( 0.10 + 1.15 * edge ) * lit;
    }

    float rim = exp( -26.0 * max( away - 1.0, 0.0 ) ) * smoothstep( 0.985, 1.005, away );
    color += vec3( 0.25, 0.52, 1.0 ) * 1.1 * rim * smoothstep( -0.35, 0.7, dot( normalize( closest ), sun ) );
    fragColor = vec4( pow( 1.0 - exp( -1.9 * color ), vec3( 0.6 ) ), 1.0 );
}
