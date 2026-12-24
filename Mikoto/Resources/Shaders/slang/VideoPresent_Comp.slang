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

// Composes one decoded video frame, or one image of a scene camera, into the RGB texture a
// screen's material samples. It runs once per new frame and per screen, so everything that does not depend on the viewer happens
// here: the picture's mapping onto the screen, YCbCr to RGB, the transfer function, colour
// adjustments and the CRT look. Shading adds brightness, the pixel grid and the viewing angle.
//
// The output holds gamma-2.2-encoded RGB like any colour map, so materials decode it the same
// way ( SRGBtoLINEAR in Material_Helpers ). SDR clips write RGBA8, HDR clips ( PQ, HLG ) RGBA16F.
//
// Separate plane views use Mikoto's ordinary bindless textures and sampler states; D3D12 has
// no sampler that converts YCbCr.
// https://docs.vulkan.org/spec/latest/chapters/formats.html#formats-compatible-planes
//
// YCbCr coefficients and range, transfer functions ( H.273 code points ):
// https://www.itu.int/rec/R-REC-BT.709/en
// https://www.itu.int/rec/R-REC-BT.601/en
// https://www.itu.int/rec/R-REC-BT.2020/en
// https://www.itu.int/rec/R-REC-BT.1886/en ( display EOTF of SDR video )
// https://www.itu.int/rec/R-REC-BT.2100/en ( PQ and HLG )
// https://www.itu.int/pub/R-REP-BT.2408 ( HDR reference white: 203 nits )

#include "base/Base.slang"
#include "base/Luminance.slang"
#include "base/Math_Helpers.slang"
#include "base/Memory_Helpers.slang"

MKT_DECLARE_SAMPLERS samplers;
MKT_DECLARE_TEXTURE_SRV( Texture2D<float4> ) textures;
MKT_DECLARE_TEXTURE_UAV( RWTexture2D<float4> ) outputs;

// Mirrors mediaplayer::PictureParameters ( MediaPlayer/Video/ScreenPicture.hh ).
struct Parameters {
    float4 mUvRect;      // xy scale, zw offset from video UV to decoded-surface UV ( coded crop )
    float4 mSourceRect;  // the material's crop in video UV: xy corner, zw size
    float4 mBorder;      // rgb border colour ( linear ), w saturation
    float4 mTint;        // rgb tint times 2^exposure, w contrast
    float4 mCrt;         // x curvature, y scanline strength, z vignette, w scanline count
    float2 mChromaOffset;// chroma siting, in decoded-surface UV
    float2 mFitScale;    // output UV to picture UV around the centre: above 1 shows borders

    uint mSize;          // output width ( low 16 bits ), height ( high 16 bits )
    uint mColor;         // the RGB image, or the luma plane
    uint mChroma;
    uint mOutput;
    uint mSampler;
    uint mFlags;         // VideoFlag* fields below
    uint2 mPadding;
};

MKT_DECLARE_PUSH_CONSTANT( Parameters, parameters );

// mFlags: H.273 transfer ( 8 bits ), matrix ( 8 bits ), then the fields below.
static const uint kVideoMatrixShift = 8;
static const uint kVideoFullRangeBit = 1u << 16;
static const uint kVideoRotationShift = 17;// quarter turns, clockwise
static const uint kVideoFlipXBit = 1u << 19;
static const uint kVideoFlipYBit = 1u << 20;
static const uint kVideoCrtBit = 1u << 21;
static const uint kVideoRgbBit = 1u << 22;

// H.273 code points.
static const uint kTransferSrgb = 13;
static const uint kTransferPq = 16;
static const uint kTransferHlg = 18;
static const uint kMatrixBt601Bg = 5;
static const uint kMatrixBt601M = 6;
static const uint kMatrixBt2020 = 9;

// BT.1886's display gamma for SDR video, and the 2.2 gamma materials decode.
static const float kBt1886Gamma = 2.4;
static const float kMaterialGamma = 2.2;

// HDR: the luminance that maps to 1.0 ( BT.2408 reference white ), HLG's nominal peak and system gamma.
static const float kHdrReferenceWhiteNits = 203.0;
static const float kHlgPeakNits = 1000.0;
static const float kHlgSystemGamma = 1.2;

// Contrast pivots around middle grey; saturation mixes with luminance.
static const float kMiddleGrey = 0.18;

// SMPTE ST 2084 ( PQ ) EOTF: signal to absolute luminance in nits.
float3 PqToNits( float3 signal ) {
    const float m1 = 2610.0 / 16384.0;
    const float m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0;
    const float c2 = 2413.0 / 4096.0 * 32.0;
    const float c3 = 2392.0 / 4096.0 * 32.0;
    const float3 p = pow( saturate( signal ), 1.0 / m2 );
    return 10000.0 * pow( max( p - c1, 0.0 ) / ( c2 - c3 * p ), 1.0 / m1 );
}

// HLG inverse OETF ( signal to scene-linear 0..1 ), then the OOTF for a 1000-nit display:
// L = Lw * Ys^( gamma - 1 ) * E, with Ys the scene luminance.
float3 HlgToNits( float3 signal ) {
    const float a = 0.17883277;
    const float b = 0.28466892;
    const float c = 0.55991073;
    const float3 e = select( signal <= 0.5, signal * signal / 3.0, ( exp( ( signal - c ) / a ) + b ) / 12.0 );
    const float ys = max( dot( e, float3( 0.2627, 0.6780, 0.0593 ) ), 1e-6 );
    return kHlgPeakNits * pow( ys, kHlgSystemGamma - 1.0 ) * e;
}

// Signal to linear light where 1.0 is the picture's white.
float3 LinearizeVideo( float3 signal, uint transfer ) {
    if ( transfer == kTransferPq ) {
        return PqToNits( signal ) / kHdrReferenceWhiteNits;
    }

    if ( transfer == kTransferHlg ) {
        return HlgToNits( signal ) / kHdrReferenceWhiteNits;
    }

    signal = saturate( signal );

    if ( transfer == kTransferSrgb ) {
        return select( signal <= 0.04045, signal / 12.92, pow( ( signal + 0.055 ) / 1.055, 2.4 ) );
    }

    // BT.709, BT.601 and BT.2020 SDR: the display applies BT.1886 ( a 2.4 gamma, zero black ).
    return pow( signal, kBt1886Gamma );
}

// BT.2020 primaries to the renderer's BT.709 primaries, for wide-gamut clips.
float3 Bt2020To709( float3 color ) {
    return float3( dot( color, float3( 1.6605, -0.5876, -0.0728 ) ),
                   dot( color, float3( -0.1246, 1.1329, -0.0083 ) ),
                   dot( color, float3( -0.0182, -0.1006, 1.1187 ) ) );
}

// Output UV to the picture's UV: the CRT's barrel curvature, then the fit around the centre.
// Returns false outside the picture, where the border shows.
bool MapToPicture( float2 uv, out float2 picture ) {
    float2 centered = uv * 2.0 - 1.0;

    if ( ( parameters.mFlags & kVideoCrtBit ) != 0 ) {
        // Barrel distortion: the edges bow outward by curvature x r².
        centered *= 1.0 + parameters.mCrt.x * dot( centered, centered );
    }

    picture = centered * parameters.mFitScale * 0.5 + 0.5;
    return all( picture >= 0.0 ) && all( picture <= 1.0 );
}

// Picture UV to video UV: flips, quarter turns clockwise, then the material's crop.
float2 OrientPicture( float2 uv ) {
    if ( ( parameters.mFlags & kVideoFlipXBit ) != 0 ) {
        uv.x = 1.0 - uv.x;
    }

    if ( ( parameters.mFlags & kVideoFlipYBit ) != 0 ) {
        uv.y = 1.0 - uv.y;
    }

    // A clockwise quarter turn of the picture reads the video at ( y, 1 - x ).
    const uint turns = ( parameters.mFlags >> kVideoRotationShift ) & 3u;

    for ( uint turn = 0; turn < turns; ++turn ) {
        uv = float2( uv.y, 1.0 - uv.x );
    }

    return parameters.mSourceRect.xy + uv * parameters.mSourceRect.zw;
}

float3 SampleVideo( float2 videoUv ) {
    const float2 uv = videoUv * parameters.mUvRect.xy + parameters.mUvRect.zw;
    SamplerState sampleState = samplers[parameters.mSampler];

    // A camera's image is RGB already.
    if ( ( parameters.mFlags & kVideoRgbBit ) != 0 ) {
        return LinearizeVideo( textures[parameters.mColor].SampleLevel( sampleState, uv, 0.0 ).rgb, parameters.mFlags & 0xFFu );
    }

    float y = textures[parameters.mColor].SampleLevel( sampleState, uv, 0.0 ).r;
    float2 cbcr = textures[parameters.mChroma].SampleLevel( sampleState, uv + parameters.mChromaOffset, 0.0 ).rg;

    // Limited range puts black at 16 and white at 235 ( chroma 16..240 ) of 255.
    const bool fullRange = ( parameters.mFlags & kVideoFullRangeBit ) != 0;
    y = fullRange ? y : ( y * 255.0 - 16.0 ) / 219.0;
    cbcr = ( cbcr * 255.0 - 128.0 ) / ( fullRange ? 255.0 : 224.0 );

    // R = Y + 2( 1 - Kr )Cr, B = Y + 2( 1 - Kb )Cb, G from Y = Kr R + Kg G + Kb B.
    const uint matrix = ( parameters.mFlags >> kVideoMatrixShift ) & 0xFFu;
    const bool bt601 = matrix == kMatrixBt601Bg || matrix == kMatrixBt601M;
    const float kr = matrix == kMatrixBt2020 ? 0.2627 : ( bt601 ? 0.299 : 0.2126 );
    const float kb = matrix == kMatrixBt2020 ? 0.0593 : ( bt601 ? 0.114 : 0.0722 );

    const float r = y + 2.0 * ( 1.0 - kr ) * cbcr.y;
    const float b = y + 2.0 * ( 1.0 - kb ) * cbcr.x;
    const float g = ( y - kr * r - kb * b ) / ( 1.0 - kr - kb );

    float3 color = LinearizeVideo( float3( r, g, b ), parameters.mFlags & 0xFFu );
    return matrix == kMatrixBt2020 ? max( Bt2020To709( color ), 0.0 ) : color;
}

float3 AdjustColor( float3 color ) {
    color *= parameters.mTint.rgb;

    // Contrast: c' = grey x ( c / grey )^contrast, so middle grey stays put.
    color = kMiddleGrey * pow( max( color, 0.0 ) / kMiddleGrey, parameters.mTint.w );

    const float luminance = GetLuminance( color );
    return max( lerp( luminance.xxx, color, parameters.mBorder.w ), 0.0 );
}

// CRT: dark gaps between scanlines ( a raised cosine per line ) and a vignette 1 - v x r².
float3 ApplyCrt( float3 color, float2 uv ) {
    if ( ( parameters.mFlags & kVideoCrtBit ) == 0 ) {
        return color;
    }

    const float line = 0.5 + 0.5 * cos( 2.0 * PI_Value * uv.y * parameters.mCrt.w );
    color *= 1.0 - parameters.mCrt.y * line;

    const float2 centered = uv * 2.0 - 1.0;
    return color * saturate( 1.0 - parameters.mCrt.z * dot( centered, centered ) );
}

[numthreads( kImageGroupWidth, kImageGroupHeight, 1 )]
void main( uint3 pixel : SV_DispatchThreadID ) {
    const uint2 size = uint2( parameters.mSize & 0xFFFFu, parameters.mSize >> 16 );

    if ( any( pixel.xy >= size ) ) {
        return;
    }

    const float2 uv = ( float2( pixel.xy ) + 0.5 ) / float2( size );

    float2 picture;
    float3 color = parameters.mBorder.rgb;

    if ( MapToPicture( uv, picture ) ) {
        color = AdjustColor( SampleVideo( OrientPicture( picture ) ) );
        color = ApplyCrt( color, picture );
    }

    outputs[parameters.mOutput][pixel.xy] = float4( pow( color, 1.0 / kMaterialGamma ), 1.0 );
}
