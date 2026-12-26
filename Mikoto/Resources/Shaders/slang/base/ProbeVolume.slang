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

// A box of light that was baked beforehand ( ProbeVolumeComponent ): a grid of probes that each know how bright
// it is in every direction. Probes come in bricks of 4 x 4 x 4 that share their outer ones with their neighbors,
// with small bricks next to things and bricks three times as wide, and again, farther away. After Unity's
// Adaptive Probe Volumes:
// https://github.com/Unity-Technologies/Graphics/tree/master/Packages/com.unity.render-pipelines.core/Runtime/Lighting/ProbeVolume
//
// A point keeps, per color, the mean M0 of the light over all directions and the mean M1 of light times
// direction, both multiplied by how much of the point is outside of walls ( its validity ), so that points
// inside a wall drop out of the interpolation. From those, after Geomerics' nonlinear reconstruction, the
// light a surface with normal n receives, divided by pi:
//
//   r = |M1| / M0,   q = ( 1 + dot( M1 / |M1|, n ) ) / 2,   p = 1 + 2 r,   a = ( 1 - r ) / ( 1 + r )
//   E( n ) / pi = M0 ( a + ( 1 - a ) ( p + 1 ) q^p )
//
// https://web.archive.org/web/20160313132301/http://www.geomerics.com/wp-content/uploads/2015/08/CEDEC_Geomerics_ReconstructingDiffuseLighting1.pdf

#pragma once

// Below this share outside of walls a point says nothing.
static const float kAmbientMinValidity = 0.05;
// Surfaces look this many cells ahead of themselves, away from the wall they are.
static const float kAmbientNormalOffset = 0.75;

float GetAmbientMoments( float4 moments, float3 normal ) {
    float mean = max( moments.x, 0.0 );
    float moment = length( moments.yzw );

    if ( mean <= 0.0 || moment <= 0.0 || !any( normal != 0.0 ) ) {
        return mean;
    }

    float ratio = min( moment / mean, 1.0 );
    float facing = 0.5 * ( 1.0 + dot( moments.yzw / moment, normal ) );
    float power = 1.0 + 2.0 * ratio;
    float flatShare = ( 1.0 - ratio ) / ( 1.0 + ratio );
    return mean * ( flatShare + ( 1.0 - flatShare ) * ( power + 1.0 ) * pow( saturate( facing ), power ) );
}

/** CPU layout: ProbeVolumeShape in ProbeVolumeBake.hh. */
struct ProbeVolume {
    float4 mRows[3];   // from the world to metres from the volume's lowest corner
    float4 mSize;      // in metres; w how far its edge fades
    float4 mBricks;    // how many bricks of the finest kind fit along each axis; w the edge of one, in metres
    float4 mAtlasScale;// one over the textures' size
};

static const uint kProbeColors = 3;// red, green, blue
static const uint kProbeSky = 3;
static const uint kProbeValidity = 4;

/** How a renderer reaches a volume's textures. */
interface IProbeVolumeTextures {
    /** Which brick holds this one of the finest kind: its place in the textures, and its level plus one. */
    float4 LoadBrick( uint3 brick );
    float4 Sample( uint kind, float3 uvw );
};

struct ProbeBrick {
    float3 mPlace; // in the textures, in bricks
    float mSize;   // edge in metres
    bool mIsThere;
};

static const uint kProbeBrickProbes = 4;
static const float kProbeLevelScale = 3.0;

ProbeBrick GetProbeBrick<T : IProbeVolumeTextures>( T textures, ProbeVolume volume, float3 position ) {
    float3 finest = clamp( floor( position / volume.mBricks.w ), 0.0, volume.mBricks.xyz - 1.0 );
    float4 entry = round( textures.LoadBrick( uint3( finest ) ) * 255.0 );
    ProbeBrick brick;
    brick.mPlace = entry.xyz;
    brick.mSize = volume.mBricks.w * pow( kProbeLevelScale, max( entry.w - 1.0, 0.0 ) );
    brick.mIsThere = entry.w > 0.0;
    return brick;
}

/** The light a surface at @p position receives, divided by pi, and in w how much of it this volume answers for.
 *  @p sky is what an open sky would give: baked light leaves the sky out, so that it can change. */
float4 SampleProbeVolume<T : IProbeVolumeTextures>( T textures, ProbeVolume volume, float3 position, float3 normal, float3 sky ) {
    float3 local = float3( dot( volume.mRows[0], float4( position, 1.0 ) ), dot( volume.mRows[1], float4( position, 1.0 ) ), dot( volume.mRows[2], float4( position, 1.0 ) ) );

    if ( any( local < 0.0 ) || any( local >= volume.mSize.xyz ) ) {
        return 0.0;
    }

    float3 inside = min( local, volume.mSize.xyz - local );
    float weight = saturate( min( inside.x, min( inside.y, inside.z ) ) / max( volume.mSize.w, 1e-3 ) );
    ProbeBrick brick = GetProbeBrick( textures, volume, local );

    if ( !brick.mIsThere || weight <= 0.0 ) {
        return 0.0;
    }

    // Fine probes stand closer to the wall than wide ones, so the offset follows them.
    float spacing = brick.mSize / float( kProbeBrickProbes - 1 );
    float3 axis = float3( dot( volume.mRows[0].xyz, normal ), dot( volume.mRows[1].xyz, normal ), dot( volume.mRows[2].xyz, normal ) );
    float3 ahead = clamp( local + axis * spacing * kAmbientNormalOffset, 0.0, volume.mSize.xyz * 0.99999 );
    ProbeBrick next = GetProbeBrick( textures, volume, ahead );

    if ( next.mIsThere ) {
        brick = next;
        local = ahead;
    }

    float3 within = frac( local / brick.mSize ) * float( kProbeBrickProbes - 1 );
    float3 uvw = ( brick.mPlace * float( kProbeBrickProbes ) + 0.5 + within ) * volume.mAtlasScale.xyz;
    float validity = textures.Sample( kProbeValidity, uvw ).x;

    if ( validity < kAmbientMinValidity ) {
        return 0.0;
    }

    float3 light;

    for ( uint channel = 0; channel < kProbeColors; ++channel ) {
        light[channel] = GetAmbientMoments( textures.Sample( channel, uvw ) / validity, normal );
    }

    return float4( light + saturate( GetAmbientMoments( textures.Sample( kProbeSky, uvw ) / validity, normal ) ) * sky, weight );
}
