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

// Draws any image of a frame graph so that something can be seen on it ( FrameGraphPictures ): depth as distance, motion
// and normals around a middle gray, numbers as colors, and light brought to a brightness that the screen can show. Layers
// and slices lie side by side, and a cube is unrolled like a map of the world.

#include "base/Base.slang"
#include "base/Memory_Helpers.slang"
#include "base/Srgb_Helpers.slang"

// Matches PictureParameters in FrameGraphPictures.cc.
struct Parameters {
    Pointer mFindings;// what was found out, or zero when nobody asks
    uint mImage;
    uint mPicture;
    uint2 mOffset;// of the picture in the image that holds it
    uint2 mSize;
    uint mSampler;
    uint mShape;
    uint mContents;
    uint mChannels;// bits, red first; of numbers those that the image has
    float2 mPoint;// 0..1 across the picture; its value is one of the findings
    float mBrightness;// a factor, or zero to find one
    int mLayer;// below zero for all of them
    uint mMip;
};
MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

typedef RWTexture2D<float4, 0, 10> PictureImage;// rgba8

MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) images;
MKT_DECLARE_TEXTURE_SRV( Texture2DArray<float4> ) layeredImages;
MKT_DECLARE_TEXTURE_SRV( Texture2DMS<float4> ) sampledImages;
MKT_DECLARE_TEXTURE_SRV( Texture3D<float4> ) volumes;
MKT_DECLARE_TEXTURE_SRV( TextureCube<float4> ) cubes;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint4> ) numberImages;
MKT_DECLARE_TEXTURE_SRV( Texture2DArray<uint4> ) layeredNumberImages;
MKT_DECLARE_TEXTURE_SRV( Texture3D<uint4> ) numberVolumes;
MKT_DECLARE_TEXTURE_SRV( Texture2D<int4> ) signedNumberImages;
MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_UAV( PictureImage ) pictures;

// PictureShape in FrameGraphPictures.cc.
static const uint kShapeFlat = 0;
static const uint kShapeLayers = 1;
static const uint kShapeSamples = 2;
static const uint kShapeVolume = 3;
static const uint kShapeCube = 4;
static const uint kShapeNumbers = 5;
static const uint kShapeNumberLayers = 6;
static const uint kShapeNumberVolume = 7;
static const uint kShapeSignedNumbers = 8;

// PictureContents in FrameGraphPictures.cc.
static const uint kContentsColor = 0; // as it is
static const uint kContentsLinear = 1;// for the screen, but read as linear light
static const uint kContentsLight = 2; // no upper end
static const uint kContentsValue = 3; // one channel
static const uint kContentsVector = 4;// two channels
static const uint kContentsDepth = 5; // 0 near to 1 far
static const uint kContentsNumbers = 6;

static const uint kAllChannels = 15;
static const uint kGroupSide = 8;
static const uint kGroupThreads = kGroupSide * kGroupSide;
static const uint kProbesPerThread = 2;
static const uint kProbeColumns = 16;
static const uint kProbeRows = 8;
static const float kMiddleGray = 0.18;
static const float kWideRange = 64.0;// from the middle to the highest value
static const float kLeastDivisor = 1e-12;
static const float kPi = 3.14159265;
static const float4 kBroken = float4( 1.0, 0.0, 1.0, 1.0 );// not a number, or an endless one

/** The lowest and highest value, and the logarithms of those above zero, added up and counted. */
struct Range {
    float mLeast;
    float mMost;
    float mSum;
    float mCount;
};

groupshared Range ranges[kGroupThreads];

bool IsBroken( float4 value ) {
    const uint kExponent = 0x7f800000;
    return any( ( asuint( value ) & kExponent ) == kExponent );
}

/** Where on which layer a point of the picture lies, with all layers in rows of the same length. */
float3 FindLayer( float2 place, uint count ) {
    if ( parameters.mLayer >= 0 || count <= 1 ) {
        return float3( place, float( clamp( parameters.mLayer, 0, int( count ) - 1 ) ) );
    }

    uint side = uint( ceil( sqrt( float( count ) ) ) );
    uint2 cell = min( uint2( place * float( side ) ), side - 1 );
    return float3( frac( place * float( side ) ), float( cell.y * side + cell.x ) );
}

float3 ToDirection( float2 place ) {
    float around = ( place.x * 2.0 - 1.0 ) * kPi;
    float down = place.y * kPi;
    return float3( sin( around ) * sin( down ), cos( down ), cos( around ) * sin( down ) );
}

int3 ToPixel( float2 place, uint width, uint height ) {
    uint2 size = max( uint2( width, height ) >> parameters.mMip, uint2( 1 ) );
    return int3( min( uint2( place * float2( size ) ), size - 1 ), int( parameters.mMip ) );
}

/** The value at a place of the picture. Numbers come as the bits of the result. */
float4 Read( float2 place ) {
    uint width;
    uint height;
    uint count;
    uint mips;
    float mip = float( parameters.mMip );

    switch ( parameters.mShape ) {
        case kShapeLayers: {
            layeredImages[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            float3 found = FindLayer( place, count );
            int3 pixel = ToPixel( found.xy, width, height );
            return uint( found.z ) < count ? layeredImages[parameters.mImage].Load( int4( pixel.xy, int( found.z ), pixel.z ) ) : float4( 0.0 );
        }
        case kShapeSamples: {
            sampledImages[parameters.mImage].GetDimensions( width, height, count );
            return sampledImages[parameters.mImage].Load( int2( min( uint2( place * float2( width, height ) ), uint2( width, height ) - 1 ) ), 0 );
        }
        case kShapeVolume: {
            volumes[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            count = max( count >> parameters.mMip, 1u );
            float3 found = FindLayer( place, count );
            int3 pixel = ToPixel( found.xy, width, height );
            return uint( found.z ) < count ? volumes[parameters.mImage].Load( int4( pixel.xy, int( found.z ), pixel.z ) ) : float4( 0.0 );
        }
        case kShapeCube: {
            return cubes[parameters.mImage].SampleLevel( samplers[parameters.mSampler], ToDirection( place ), mip );
        }
        case kShapeNumbers: {
            numberImages[parameters.mImage].GetDimensions( 0, width, height, mips );
            return asfloat( numberImages[parameters.mImage].Load( ToPixel( place, width, height ) ) );
        }
        case kShapeNumberLayers: {
            layeredNumberImages[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            float3 found = FindLayer( place, count );
            int3 pixel = ToPixel( found.xy, width, height );
            return uint( found.z ) < count ? asfloat( layeredNumberImages[parameters.mImage].Load( int4( pixel.xy, int( found.z ), pixel.z ) ) ) : float4( 0.0 );
        }
        case kShapeNumberVolume: {
            numberVolumes[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            count = max( count >> parameters.mMip, 1u );
            float3 found = FindLayer( place, count );
            int3 pixel = ToPixel( found.xy, width, height );
            return uint( found.z ) < count ? asfloat( numberVolumes[parameters.mImage].Load( int4( pixel.xy, int( found.z ), pixel.z ) ) ) : float4( 0.0 );
        }
        case kShapeSignedNumbers: {
            signedNumberImages[parameters.mImage].GetDimensions( 0, width, height, mips );
            return asfloat( signedNumberImages[parameters.mImage].Load( ToPixel( place, width, height ) ) );
        }
        default: {
            images[parameters.mImage].GetDimensions( 0, width, height, mips );
            return images[parameters.mImage].Load( ToPixel( place, width, height ) );
        }
    }
}

/** Layers or slices that lie side by side. */
uint GetLayerCount() {
    uint width;
    uint height;
    uint count = 1;
    uint mips;

    switch ( parameters.mShape ) {
        case kShapeLayers: {
            layeredImages[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            break;
        }
        case kShapeVolume: {
            volumes[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            break;
        }
        case kShapeNumberLayers: {
            layeredNumberImages[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            break;
        }
        case kShapeNumberVolume: {
            numberVolumes[parameters.mImage].GetDimensions( 0, width, height, count, mips );
            break;
        }
        default: {
            break;
        }
    }

    return count;
}

/** The only channel that is asked for, or 4. */
uint GetSingleChannel() {
    return countbits( parameters.mChannels ) == 1 ? firstbitlow( parameters.mChannels ) : 4;
}

/** What counts for the range of a value; the last component is zero for one that doesn't. */
float3 Measure( float4 value ) {
    uint channel = GetSingleChannel();

    if ( IsBroken( value ) ) {
        return float3( 0.0 );
    }

    if ( parameters.mContents == kContentsDepth ) {
        // Distances from the camera, as multiples of its near plane. The far end is the sky.
        float distance = 1.0 / max( 1.0 - value.r, kLeastDivisor );
        return value.r < 1.0 ? float3( distance, distance, 1.0 ) : float3( 0.0 );
    }

    if ( channel < 4 ) {
        return float3( value[channel], value[channel], 1.0 );
    }

    if ( parameters.mContents == kContentsValue ) {
        return float3( value.r, value.r, 1.0 );
    }

    if ( parameters.mContents == kContentsVector ) {
        return float3( min( value.r, value.g ), max( value.r, value.g ), 1.0 );
    }

    return float3( min( value.r, min( value.g, value.b ) ), max( value.r, max( value.g, value.b ) ), 1.0 );
}

/** Numbers have no order that means anything, only a different color each. */
float3 ToColor( uint4 numbers ) {
    numbers *= uint4( parameters.mChannels, parameters.mChannels >> 1, parameters.mChannels >> 2, parameters.mChannels >> 3 ) & 1;
    uint hash = numbers.x * 0x9e3779b1u ^ numbers.y * 0x85ebca77u ^ numbers.z * 0xc2b2ae3du ^ numbers.w * 0x27d4eb2fu;
    hash ^= hash >> 15;
    hash *= 0x2c1b3c6du;
    hash ^= hash >> 12;
    return any( numbers != 0 ) ? 0.2 + 0.8 * float3( float( hash & 255 ), float( ( hash >> 8 ) & 255 ), float( ( hash >> 16 ) & 255 ) ) / 255.0 : float3( 0.0 );
}

float4 Show( float4 value, Range range ) {
    if ( parameters.mContents == kContentsNumbers ) {
        return float4( ToColor( asuint( value ) ), 1.0 );
    }

    if ( IsBroken( value ) ) {
        return kBroken;
    }

    uint channel = GetSingleChannel();
    bool isAutomatic = parameters.mBrightness <= 0.0;
    float largest = max( max( abs( range.mLeast ), abs( range.mMost ) ), kLeastDivisor );

    if ( parameters.mContents == kContentsDepth && isAutomatic ) {
        float distance = 1.0 / max( 1.0 - value.r, kLeastDivisor );
        float place = log( distance / max( range.mLeast, kLeastDivisor ) ) / max( log( range.mMost / max( range.mLeast, kLeastDivisor ) ), kLeastDivisor );
        return float4( float3( value.r < 1.0 ? 1.0 - 0.85 * saturate( place ) : 0.0 ), 1.0 );
    }

    bool isSingle = channel < 4 || parameters.mContents == kContentsValue || parameters.mContents == kContentsDepth;
    bool isColor = parameters.mContents == kContentsColor || parameters.mContents == kContentsLinear;

    if ( isSingle ) {
        float single = value[min( channel, 3u )];

        if ( channel == 4 ) {
            single = value.r;
        }

        if ( !isAutomatic ) {
            return float4( EncodeSrgb( float3( single * parameters.mBrightness ) ), 1.0 );
        }

        if ( isColor ) {
            return float4( float3( single ), 1.0 );
        }

        // A lamp in a room, or the like: the room is what there is to see.
        float middle = exp2( range.mSum / max( range.mCount, 1.0 ) );

        if ( range.mLeast >= 0.0 && range.mMost > middle * kWideRange ) {
            float light = single * kMiddleGray / middle;
            return float4( EncodeSrgb( float3( light / ( 1.0 + light ) ) ), 1.0 );
        }

        // Where all is the same, there is no range to spread.
        float extent = range.mMost - range.mLeast;
        return float4( float3( extent > 0.0 ? saturate( ( single - range.mLeast ) / extent ) : saturate( single ) ), 1.0 );
    }

    float3 shown = float3( parameters.mChannels & 1, ( parameters.mChannels >> 1 ) & 1, ( parameters.mChannels >> 2 ) & 1 );

    if ( isColor && isAutomatic ) {
        return float4( ( parameters.mContents == kContentsLinear ? EncodeSrgb( value.rgb ) : saturate( value.rgb ) ) * shown, 1.0 );
    }

    if ( parameters.mContents == kContentsVector ) {
        float2 vector = range.mLeast < 0.0 ? 0.5 + 0.5 * value.rg / largest : value.rg / largest;
        return float4( isAutomatic ? float3( vector, range.mLeast < 0.0 ? 0.5 : 0.0 ) * shown : EncodeSrgb( float3( value.rg, 0.0 ) * parameters.mBrightness * shown ), 1.0 );
    }

    if ( !isAutomatic ) {
        return float4( EncodeSrgb( value.rgb * parameters.mBrightness * shown ), 1.0 );
    }

    // Directions and the like reach below zero.
    if ( range.mLeast < 0.0 ) {
        return float4( ( 0.5 + 0.5 * value.rgb / largest ) * shown, 1.0 );
    }

    // The middle of the logarithms, or a single lamp would leave the rest black.
    float3 light = value.rgb * kMiddleGray / exp2( range.mSum / max( range.mCount, 1.0 ) );
    light /= 1.0 + dot( light, float3( 0.2126, 0.7152, 0.0722 ) );
    return float4( EncodeSrgb( light * shown ), 1.0 );
}

[shader( "compute" )]
[numthreads( kGroupSide, kGroupSide, 1 )]
void main( uint3 id : SV_DispatchThreadID, uint thread : SV_GroupIndex ) {
    // Every group looks at the same places of the whole image, so that all of them find the same range.
    Range own = { asfloat( 0x7f7fffff ), -asfloat( 0x7f7fffff ), 0.0, 0.0 };

    for ( uint probe = 0; probe < kProbesPerThread; ++probe ) {
        uint index = thread * kProbesPerThread + probe;
        float2 place = ( float2( index % kProbeColumns, index / kProbeColumns ) + 0.5 ) / float2( kProbeColumns, kProbeRows );
        float3 measured = parameters.mContents == kContentsNumbers ? float3( 0.0 ) : Measure( Read( place ) );

        if ( measured.z > 0.0 ) {
            own.mLeast = min( own.mLeast, measured.x );
            own.mMost = max( own.mMost, measured.y );

            if ( measured.y > 0.0 ) {
                own.mSum += log2( measured.y );
                own.mCount += 1.0;
            }
        }
    }

    ranges[thread] = own;
    GroupMemoryBarrierWithGroupSync();

    Range range = ranges[0];

    for ( uint other = 1; other < kGroupThreads; ++other ) {
        range.mLeast = min( range.mLeast, ranges[other].mLeast );
        range.mMost = max( range.mMost, ranges[other].mMost );
        range.mSum += ranges[other].mSum;
        range.mCount += ranges[other].mCount;
    }

    if ( range.mLeast > range.mMost ) {
        range.mLeast = 0.0;
        range.mMost = 0.0;
    }

    if ( parameters.mFindings != 0 && all( id.xy == 0 ) ) {
        StoreBufferValue( parameters.mFindings, 0, Read( saturate( parameters.mPoint ) ) );
        StoreBufferValue( parameters.mFindings, sizeof( float4 ), float4( range.mLeast, range.mMost, range.mSum, range.mCount ) );
        StoreBufferValue( parameters.mFindings, 2 * sizeof( float4 ), GetLayerCount() );
    }

    if ( any( id.xy >= parameters.mSize ) ) {
        return;
    }

    float2 size = float2( parameters.mSize );
    float2 middle = ( float2( id.xy ) + 0.5 ) / size;
    float4 color;

    if ( parameters.mContents == kContentsNumbers || parameters.mContents == kContentsDepth ) {
        color = Show( Read( middle ), range );
    }
    else {
        // Four places for each pixel, or thin things would come and go.
        float2 step = 0.25 / size;
        color = ( Show( Read( middle - step ), range ) + Show( Read( middle + step ), range ) + Show( Read( middle + float2( step.x, -step.y ) ), range ) +
                  Show( Read( middle + float2( -step.x, step.y ) ), range ) ) * 0.25;
    }

    pictures[parameters.mPicture][parameters.mOffset + id.xy] = float4( color.rgb, 1.0 );
}
