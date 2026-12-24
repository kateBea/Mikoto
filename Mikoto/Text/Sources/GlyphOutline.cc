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

#include <array>
#include <cmath>
#include <limits>
#include <vector>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/algorithm.h>

#include <clipper2/clipper.h>

#include <glm/glm.hpp>

#include <mapbox/earcut.hpp>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <Core/Profiler.hh>

#include <Text/FontFace.hh>
#include <Text/GlyphOutline.hh>

namespace mikoto::text {

    using namespace mikoto::core;

    // How far a straight piece may lie from the curve it stands for: 1.5 mm on a letter of a metre.
    static constexpr f32 kCurveTolerance{ 0.0015f };
    static constexpr u32 kMaxCurvePieces{ 32 };

    // Clipper2 works on whole numbers: digits kept after the point.
    static constexpr i32 kClipperDigits{ 6 };

    // A bevel too wide for the thinnest stroke is narrowed by this until every part of the letter keeps its front.
    static constexpr f64 kBevelStep{ 0.7 };
    static constexpr u32 kBevelTries{ 8 };
    static constexpr f64 kMiterLimit{ 4.0 };

    // Faces meeting at less than this angle are shaded as one curved surface.
    static const f32 kCreaseCosine{ glm::cos( glm::radians( 35.0f ) ) };

    // Points closer than this are the same one.
    static constexpr f32 kWeldScale{ 1.0e5f };

    struct SurfaceTriangle {
        eastl::array<float3, 3> mPositions{};
        eastl::array<float2, 3> mUvs{};
    };

    struct WeldedPoint {
        i64 mX{};
        i64 mY{};
        i64 mZ{};

        auto operator==( const WeldedPoint & ) const -> bool = default;
    };

    struct WeldedPointHash {
        using is_avalanching = void;

        auto operator()( const WeldedPoint &point ) const noexcept -> u64 {
            // Fold the coordinates with the 64-bit golden ratio before the avalanching hash.
            constexpr u64 kGoldenRatio{ 0x9E3779B97F4A7C15ull };
            return ankerl::unordered_dense::hash<u64>{}( ( static_cast<u64>( point.mX ) * kGoldenRatio ^ static_cast<u64>( point.mY ) ) * kGoldenRatio ^ static_cast<u64>( point.mZ ) );
        }
    };

    // ------------------------------------------------------------ outline

    struct OutlineBuilder {
        GlyphOutline &mOutline;
        f32 mScale{};
        float2 mPen{};

        MKT_NODISCARD auto ToEms( const FT_Vector &point ) const -> float2 {
            return float2{ static_cast<f32>( point.x ), static_cast<f32>( point.y ) } * mScale;
        }

        // A curve of degree n strays from k equal pieces by at most n ( n - 1 ) / 8 times its largest
        // second difference over k squared.
        MKT_NODISCARD static auto CountPieces( f32 deviation ) -> u32 {
            return eastl::clamp( static_cast<u32>( glm::ceil( glm::sqrt( deviation / kCurveTolerance ) ) ), 1u, kMaxCurvePieces );
        }

        auto LineTo( const float2 &point ) -> void {
            auto &contour{ mOutline.mContours.back() };

            if ( contour.empty() || contour.back() != point ) {
                contour.push_back( point );
            }

            mPen = point;
        }

        static auto OnMove( const FT_Vector *to, void *user ) -> int {
            auto &self{ *static_cast<OutlineBuilder *>( user ) };
            self.mOutline.mContours.emplace_back();
            self.LineTo( self.ToEms( *to ) );
            return 0;
        }

        static auto OnLine( const FT_Vector *to, void *user ) -> int {
            auto &self{ *static_cast<OutlineBuilder *>( user ) };
            self.LineTo( self.ToEms( *to ) );
            return 0;
        }

        static auto OnQuadratic( const FT_Vector *control, const FT_Vector *to, void *user ) -> int {
            static constexpr f32 kDegreeFactor{ 2.0f / 8.0f };

            auto &self{ *static_cast<OutlineBuilder *>( user ) };
            const auto a{ self.mPen };
            const auto b{ self.ToEms( *control ) };
            const auto c{ self.ToEms( *to ) };
            const auto pieces{ CountPieces( kDegreeFactor * glm::length( a - 2.0f * b + c ) ) };

            for ( u32 piece{ 1 }; piece <= pieces; ++piece ) {
                const auto t{ static_cast<f32>( piece ) / static_cast<f32>( pieces ) };
                self.LineTo( glm::mix( glm::mix( a, b, t ), glm::mix( b, c, t ), t ) );
            }

            return 0;
        }

        static auto OnCubic( const FT_Vector *first, const FT_Vector *second, const FT_Vector *to, void *user ) -> int {
            static constexpr f32 kDegreeFactor{ 6.0f / 8.0f };

            auto &self{ *static_cast<OutlineBuilder *>( user ) };
            const auto a{ self.mPen };
            const auto b{ self.ToEms( *first ) };
            const auto c{ self.ToEms( *second ) };
            const auto d{ self.ToEms( *to ) };
            const auto difference{ glm::max( glm::length( a - 2.0f * b + c ), glm::length( b - 2.0f * c + d ) ) };
            const auto pieces{ CountPieces( kDegreeFactor * difference ) };

            for ( u32 piece{ 1 }; piece <= pieces; ++piece ) {
                const auto t{ static_cast<f32>( piece ) / static_cast<f32>( pieces ) };
                const auto ab{ glm::mix( a, b, t ) };
                const auto bc{ glm::mix( b, c, t ) };
                const auto cd{ glm::mix( c, d, t ) };
                self.LineTo( glm::mix( glm::mix( ab, bc, t ), glm::mix( bc, cd, t ), t ) );
            }

            return 0;
        }
    };

    auto ReadGlyphOutline( FontFace &face, u32 codepoint ) -> GlyphOutline {
        MKT_BEGIN_PROFILER();

        GlyphOutline outline{};
        auto *source{ face.GetFace() };

        if ( !face.HasOutlines() || FT_Load_Glyph( source, face.GetGlyphIndex( codepoint ), FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP ) != 0 ||
             source->glyph->format != FT_GLYPH_FORMAT_OUTLINE ) {
            return outline;
        }

        OutlineBuilder builder{ .mOutline = outline, .mScale = 1.0f / static_cast<f32>( source->units_per_EM ) };
        const FT_Outline_Funcs functions{
            .move_to = &OutlineBuilder::OnMove,
            .line_to = &OutlineBuilder::OnLine,
            .conic_to = &OutlineBuilder::OnQuadratic,
            .cubic_to = &OutlineBuilder::OnCubic,
        };

        FT_Outline_Decompose( &source->glyph->outline, &functions, &builder );
        return outline;
    }

    // ------------------------------------------------------------ mesh

    static auto ToPaths( const GlyphOutline &outline ) -> Clipper2Lib::PathsD {
        Clipper2Lib::PathsD paths{};

        for ( const auto &contour: outline.mContours ) {
            auto &path{ paths.emplace_back() };

            for ( const auto &point: contour ) {
                path.emplace_back( point.x, point.y );
            }
        }

        return paths;
    }

    using TrianglePoint = std::array<f64, 2>;

    // One polygon with its holes becomes triangles; what lies inside a hole is a polygon again.
    static auto Triangulate( const Clipper2Lib::PolyPathD &polygon, eastl::vector<eastl::array<float2, 3>> &triangles ) -> void {
        std::vector<std::vector<TrianglePoint>> rings{};
        const auto append{ [&rings]( const Clipper2Lib::PathD &path ) {
            auto &ring{ rings.emplace_back() };

            for ( const auto &point: path ) {
                ring.push_back( { point.x, point.y } );
            }
        } };

        append( polygon.Polygon() );

        for ( const auto &hole: polygon ) {
            append( hole->Polygon() );

            for ( const auto &island: *hole ) {
                Triangulate( *island, triangles );
            }
        }

        std::vector<float2> points{};

        for ( const auto &ring: rings ) {
            for ( const auto &point: ring ) {
                points.emplace_back( static_cast<f32>( point[0] ), static_cast<f32>( point[1] ) );
            }
        }

        const auto indices{ mapbox::earcut<u32>( rings ) };

        for ( usize index{}; index + 2 < indices.size(); index += 3 ) {
            eastl::array triangle{ points[indices[index]], points[indices[index + 1]], points[indices[index + 2]] };
            const auto first{ triangle[1] - triangle[0] };
            const auto second{ triangle[2] - triangle[0] };

            // Counterclockwise.
            if ( first.x * second.y - first.y * second.x < 0.0f ) {
                eastl::swap( triangle[1], triangle[2] );
            }

            triangles.push_back( triangle );
        }
    }

    static auto Triangulate( const Clipper2Lib::PathsD &area, const Clipper2Lib::PathsD &hole ) -> eastl::vector<eastl::array<float2, 3>> {
        Clipper2Lib::ClipperD clipper{ kClipperDigits };
        clipper.AddSubject( area );
        clipper.AddClip( hole );

        Clipper2Lib::PolyTreeD tree{};
        clipper.Execute( Clipper2Lib::ClipType::Difference, Clipper2Lib::FillRule::NonZero, tree );

        eastl::vector<eastl::array<float2, 3>> triangles{};

        for ( const auto &polygon: tree ) {
            Triangulate( *polygon, triangles );
        }

        return triangles;
    }

    // The letter's front inside its bevel. Empty when no bevel fits; bevel is narrowed to one that does.
    static auto InsetFront( const Clipper2Lib::PathsD &paths, f64 &bevel ) -> Clipper2Lib::PathsD {
        for ( u32 attempt{}; attempt < kBevelTries && bevel > 0.0; ++attempt ) {
            auto front{ Clipper2Lib::InflatePaths( paths, -bevel, Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon, kMiterLimit, kClipperDigits ) };

            // A stroke thinner than two bevels breaks apart or disappears.
            if ( front.size() == paths.size() ) {
                return front;
            }

            bevel *= kBevelStep;
        }

        bevel = 0.0;
        return {};
    }

    static auto GetDistance( const Clipper2Lib::PathsD &paths, const float2 &point ) -> f32 {
        auto nearest{ std::numeric_limits<f32>::max() };

        for ( const auto &path: paths ) {
            for ( usize index{}; index < path.size(); ++index ) {
                const float2 start{ path[index].x, path[index].y };
                const auto &next{ path[( index + 1 ) % path.size()] };
                const auto edge{ float2{ next.x, next.y } - start };
                const auto length{ glm::dot( edge, edge ) };
                const auto t{ length > 0.0f ? glm::clamp( glm::dot( point - start, edge ) / length, 0.0f, 1.0f ) : 0.0f };
                nearest = glm::min( nearest, glm::length( point - start - t * edge ) );
            }
        }

        return nearest;
    }

    static auto Weld( const float3 &position ) -> WeldedPoint {
        const auto scaled{ glm::round( position * kWeldScale ) };
        return { static_cast<i64>( scaled.x ), static_cast<i64>( scaled.y ), static_cast<i64>( scaled.z ) };
    }

    // Along +u of the texture coordinates: around the letter on its sides, to the right elsewhere.
    static auto GetTangent( const float3 &normal ) -> float3 {
        static constexpr f32 kSideLimit{ 0.1f };
        static constexpr float3 kRight{ 1.0f, 0.0f, 0.0f };

        return glm::abs( normal.z ) < kSideLimit ? glm::normalize( float3{ -normal.y, normal.x, 0.0f } ) : glm::normalize( kRight - normal * normal.x );
    }

    // Adds a surface with its own shading: faces that meet at a small angle share normals, others keep a hard edge.
    static auto AddSurface( GlyphMeshPart &part, const eastl::vector<SurfaceTriangle> &triangles ) -> void {
        eastl::vector<float3> faces{};// normals as long as twice the faces' areas
        ankerl::unordered_dense::map<WeldedPoint, eastl::vector<u32>, WeldedPointHash> facesAt{};
        faces.reserve( triangles.size() );

        for ( const auto &triangle: triangles ) {
            const auto &[a, b, c]{ triangle.mPositions };
            const auto index{ static_cast<u32>( faces.size() ) };
            faces.push_back( glm::cross( b - a, c - a ) );

            for ( const auto &position: triangle.mPositions ) {
                facesAt[Weld( position )].push_back( index );
            }
        }

        ankerl::unordered_dense::map<WeldedPoint, eastl::vector<u32>, WeldedPointHash> verticesAt{};

        for ( usize triangle{}; triangle < triangles.size(); ++triangle ) {
            const auto area{ glm::length( faces[triangle] ) };

            if ( area <= 0.0f ) {
                continue;
            }

            const auto face{ faces[triangle] / area };

            for ( usize corner{}; corner < 3; ++corner ) {
                const auto &position{ triangles[triangle].mPositions[corner] };
                const auto key{ Weld( position ) };
                float3 normal{};

                for ( const auto neighbor: facesAt[key] ) {
                    if ( glm::dot( faces[neighbor], face ) >= kCreaseCosine * glm::length( faces[neighbor] ) ) {
                        normal += faces[neighbor];
                    }
                }

                const GlyphMeshVertex vertex{
                    .mPosition = position,
                    .mNormal = glm::normalize( normal ),
                    .mTangent = GetTangent( glm::normalize( normal ) ),
                    .mUv = triangles[triangle].mUvs[corner],
                };

                // Corners that agree in everything are one vertex.
                static constexpr f32 kSame{ 1.0e-4f };
                auto &candidates{ verticesAt[key] };
                const auto same{ eastl::find_if( candidates.begin(), candidates.end(), [&]( u32 candidate ) {
                    const auto &other{ part.mVertices[candidate] };
                    return glm::length( other.mNormal - vertex.mNormal ) < kSame && glm::length( other.mUv - vertex.mUv ) < kSame;
                } ) };

                if ( same != candidates.end() ) {
                    part.mIndices.push_back( *same );
                    continue;
                }

                candidates.push_back( static_cast<u32>( part.mVertices.size() ) );
                part.mIndices.push_back( static_cast<u32>( part.mVertices.size() ) );
                part.mVertices.push_back( vertex );
            }
        }
    }

    auto BuildGlyphMesh( const GlyphOutline &outline, const GlyphMeshShape &shape ) -> GlyphMesh {
        MKT_BEGIN_PROFILER();

        GlyphMesh mesh{};

        // Variable fonts draw letters from overlapping parts: join them first.
        const auto paths{ Clipper2Lib::Union( ToPaths( outline ), Clipper2Lib::FillRule::NonZero, kClipperDigits ) };

        if ( paths.empty() ) {
            return mesh;
        }

        f64 bevel{ glm::min( shape.mBevel, shape.mDepth ) };
        const auto inset{ InsetFront( paths, bevel ) };
        const auto shoulder{ shape.mDepth - static_cast<f32>( bevel ) };// where the sides end and the bevel starts

        // The front.
        eastl::vector<SurfaceTriangle> front{};

        for ( const auto &[a, b, c]: Triangulate( bevel > 0.0 ? inset : paths, {} ) ) {
            front.push_back( { .mPositions = { float3{ a, shape.mDepth }, float3{ b, shape.mDepth }, float3{ c, shape.mDepth } }, .mUvs = { a, b, c } } );
        }

        AddSurface( mesh.mFront, front );

        if ( shape.mDepth <= 0.0f ) {
            return mesh;
        }

        // The bevel rises at 45 degrees: as high as the outline is far.
        if ( bevel > 0.0 ) {
            const auto lift{ [&]( const float2 &point ) {
                return float3{ point, shoulder + glm::min( GetDistance( paths, point ), static_cast<f32>( bevel ) ) };
            } };

            eastl::vector<SurfaceTriangle> slope{};

            for ( const auto &[a, b, c]: Triangulate( paths, inset ) ) {
                slope.push_back( { .mPositions = { lift( a ), lift( b ), lift( c ) }, .mUvs = { a, b, c } } );
            }

            AddSurface( mesh.mFront, slope );
        }

        // The back.
        eastl::vector<SurfaceTriangle> back{};

        for ( const auto &[a, b, c]: Triangulate( paths, {} ) ) {
            back.push_back( { .mPositions = { float3{ a, 0.0f }, float3{ c, 0.0f }, float3{ b, 0.0f } }, .mUvs = { a, c, b } } );
        }

        AddSurface( mesh.mFront, back );

        // The sides: a wall along every contour. Outer ones turn counterclockwise and holes clockwise, so
        // the letter is always on the left and the wall faces right.
        eastl::vector<SurfaceTriangle> sides{};

        for ( const auto &path: paths ) {
            f32 along{};

            for ( usize index{}; index < path.size(); ++index ) {
                const float2 start{ path[index].x, path[index].y };
                const auto &next{ path[( index + 1 ) % path.size()] };
                const float2 end{ next.x, next.y };
                const auto after{ along + glm::length( end - start ) };

                const float3 lowStart{ start, 0.0f };
                const float3 lowEnd{ end, 0.0f };
                const float3 highStart{ start, shoulder };
                const float3 highEnd{ end, shoulder };

                sides.push_back( { .mPositions = { lowStart, lowEnd, highEnd }, .mUvs = { float2{ along, 0.0f }, float2{ after, 0.0f }, float2{ after, shoulder } } } );
                sides.push_back( { .mPositions = { lowStart, highEnd, highStart }, .mUvs = { float2{ along, 0.0f }, float2{ after, shoulder }, float2{ along, shoulder } } } );
                along = after;
            }
        }

        AddSurface( mesh.mSides, sides );
        return mesh;
    }
}// namespace mikoto::text
