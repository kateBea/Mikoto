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

// GlyphCoverage.slang for the bindless renderers: a GlyphRecord names a letter's textures and curves.

#pragma once

#include "Base.slang"
#include "Memory_Helpers.slang"
#include "GlyphCoverage.slang"

// Matches GlyphRecord.
struct GlyphRecord {
    float4 mBandTransform;
    uint4 mBands;       // first header texel ( x, y ), last band ( x, y )
    uint mCurves;       // textures
    uint mBandTexture;
    uint mStrokeCurves;
    uint mStrokeStart;  // its curves in the plain list
    uint mStrokeCount;
    uint mPadding0;
    uint mPadding1;
    uint mPadding2;
};

MKT_DECLARE_TEXTURE_SRV( Texture2D ) glyphCurves;
MKT_DECLARE_TEXTURE_SRV( Texture2D<uint4> ) glyphBands;

float GetGlyphCoverage( GlyphRecord glyph, float2 em ) {
    return GetCurveCoverage( glyphCurves[NonUniformResourceIndex( glyph.mCurves )], glyphBands[NonUniformResourceIndex( glyph.mBandTexture )],
                             glyph.mBandTransform, glyph.mBands, em, ddx( em ), ddy( em ) );
}

float GetGlyphOutlineCoverage( GlyphRecord glyph, float2 em, float width ) {
    return GetCurveOutlineCoverage( glyphCurves[NonUniformResourceIndex( glyph.mStrokeCurves )], glyph.mStrokeStart, glyph.mStrokeCount, em, ddx( em ), ddy( em ), width );
}

float GetGlyphSoftCoverage( GlyphRecord glyph, float2 em, float inner, float outer ) {
    return GetCurveSoftCoverage( glyphCurves[NonUniformResourceIndex( glyph.mStrokeCurves )], glyph.mStrokeStart, glyph.mStrokeCount, em,
                                 GetGlyphCoverage( glyph, em ), inner, outer );
}
