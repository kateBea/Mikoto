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

// Adaptive terrain virtual texture ( TerrainVirtualTexture ), after Far Cry 4's adaptive virtual
// texture ( Chen, "Adaptive Virtual Texture Rendering in Far Cry 4", GDC 2015 ).
//
// The blended terrain layers ( EvaluateTerrainLayers ) are baked once into pages of a physical
// cache and read back with one lookup, instead of evaluating every layer per pixel each frame.
//
// Resolution adapts per sector. A landscape is cut into kTerrainVirtualSectorMetres squares; the
// CPU gives each a level L from its distance to the camera, so its finest pages hold
//
//   t_L = kTerrainVirtualSectorMetres / ( kTerrainVirtualPageTexels 2^L )   metres per texel,
//
// about one texel per pixel ( down to 3.9 mm at L = 7 ). A sector of level L owns a block of the
// page-table pool with its mips 0 .. L - 1 ( 2^( L - m ) pages per side at mip m ). Anything
// coarser, from one page per sector up to one page for the landscape, lives in the landscape's
// global pyramid: global mip g has pages of kTerrainVirtualSectorMetres 2^g.
//
//   1. A fragment picks the texel size of its footprint and the sector mip or global mip holding
//      it, and one pixel per kTerrainVirtualRequestStride^2 block sets that page's request bit.
//   2. The bits are compacted and read back; the CPU allocates cache slots ( least recently
//      requested first ) and queues bakes, coarse first.
//   3. Bakes evaluate the layers for each page's texels and write the cache.
//   4. A fragment walks from its page toward coarser ones until one is resident; the two coarsest
//      global mips are pinned, and without any page the layers are evaluated per pixel.
//
// Cache texels: sqrt( albedo ) and roughness in RGBA8 ( the square root keeps dark colours from
// banding ), the octahedral-encoded shading normal in RG16, folded around +Y so the seam of the
// encoding lies under the ground and bilinear filtering never mixes the two folds.
//
// When the cache cannot hold every requested page, the CPU raises mBias ( in mips ), so requests
// get coarser until they fit, and lowers it again once slots are free. Pages carry kTerrainVirtualBorder
// texels of border so bilinear filtering never reads a neighbour slot.

#pragma once

#include "Memory_Helpers.slang"
#include "BufferReference.slang"

static const uint kTerrainVirtualPageTexels = 128;
static const uint kTerrainVirtualBorder = 4;
static const uint kTerrainVirtualSlotTexels = kTerrainVirtualPageTexels + 2 * kTerrainVirtualBorder;
static const uint kTerrainVirtualAtlasSlots = 32;   // Slots per atlas side: 1024 pages, 4352^2 texels.
static const uint kTerrainVirtualMaxGlobalMips = 16;
static const uint kTerrainVirtualInvalid = 0xffffffffu;
static const uint kTerrainVirtualRequestStride = 4;
static const float kTerrainVirtualSectorMetres = 64.0;
static const uint kTerrainVirtualLevelShift = 28;   // Sector word: level << 28 | block offset.
static const float kTerrainVirtualMaxAnisotropy = 4;// Taps along the footprint's long axis ( SampleTerrainVirtual ).
// A page this many mips coarser than wanted is too blurry to show: the pixel evaluates the layers
// itself until its page is baked, so fast camera moves never reveal blocky stand-ins.
static const uint kTerrainVirtualMaxFallbackMips = 1;
static const uint kTerrainVirtualBlockMask = ( 1u << kTerrainVirtualLevelShift ) - 1u;

struct TerrainVirtualRecord {
    float2 mExtent;        // Local size of the landscape in metres ( its UV square ).
    uint2 mSectors;        // Sectors along U and V; also the global mip 0 page count.
    uint mGlobalMips;
    uint mAlbedo;          // Cache SRVs and their sampler.
    uint mNormal;
    uint mSampler;
    uint mFrame;           // Picks this frame's requesting pixel.
    float mBias;           // Mips added to every request under cache pressure.
    uint mPadding[2];
    uint64_t mSectorTable; // One word per sector.
    uint64_t mTable;       // The page-table pool: cache slot per page, or kTerrainVirtualInvalid.
    uint64_t mRequests;    // One bit per pool entry.
    uint mGlobalOffsets[kTerrainVirtualMaxGlobalMips];// Pool entry of each global mip.
};

// One page to bake: the UV square it covers, its landscape's grid and surface, and its slot.
struct TerrainVirtualBake {
    float4x4 mWorld;
    float2 mUvOrigin;
    float2 mUvSize;
    uint mSlot;
    uint mSurface;     // TerrainSurfaceData record.
    uint mFirstVertex;
    uint mColumns;
    uint mRows;
    uint3 mPadding;
};

struct TerrainVirtualPage {
    uint mSlot;
    float2 mInside;    // Position inside the page, 0 to 1.
    float mMetres;     // Side of the page in local metres.
    uint mCoarser;     // Mips between the wanted page and this one.
};

// Pages per side at global mip g.
uint2 GetTerrainVirtualGlobalPages( TerrainVirtualRecord record, uint mip ) {
    return max( ( record.mSectors + ( 1u << mip ) - 1u ) >> mip, 1u );
}

// Pool entries before sector mip m in a level-L block: sum_{k < m} 4^( L - k ) = ( 4^( L + 1 ) - 4^( L - m + 1 ) ) / 3.
uint GetTerrainVirtualSectorMipOffset( uint level, uint mip ) {
    return ( ( 1u << ( 2 * ( level + 1 ) ) ) - ( 1u << ( 2 * ( level - mip + 1 ) ) ) ) / 3u;
}

// Landscape UV of a texel centre of a page being baked, with t its slot texel ( border included ):
//
//   uv = origin + ( t - border + 1/2 ) size / P,   P = kTerrainVirtualPageTexels.
float2 GetTerrainVirtualBakeUv( TerrainVirtualBake bake, uint2 texel ) {
    float2 page = ( float2( texel ) - float( kTerrainVirtualBorder ) + .5 ) / float( kTerrainVirtualPageTexels );
    return saturate( bake.mUvOrigin + page * bake.mUvSize );
}

// Cache texel coordinates of a position inside a resident slot.
float2 GetTerrainVirtualAtlasUv( uint slot, float2 inside ) {
    float2 origin = float2( slot % kTerrainVirtualAtlasSlots, slot / kTerrainVirtualAtlasSlots ) * kTerrainVirtualSlotTexels;
    float2 texel = origin + kTerrainVirtualBorder + inside * kTerrainVirtualPageTexels;
    return texel / float( kTerrainVirtualAtlasSlots * kTerrainVirtualSlotTexels );
}

// Octahedral normal encoding ( Cigolle et al., "A Survey of Efficient Representations for
// Independent Unit Vectors", JCGT 2014 ): the unit sphere folded onto [ 0, 1 ]^2, two channels
// with near-uniform precision. The hemisphere axis is +Y: terrain normals point up, so all of
// them land in the unfolded centre and neighbouring texels interpolate correctly.
float2 EncodeTerrainVirtualNormal( float3 n ) {
    float3 o = float3( n.x, n.z, n.y ) / ( abs( n.x ) + abs( n.y ) + abs( n.z ) );
    float2 folded = o.z >= 0 ? o.xy : ( 1 - abs( o.yx ) ) * select( o.xy >= 0, 1.0, -1.0 );
    return folded * .5 + .5;
}

float3 DecodeTerrainVirtualNormal( float2 encoded ) {
    float2 f = encoded * 2 - 1;
    float3 o = float3( f, 1 - abs( f.x ) - abs( f.y ) );
    float t = saturate( -o.z );
    o.xy += select( o.xy >= 0, -t, t );
    return normalize( float3( o.x, o.z, o.y ) );
}

bool TryTerrainVirtualEntry( TerrainVirtualRecord record, uint entry, float2 inside, float metres, inout TerrainVirtualPage page ) {
    uint slot = LoadBufferValue<uint>( record.mTable, entry * sizeof( uint ) );

    if ( slot == kTerrainVirtualInvalid ) {
        return false;
    }

    page.mSlot = slot;
    page.mInside = saturate( inside );
    page.mMetres = metres;
    return true;
}

// The resident page that shades a landscape point.
//
// The wanted texel size follows the pixel footprint in local metres: with a and b the long and short
// axes of d( uv E ) / dx and d( uv E ) / dy ( E the extent ), rho = max( b, a / A ), A the
// maximum anisotropy. Up to A taps along the long axis ( SampleTerrainVirtual ) then cover it, so
// grazing views stay sharp across the slope without aliasing along it. In a sector of
// level L it is sector mip m = clamp( round( log2( rho / t_L ) ), 0, L ) ( rounding keeps about one
// texel per pixel, where floor would ask for up to four and overflow the cache up close ); m = L
// and beyond fall to global mip g = m - L. The request bit goes to that page; the lookup walks to
// coarser ones until a page is resident. False when none is.
bool FindTerrainVirtualPage( TerrainVirtualRecord record, float2 uv, float2 uvDx, float2 uvDy, uint2 pixel, bool request,
    out TerrainVirtualPage page ) {
    page = (TerrainVirtualPage)0;

    float2 metres = saturate( uv ) * record.mExtent;
    float2 axes = float2( length( uvDx * record.mExtent ), length( uvDy * record.mExtent ) );
    float footprint = max( min( axes.x, axes.y ), max( axes.x, axes.y ) / kTerrainVirtualMaxAnisotropy );

    float2 sectorPosition = metres / kTerrainVirtualSectorMetres;
    uint2 sector = min( uint2( sectorPosition ), record.mSectors - 1 );
    uint word = LoadBufferValue<uint>( record.mSectorTable, ( sector.y * record.mSectors.x + sector.x ) * sizeof( uint ) );
    uint level = word >> kTerrainVirtualLevelShift;
    uint block = word & kTerrainVirtualBlockMask;
    float2 inSector = saturate( sectorPosition - float2( sector ) );

    // Wanted mip in texel units of the sector's finest pages ( negative: finer than the sector has ).
    float sectorTexel = kTerrainVirtualSectorMetres / ( kTerrainVirtualPageTexels * float( 1u << level ) );
    int wanted = int( round( log2( max( footprint, 1e-6 ) / sectorTexel ) + record.mBias ) );
    uint first = uint( clamp( wanted, 0, int( level ) ) );
    uint globalFirst = uint( clamp( wanted - int( level ), 0, int( record.mGlobalMips ) - 1 ) );

    // Mips numbered from the sector's finest: sector mip m is m, global mip g is L + g.
    uint wantedIndex = first < level ? first : level + globalFirst;

    uint2 phase = uint2( record.mFrame % kTerrainVirtualRequestStride, ( record.mFrame / kTerrainVirtualRequestStride ) % kTerrainVirtualRequestStride );
    bool requesting = request && all( pixel % kTerrainVirtualRequestStride == phase );

    // Sector mips, finest wanted first.
    for ( uint mip = first; mip < level; ++mip ) {
        uint side = 1u << ( level - mip );
        float2 pagePosition = inSector * float( side );
        uint2 coordinates = min( uint2( pagePosition ), side - 1 );
        uint entry = block + GetTerrainVirtualSectorMipOffset( level, mip ) + coordinates.y * side + coordinates.x;

        if ( requesting && mip == first ) {
            InterlockedOrBufferUint( record.mRequests, ( entry >> 5 ) * sizeof( uint ), 1u << ( entry & 31u ) );
        }

        if ( TryTerrainVirtualEntry( record, entry, pagePosition - float2( coordinates ), kTerrainVirtualSectorMetres / float( side ), page ) ) {
            page.mCoarser = mip - wantedIndex;
            return true;
        }
    }

    // The global pyramid.
    for ( uint mip = globalFirst; mip < record.mGlobalMips; ++mip ) {
        float2 pagePosition = sectorPosition / float( 1u << mip );
        uint2 coordinates = min( uint2( pagePosition ), GetTerrainVirtualGlobalPages( record, mip ) - 1 );
        uint entry = record.mGlobalOffsets[mip] + coordinates.y * GetTerrainVirtualGlobalPages( record, mip ).x + coordinates.x;

        if ( requesting && mip == globalFirst && first >= level ) {
            InterlockedOrBufferUint( record.mRequests, ( entry >> 5 ) * sizeof( uint ), 1u << ( entry & 31u ) );
        }

        if ( TryTerrainVirtualEntry( record, entry, pagePosition - float2( coordinates ), kTerrainVirtualSectorMetres * float( 1u << mip ), page ) ) {
            page.mCoarser = level + mip - wantedIndex;
            return true;
        }
    }

    return false;
}

// Filters a resident page over the pixel footprint ( manual anisotropic filtering, as hardware
// anisotropy cannot see past a slot's border ). With g the long axis of the footprint in page
// units, N = clamp( ceil( |g| P ), 1, A ) bilinear taps at inside + g ( ( i + 1/2 ) / N - 1/2 ) average
// it. The lookup chose texels at least |g| P / A wide, so every tap stays within the border.
// Albedo taps average in sqrt space; normals are decoded, summed and renormalised.
void SampleTerrainVirtual( Texture2D<float4> albedoMap, Texture2D<float4> normalMap, SamplerState atlasSampler,
    TerrainVirtualRecord record, TerrainVirtualPage page, float2 uvDx, float2 uvDy, out float4 albedoRoughness, out float3 normal ) {
    float2 dx = uvDx * record.mExtent / page.mMetres;
    float2 dy = uvDy * record.mExtent / page.mMetres;
    float2 axis = dot( dx, dx ) > dot( dy, dy ) ? dx : dy;
    uint taps = uint( clamp( ceil( length( axis ) * kTerrainVirtualPageTexels ), 1.0, kTerrainVirtualMaxAnisotropy ) );
    float border = float( kTerrainVirtualBorder ) / float( kTerrainVirtualPageTexels );

    albedoRoughness = 0;
    normal = 0;

    for ( uint tap = 0; tap < taps; ++tap ) {
        float2 inside = clamp( page.mInside + axis * ( ( tap + .5 ) / taps - .5 ), -border, 1 + border );
        float2 atlas = GetTerrainVirtualAtlasUv( page.mSlot, inside );
        albedoRoughness += albedoMap.SampleLevel( atlasSampler, atlas, 0 );
        normal += DecodeTerrainVirtualNormal( normalMap.SampleLevel( atlasSampler, atlas, 0 ).xy );
    }

    albedoRoughness /= taps;
    normal = normalize( normal );
}
