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

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/numeric.h>
#include <EASTL/sort.h>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <Assets/Groom.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

namespace mikoto::asset {
    using namespace core;

    // .mkgroom header.
    static constexpr eastl::array<char, 4> kGroomMagic{ 'M', 'K', 'G', 'R' };
    static constexpr u32 kGroomVersion{ 1 };

    // Hair cap: the scalp is the sphere above this height, plus the back of the head above the
    // nape; the face ( +Z, below the hairline ) stays bare.
    static constexpr f32 kScalpLowest{ -0.35f };
    static constexpr f32 kHairline{ 0.3f };
    static constexpr f32 kFaceForward{ 0.2f };
    static constexpr f32 kScalpClearance{ 1.01f };// strands stay just outside the head

    // Each step turns half way toward the strand's growth target.
    static constexpr f32 kSteering{ 0.5f };

    static constexpr float3 kDown{ 0.0f, -1.0f, 0.0f };
    static constexpr float3 kBack{ 0.0f, 0.0f, -1.0f };

    // Roots keep this share of the surface normal at full droop, so strands lie close to the
    // surface without growing into it.
    static constexpr f32 kRootLift{ 0.2f };

    // A pull this close to the normal has no direction along the surface.
    static constexpr f32 kMinimumCombLengthSquared{ 1e-3f };

    using Path = eastl::fixed_vector<float3, kGroomMaximumPoints, false>;

    // PCG ( O'Neill 2014 ) LCG step with the top bits as a float in [0, 1).
    class GroomRandom {
    public:
        explicit GroomRandom( u32 seed ) : mState{ u64{ seed } * 0x9E3779B97F4A7C15ull + 1u } {
        }

        auto Next() -> f32 {
            mState = mState * 6364136223846793005ull + 1442695040888963407ull;
            return static_cast<f32>( static_cast<u32>( mState >> 40 ) ) / static_cast<f32>( 1u << 24 );
        }

        auto Direction() -> float3 {
            const f32 z{ Next() * 2.0f - 1.0f };
            const f32 phi{ Next() * glm::two_pi<f32>() };
            const f32 r{ std::sqrt( glm::max( 0.0f, 1.0f - z * z ) ) };
            return { r * std::cos( phi ), r * std::sin( phi ), z };
        }

    private:
        u64 mState{};
    };

    // Two unit vectors perpendicular to @p direction and to each other ( Frisvad 2012, revised ).
    static auto GetBasis( const float3 &direction, float3 &first, float3 &second ) -> void {
        const f32 sign{ direction.z >= 0.0f ? 1.0f : -1.0f };
        const f32 a{ -1.0f / ( sign + direction.z ) };
        const f32 b{ direction.x * direction.y * a };
        first = { 1.0f + sign * direction.x * direction.x * a, sign * b, -sign * direction.x };
        second = { b, sign + direction.y * direction.y * a, -direction.y };
    }

    // The comb direction at a root: @p pull projected onto the surface ( p - n ( p . n ) ), or
    // @p fallback projected where @p pull is along the normal.
    static auto GetCombDirection( const float3 &normal, const float3 &pull, const float3 &fallback ) -> float3 {
        for ( const auto &candidate: { pull, fallback } ) {
            const float3 along{ candidate - normal * glm::dot( candidate, normal ) };

            if ( glm::dot( along, along ) > kMinimumCombLengthSquared ) {
                return glm::normalize( along );
            }
        }

        return pull;
    }

    // A strand's centre line. It leaves the surface combed: the normal n tilted toward the comb
    // direction c by mDroop, keeping kRootLift of the normal,
    //
    //   d_0 = normalize( lerp( n, c, mDroop ( 1 - kRootLift ) ) )
    //
    // then turns toward lerp( d_0, down, mDroop t ) along its length t ( smoothed ), with a little
    // random frizz per segment. Combed roots let hair lie on the scalp and fur on the body instead
    // of standing out like quills. With @p sphere > 0, points stay outside it.
    static auto GrowPath( const float3 &root, const float3 &normal, const float3 &comb, f32 length, const GroomShape &shape, GroomRandom &random, f32 sphere ) -> Path {
        const u32 points{ shape.mPointsPerStrand };
        const f32 segment{ length / static_cast<f32>( points - 1 ) };
        const float3 start{ glm::normalize( glm::mix( normal, comb, shape.mDroop * ( 1.0f - kRootLift ) ) ) };
        Path path{ root };
        float3 direction{ start };
        float3 position{ root };

        for ( u32 point{ 1 }; point < points; ++point ) {
            const f32 t{ static_cast<f32>( point ) / static_cast<f32>( points - 1 ) };
            const auto target{ glm::normalize( glm::mix( start, kDown, shape.mDroop * glm::smoothstep( 0.0f, 1.0f, t ) ) + 1e-4f * kBack ) };
            direction = glm::normalize( glm::mix( direction, target, kSteering ) + shape.mFrizz * random.Direction() );
            position += direction * segment;

            if ( sphere > 0.0f ) {
                const f32 distance{ glm::length( position ) };
                position = distance < sphere * kScalpClearance ? position / glm::max( distance, 1e-6f ) * sphere * kScalpClearance : position;
            }

            path.push_back( position );
        }

        return path;
    }

    // A clump member: its own path pulled toward the clump's strand toward the tip, then curled.
    static auto ShapeMember( Path path, const Path &clump, const GroomShape &shape, f32 phase, f32 sphere ) -> Path {
        const u32 points{ static_cast<u32>( path.size() ) };

        for ( u32 point{ 1 }; point < points; ++point ) {
            const f32 t{ static_cast<f32>( point ) / static_cast<f32>( points - 1 ) };
            path[point] = glm::mix( path[point], clump[point], shape.mClumping * t );
        }

        if ( shape.mCurlRadius > 0.0f ) {
            Path curled{ path };

            for ( u32 point{ 1 }; point < points; ++point ) {
                const f32 t{ static_cast<f32>( point ) / static_cast<f32>( points - 1 ) };
                const auto along{ glm::normalize( path[point] - path[point - 1] + 1e-6f * kDown ) };
                float3 first{};
                float3 second{};
                GetBasis( along, first, second );

                const f32 angle{ glm::two_pi<f32>() * shape.mCurlTurns * t + phase };
                curled[point] = path[point] + ( first * std::cos( angle ) + second * std::sin( angle ) ) * shape.mCurlRadius * t;
            }

            path = curled;
        }

        if ( sphere > 0.0f ) {
            for ( auto &position: path ) {
                const f32 distance{ glm::length( position ) };
                position = distance < sphere ? position / glm::max( distance, 1e-6f ) * sphere : position;
            }
        }

        return path;
    }

    static auto AppendPath( Groom &groom, const Path &path, const GroomShape &shape, float2 uv, u32 guide, GroomGroup group ) -> void {
        const u32 points{ static_cast<u32>( path.size() ) };

        for ( u32 point{}; point < points; ++point ) {
            const f32 t{ static_cast<f32>( point ) / static_cast<f32>( points - 1 ) };
            groom.mPoints.emplace_back( path[point], glm::mix( shape.mRootRadius, shape.mTipRadius, t ) );
        }

        groom.mRootUVs.push_back( uv );
        groom.mGuides.push_back( guide );
        groom.mGroups.push_back( group );
    }

    static auto Validate( const GroomShape &shape ) -> void {
        if ( shape.mPointsPerStrand < kGroomMinimumPoints || shape.mPointsPerStrand > kGroomMaximumPoints ) {
            MKT_THROW_INVALID_ARGUMENT( "A groom strand has 3 to 32 points." );
        }

        if ( shape.mStrandCount == 0 || shape.mStrandCount > kGroomMaximumStrands || shape.mClumpCount == 0 || shape.mLength <= 0.0f ) {
            MKT_THROW_INVALID_ARGUMENT( "A groom needs strands, clumps and a positive length." );
        }
    }

    // =================================================
    // Groom
    // =================================================

    auto Groom::GetStrandCount() const -> u32 {
        return mPointsPerStrand == 0 ? 0u : static_cast<u32>( mPoints.size() / mPointsPerStrand );
    }

    auto Groom::GetGuideCount() const -> u32 {
        u32 guides{};

        for ( u32 strand{}; strand < mGuides.size(); ++strand ) {
            guides += mGuides[strand] == strand ? 1u : 0u;
        }

        return guides;
    }

    auto Groom::IsValid() const -> bool {
        const auto strands{ GetStrandCount() };
        return strands > 0 && mPoints.size() == usize{ strands } * mPointsPerStrand && mRootUVs.size() == strands &&
               mGuides.size() == strands && mGroups.size() == strands &&
               eastl::all_of( mGuides.begin(), mGuides.end(), [strands]( u32 guide ) { return guide < strands; } );
    }

    auto Groom::ComputeBounds() -> void {
        mMinimum = float3{ std::numeric_limits<f32>::max() };
        mMaximum = float3{ std::numeric_limits<f32>::lowest() };

        for ( const auto &point: mPoints ) {
            mMinimum = glm::min( mMinimum, float3{ point } - point.w );
            mMaximum = glm::max( mMaximum, float3{ point } + point.w );
        }
    }

    // A fitted sphere is trusted only when it is no wider than this many times the roots'
    // extent: roots on a nearly flat patch give huge, meaningless spheres.
    static constexpr f64 kMaximumScalpToExtent{ 4.0 };
    static constexpr f64 kSingularDeterminant{ 1e-18 };

    auto FitScalp( const Groom &groom ) -> GroomScalp {
        const auto strands{ groom.GetStrandCount() };

        if ( strands == 0 ) {
            return {};
        }

        // Centre the roots first: the normal equations are far better conditioned near zero.
        glm::dvec3 mean{};
        glm::dvec3 low{ std::numeric_limits<f64>::max() };
        glm::dvec3 high{ std::numeric_limits<f64>::lowest() };

        for ( u32 strand{}; strand < strands; ++strand ) {
            const glm::dvec3 root{ float3{ groom.mPoints[usize{ strand } * groom.mPointsPerStrand] } };
            mean += root;
            low = glm::min( low, root );
            high = glm::max( high, root );
        }

        mean /= static_cast<f64>( strands );
        const f64 extent{ glm::length( high - low ) };
        const GroomScalp fallback{ .mCentre = float3{ mean }, .mRadius = static_cast<f32>( glm::max( 0.5 * extent, 1e-6 ) ) };

        // A sphere |p - c|^2 = r^2 is linear in ( 2c, r^2 - |c|^2 ):
        //   2 c . p + k = |p|^2,   k = r^2 - |c|^2
        // so the least-squares sphere solves the 4x4 normal equations of A u = b with rows
        // A = ( p, 1 ), b = |p|^2 ( Pratt's algebraic fit ).
        glm::dmat4 normal{ 0.0 };
        glm::dvec4 right{ 0.0 };

        for ( u32 strand{}; strand < strands; ++strand ) {
            const glm::dvec3 root{ glm::dvec3{ float3{ groom.mPoints[usize{ strand } * groom.mPointsPerStrand] } } - mean };
            const glm::dvec4 row{ root, 1.0 };
            normal += glm::outerProduct( row, row );
            right += row * glm::dot( root, root );
        }

        if ( glm::abs( glm::determinant( normal ) ) < kSingularDeterminant ) {
            return fallback;
        }

        const auto solution{ glm::inverse( normal ) * right };
        const glm::dvec3 centre{ 0.5 * glm::dvec3{ solution } };
        const f64 squared{ solution.w + glm::dot( centre, centre ) };

        if ( squared <= 0.0 || std::sqrt( squared ) > kMaximumScalpToExtent * extent ) {
            return fallback;
        }

        return { .mCentre = float3{ centre + mean }, .mRadius = static_cast<f32>( std::sqrt( squared ) ) };
    }

    auto FitToHead( Groom &groom, f32 radius ) -> void {
        const auto scalp{ FitScalp( groom ) };

        if ( scalp.mRadius <= 0.0f ) {
            return;
        }

        const f32 scale{ radius / scalp.mRadius };

        for ( auto &point: groom.mPoints ) {
            point = float4{ ( float3{ point } - scalp.mCentre ) * scale, point.w * scale };
        }

        groom.ComputeBounds();
    }

    auto Groom::AssignGuidesByRoot( u32 guides ) -> void {
        const auto strands{ GetStrandCount() };
        float3 low{ std::numeric_limits<f32>::max() };
        float3 high{ std::numeric_limits<f32>::lowest() };

        for ( u32 strand{}; strand < strands; ++strand ) {
            low = glm::min( low, float3{ mPoints[usize{ strand } * mPointsPerStrand] } );
            high = glm::max( high, float3{ mPoints[usize{ strand } * mPointsPerStrand] } );
        }

        // About @p guides cells over the roots' box.
        const auto cells{ glm::max( 1.0f, std::cbrt( static_cast<f32>( glm::max( guides, 1u ) ) ) ) };
        const auto size{ glm::max( high - low, float3{ 1e-6f } ) / cells };
        ankerl::unordered_dense::map<u64, u32> first{};
        mGuides.resize( strands );

        for ( u32 strand{}; strand < strands; ++strand ) {
            const auto cell{ glm::min( glm::uvec3{ ( float3{ mPoints[usize{ strand } * mPointsPerStrand] } - low ) / size }, glm::uvec3{ static_cast<u32>( cells ) } ) };
            const u64 key{ ( u64{ cell.x } << 42 ) | ( u64{ cell.y } << 21 ) | u64{ cell.z } };
            mGuides[strand] = first.try_emplace( key, strand ).first->second;
        }
    }

    // =================================================
    // Generators
    // =================================================

    // Lies on the scalp: the top, and the back above the nape; not the face.
    static auto IsScalp( const float3 &direction ) -> bool {
        return direction.y > kScalpLowest && ( direction.y > kHairline || direction.z < kFaceForward );
    }

    auto GenerateHairCap( const GroomShape &shape, f32 radius ) -> Groom {
        Validate( shape );

        GroomRandom random{ shape.mSeed };
        Groom groom{};
        groom.mPointsPerStrand = shape.mPointsPerStrand;

        const u32 clumps{ glm::min( shape.mClumpCount, shape.mStrandCount ) };
        // Spread of a clump's roots: the angular radius of its share of the scalp ( about half the sphere ).
        const f32 spread{ std::sqrt( glm::two_pi<f32>() / static_cast<f32>( clumps ) ) * 0.5f };

        for ( u32 clump{}; clump < clumps; ++clump ) {
            float3 centre{ random.Direction() };

            while ( !IsScalp( centre ) ) {
                centre = random.Direction();
            }

            const u32 begin{ clump * shape.mStrandCount / clumps };
            const u32 end{ ( clump + 1 ) * shape.mStrandCount / clumps };
            const u32 guide{ static_cast<u32>( groom.mRootUVs.size() ) };
            const f32 length{ shape.mLength * ( 1.0f - shape.mLengthVariation * random.Next() ) };
            // Hair is combed back over the top and front of the head, and down at the back.
            const auto clumpPath{ GrowPath( centre * radius, centre, GetCombDirection( centre, kBack, kDown ), length, shape, random, radius ) };

            float3 first{};
            float3 second{};
            GetBasis( centre, first, second );

            for ( u32 strand{ begin }; strand < end; ++strand ) {
                // The clump's own strand first ( its guide ), then members around it.
                float3 direction{ centre };

                if ( strand != begin ) {
                    const f32 angle{ random.Next() * glm::two_pi<f32>() };
                    const f32 offset{ spread * std::sqrt( random.Next() ) };
                    direction = glm::normalize( centre + ( first * std::cos( angle ) + second * std::sin( angle ) ) * offset );
                }

                const f32 memberLength{ shape.mLength * ( 1.0f - shape.mLengthVariation * random.Next() ) };
                auto path{ strand == begin ? clumpPath
                                           : GrowPath( direction * radius, direction, GetCombDirection( direction, kBack, kDown ), memberLength, shape, random, radius ) };
                path = ShapeMember( path, clumpPath, shape, random.Next() * glm::two_pi<f32>(), radius );

                const float2 uv{ std::atan2( direction.x, direction.z ) / glm::two_pi<f32>() + 0.5f, std::asin( glm::clamp( direction.y, -1.0f, 1.0f ) ) / glm::pi<f32>() + 0.5f };
                AppendPath( groom, path, shape, uv, guide, GroomGroup::eHair );
            }
        }

        groom.ComputeBounds();
        return groom;
    }

    auto GenerateFur( const GroomShape &shape, eastl::span<const float3> positions, eastl::span<const float3> normals, eastl::span<const u32> indices ) -> Groom {
        Validate( shape );

        if ( indices.size() < 3 || normals.size() != positions.size() ) {
            MKT_THROW_INVALID_ARGUMENT( "Fur needs a triangle mesh with normals." );
        }

        // Roots spread by area: a cumulative distribution over the triangles.
        const usize triangles{ indices.size() / 3 };
        eastl::vector<f32> cumulative( triangles );
        f32 total{};

        for ( usize triangle{}; triangle < triangles; ++triangle ) {
            const auto &a{ positions[indices[triangle * 3]] };
            const auto &b{ positions[indices[triangle * 3 + 1]] };
            const auto &c{ positions[indices[triangle * 3 + 2]] };
            total += 0.5f * glm::length( glm::cross( b - a, c - a ) );
            cumulative[triangle] = total;
        }

        if ( total <= 0.0f ) {
            MKT_THROW_INVALID_ARGUMENT( "Fur needs a mesh with area." );
        }

        GroomRandom random{ shape.mSeed };
        eastl::vector<float3> roots( shape.mStrandCount );
        eastl::vector<float3> rootNormals( shape.mStrandCount );

        for ( u32 strand{}; strand < shape.mStrandCount; ++strand ) {
            const auto found{ eastl::lower_bound( cumulative.begin(), cumulative.end(), random.Next() * total ) };
            const usize triangle{ eastl::min<usize>( static_cast<usize>( found - cumulative.begin() ), triangles - 1 ) };

            // Uniform barycentrics ( Turk 1990 ).
            const f32 r{ std::sqrt( random.Next() ) };
            const f32 s{ random.Next() };
            const float3 weights{ 1.0f - r, r * ( 1.0f - s ), r * s };
            const u32 i0{ indices[triangle * 3] };
            const u32 i1{ indices[triangle * 3 + 1] };
            const u32 i2{ indices[triangle * 3 + 2] };

            roots[strand] = positions[i0] * weights.x + positions[i1] * weights.y + positions[i2] * weights.z;
            rootNormals[strand] = glm::normalize( normals[i0] * weights.x + normals[i1] * weights.y + normals[i2] * weights.z + 1e-6f * kDown );
        }

        // The first roots are the clump centres; every root joins its nearest centre.
        const u32 clumps{ glm::min( shape.mClumpCount, shape.mStrandCount ) };
        eastl::vector<u32> clumpOf( shape.mStrandCount );

        for ( u32 strand{}; strand < shape.mStrandCount; ++strand ) {
            u32 nearest{};
            f32 best{ std::numeric_limits<f32>::max() };

            for ( u32 clump{}; clump < clumps; ++clump ) {
                const f32 distance{ glm::dot( roots[strand] - roots[clump], roots[strand] - roots[clump] ) };

                if ( distance < best ) {
                    best = distance;
                    nearest = clump;
                }
            }

            clumpOf[strand] = strand < clumps ? strand : nearest;
        }

        // Stored clump by clump, its centre first.
        eastl::vector<u32> order( shape.mStrandCount );
        eastl::iota( order.begin(), order.end(), 0u );
        eastl::stable_sort( order.begin(), order.end(), [&]( u32 a, u32 b ) {
            return clumpOf[a] != clumpOf[b] ? clumpOf[a] < clumpOf[b] : ( a == clumpOf[a] ) > ( b == clumpOf[b] );
        } );

        Groom groom{};
        groom.mPointsPerStrand = shape.mPointsPerStrand;
        eastl::vector<Path> clumpPaths( clumps );
        eastl::vector<u32> guides( clumps );

        for ( const u32 strand: order ) {
            const u32 clump{ clumpOf[strand] };
            const f32 length{ shape.mLength * ( 1.0f - shape.mLengthVariation * random.Next() ) };
            // Fur is combed down the body, and back where the surface faces up or down.
            const auto &normal{ rootNormals[strand] };
            auto path{ GrowPath( roots[strand], normal, GetCombDirection( normal, kDown, kBack ), length, shape, random, 0.0f ) };

            if ( strand == clump ) {
                clumpPaths[clump] = path;
                guides[clump] = static_cast<u32>( groom.mRootUVs.size() );
            }
            else {
                // The member follows its centre's shape, offset to its own root.
                Path relative{ clumpPaths[clump] };

                for ( auto &point: relative ) {
                    point += roots[strand] - clumpPaths[clump][0];
                }

                path = ShapeMember( path, relative, shape, random.Next() * glm::two_pi<f32>(), 0.0f );
            }

            AppendPath( groom, path, shape, float2{}, guides[clump], GroomGroup::eFur );
        }

        groom.ComputeBounds();
        return groom;
    }

    auto AppendStrand( Groom &groom, eastl::span<const float3> curve, eastl::span<const f32> radii, float2 rootUV, GroomGroup group ) -> void {
        const u32 points{ groom.mPointsPerStrand };

        if ( curve.size() < 2 || points < kGroomMinimumPoints || points > kGroomMaximumPoints ) {
            return;
        }

        // Arc length at each input point.
        eastl::vector<f32> lengths( curve.size(), 0.0f );

        for ( usize index{ 1 }; index < curve.size(); ++index ) {
            lengths[index] = lengths[index - 1] + glm::length( curve[index] - curve[index - 1] );
        }

        const f32 total{ glm::max( lengths.back(), 1e-6f ) };
        usize segment{};

        for ( u32 point{}; point < points; ++point ) {
            const f32 target{ total * static_cast<f32>( point ) / static_cast<f32>( points - 1 ) };

            while ( segment + 2 < curve.size() && lengths[segment + 1] < target ) {
                ++segment;
            }

            const f32 span{ glm::max( lengths[segment + 1] - lengths[segment], 1e-9f ) };
            const f32 t{ glm::clamp( ( target - lengths[segment] ) / span, 0.0f, 1.0f ) };
            const f32 radius{ radii.empty() ? 0.0f : glm::mix( radii[glm::min( segment, radii.size() - 1 )], radii[glm::min( segment + 1, radii.size() - 1 )], t ) };
            groom.mPoints.emplace_back( glm::mix( curve[segment], curve[segment + 1], t ), radius );
        }

        groom.mRootUVs.push_back( rootUV );
        groom.mGuides.push_back( groom.GetStrandCount() - 1 );
        groom.mGroups.push_back( group );
    }

    // =================================================
    // Cooked files
    // =================================================

    template<typename T>
    static auto WriteArray( std::ofstream &file, const eastl::vector<T> &values ) -> void {
        file.write( reinterpret_cast<const char *>( values.data() ), static_cast<std::streamsize>( values.size() * sizeof( T ) ) );
    }

    template<typename T>
    static auto ReadArray( std::ifstream &file, eastl::vector<T> &values, usize count ) -> void {
        values.resize( count );
        file.read( reinterpret_cast<char *>( values.data() ), static_cast<std::streamsize>( count * sizeof( T ) ) );
    }

    auto WriteGroom( const Groom &groom, const filesystem::Path &path ) -> void {
        if ( !groom.IsValid() ) {
            MKT_THROW_INVALID_ARGUMENT( "Cannot write an invalid groom." );
        }

        std::ofstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::trunc };
        const u32 header[]{ kGroomVersion, groom.GetStrandCount(), groom.mPointsPerStrand };
        file.write( kGroomMagic.data(), kGroomMagic.size() );
        file.write( reinterpret_cast<const char *>( header ), sizeof( header ) );
        WriteArray( file, groom.mPoints );
        WriteArray( file, groom.mRootUVs );
        WriteArray( file, groom.mGuides );
        WriteArray( file, groom.mGroups );

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write the groom file." );
        }
    }

    auto ReadGroom( const filesystem::Path &path ) -> Groom {
        std::ifstream file{ path.GetPathTyped<std::filesystem::path>(), std::ios::binary };

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Cannot open the groom file '{}'.", path.GetC_Str() ) );
        }

        eastl::array<char, 4> magic{};
        u32 header[3]{};
        file.read( magic.data(), magic.size() );
        file.read( reinterpret_cast<char *>( header ), sizeof( header ) );

        if ( !file || magic != kGroomMagic || header[0] != kGroomVersion || header[1] == 0 || header[1] > kGroomMaximumStrands ||
             header[2] < kGroomMinimumPoints || header[2] > kGroomMaximumPoints ) {
            MKT_THROW_RUNTIME_ERROR( "Not a groom file, or a newer version." );
        }

        Groom groom{};
        groom.mPointsPerStrand = header[2];
        ReadArray( file, groom.mPoints, usize{ header[1] } * header[2] );
        ReadArray( file, groom.mRootUVs, header[1] );
        ReadArray( file, groom.mGuides, header[1] );
        ReadArray( file, groom.mGroups, header[1] );

        if ( !file || !groom.IsValid() ) {
            MKT_THROW_RUNTIME_ERROR( "The groom file is truncated or damaged." );
        }

        groom.ComputeBounds();
        return groom;
    }

}// namespace mikoto::asset
