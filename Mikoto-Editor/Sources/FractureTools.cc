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


#include <cstring>

#include <ankerl/unordered_dense.h>

#include <glm/glm.hpp>

#include <Assets/AssetModel.hh>
#include <Assets/Image.hh>
#include <Assets/ImageProcessing.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Renderer/Core/MeshRenderData.hh>

#include <Scene/Actor.hh>
#include <Scene/Component.hh>
#include <Scene/Systems/DestructibleSystem.hh>
#include <Scene/World.hh>

#include <Application/FractureTools.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    // Faces that differ less than this ( cosine ) look like one.
    static constexpr f32 kSameFace{ 0.9f };

    // Corners closer than this share of the largest coordinate are one corner.
    static constexpr f32 kWeldShare{ 1.0e-5f };

    // Rec. 709, for the brightness of a picture.
    static constexpr float3 kLuminance{ 0.2126f, 0.7152f, 0.0722f };

    auto ApplyBreakableMaterial( scene::DestructibleComponent &component, const BreakableMaterial material ) -> void {
        // Strengths are what looks right with cracks that open a millimetre, not what laboratories measure:
        // real glass bears more, and needs far less energy once it has a crack.
        switch ( material ) {
            case BreakableMaterial::eBrick:
                component.mDensity = 1900.0f;
                component.mStrength = 4.0e5f;
                component.mInnerStrength = 6.0f;
                component.mHitSpeed = 2.0f;
                component.mHitRadius = 0.35f;
                component.mFriction = 0.7f;
                component.mRestitution = 0.05f;
                break;
            case BreakableMaterial::eGlass:
                component.mDensity = 2500.0f;
                component.mStrength = 2.0e6f;
                component.mInnerStrength = 1.0f;
                component.mHitSpeed = 1.5f;
                component.mHitRadius = 1.2f;
                component.mFriction = 0.4f;
                component.mRestitution = 0.1f;
                break;
            case BreakableMaterial::eWood:
                component.mDensity = 600.0f;
                component.mStrength = 1.5e6f;
                component.mInnerStrength = 2.0f;
                component.mHitSpeed = 3.0f;
                component.mHitRadius = 0.3f;
                component.mFriction = 0.5f;
                component.mRestitution = 0.15f;
                break;
            default:
                component.mDensity = 2400.0f;
                component.mStrength = 2.0e6f;
                component.mInnerStrength = 2.0f;
                component.mHitSpeed = 2.0f;
                component.mHitRadius = 0.4f;
                component.mFriction = 0.6f;
                component.mRestitution = 0.05f;
                break;
        }

        component.Sanitize();
    }

    auto MakeFractureRecipe( const BreakableMaterial material, const float3 &size ) -> FractureRecipe {
        FractureRecipe recipe{};
        recipe.mCuts.clear();

        const f32 longest{ glm::max( size.x, glm::max( size.y, size.z ) ) };
        const f32 thinnest{ glm::min( size.x, glm::min( size.y, size.z ) ) };

        switch ( material ) {
            case BreakableMaterial::eBrick:
                recipe.mCuts.push_back( { .mPattern = FracturePattern::eBricks } );
                recipe.mCuts.push_back( { .mPattern = FracturePattern::eEven, .mPieces = 3 } );
                break;
            case BreakableMaterial::eGlass: {
                float3 normal{ 0.0f };
                normal[size.x == thinnest ? 0 : size.y == thinnest ? 1 : 2] = 1.0f;
                recipe.mCuts.push_back( {
                    .mPattern = FracturePattern::eImpact,
                    .mRadius = longest * 0.75f,
                    .mNormal = normal,
                    .mRings = 7,
                    .mSpokes = 13,
                    .mUnevenness = 0.4f,
                } );
                break;
            }
            case BreakableMaterial::eWood: {
                static constexpr f32 kSplinter{ 6.0f };
                float3 stretch{ 1.0f };
                stretch[size.x == longest ? 0 : size.y == longest ? 1 : 2] = kSplinter;
                recipe.mCuts.push_back( { .mPattern = FracturePattern::eEven, .mPieces = 14, .mStretch = stretch } );
                recipe.mCuts.push_back( { .mPattern = FracturePattern::eEven, .mPieces = 3, .mStretch = stretch } );
                recipe.mRoughness = 0.01f;
                recipe.mRoughnessSize = 0.03f;
                break;
            }
            default:
                recipe.mCuts.push_back( { .mPattern = FracturePattern::eEven, .mPieces = 12 } );
                recipe.mCuts.push_back( { .mPattern = FracturePattern::eEven, .mPieces = 8 } );
                recipe.mRoughness = glm::min( 0.02f, thinnest * 0.1f );
                break;
        }

        return recipe;
    }

    auto CollectFractureSources( const scene::World &world, const scene::Actor &actor, const bool includesChildren ) -> eastl::vector<FractureSource> {
        const auto &registry{ world.GetRegistry() };
        const auto toActor{ glm::inverse( actor.GetComponent<scene::TransformComponent>().GetWorldTransform() ) };
        eastl::vector<FractureSource> sources{};

        for ( const auto entity: scene::DestructibleSystem::CollectMeshes( world, actor.Get(), includesChildren ) ) {
            const auto *node{ registry.get<scene::MeshComponent>( entity ).GetMesh() };
            const auto data{ node ? node->GetRenderData() : renderer::MeshRenderDataHandle{} };

            if ( !data || data->GetIndices().empty() ) {
                continue;
            }

            const auto toOwner{ entity == actor.Get() ? float4x4{ 1.0f } : float4x4{ toActor * registry.get<scene::TransformComponent>( entity ).GetWorldTransform() } };
            const float3x3 toOwnerNormal{ glm::transpose( glm::inverse( float3x3{ toOwner } ) ) };
            const auto attributes{ data->GetAttributes() };
            const auto read{ [&]( const renderer::MeshStream stream, const u32 vertex, auto &value ) {
                const auto index{ static_cast<usize>( stream ) };
                const auto offset{ data->GetOffsets()[index] + u64{ vertex } * renderer::kMeshStreamStrides[index] };

                if ( offset + sizeof( value ) <= attributes.size() ) {
                    std::memcpy( &value, attributes.data() + offset, sizeof( value ) );
                }
            } };

            auto &source{ sources.emplace_back() };
            source.mMaterial = static_cast<u32>( sources.size() - 1 );
            source.mName = registry.get<scene::TagComponent>( entity ).GetTag();
            source.mVertices.resize( data->GetVertexCount() );

            for ( u32 vertex{}; vertex < data->GetVertexCount(); ++vertex ) {
                auto &target{ source.mVertices[vertex] };
                read( renderer::MeshStream::Position, vertex, target.mPosition );
                read( renderer::MeshStream::Normal, vertex, target.mNormal );
                read( renderer::MeshStream::UV0, vertex, target.mUv );

                const auto normal{ toOwnerNormal * target.mNormal };
                const f32 length{ glm::length( normal ) };
                target.mPosition = float3{ toOwner * float4{ target.mPosition, 1.0f } };
                target.mNormal = length > 0.0f ? normal / length : float3{ 0.0f, 1.0f, 0.0f };
            }

            const auto indices{ data->GetIndices() };
            source.mIndices.assign( indices.begin(), indices.end() );

            // A mirrored part shows its other side.
            if ( glm::determinant( float3x3{ toOwner } ) < 0.0f ) {
                for ( usize first{}; first + 2 < source.mIndices.size(); first += 3 ) {
                    eastl::swap( source.mIndices[first + 1], source.mIndices[first + 2] );
                }
            }
        }

        return sources;
    }

    auto LoadFracturePicture( const filesystem::Path &path ) -> FracturePicture {
        const auto image{ asset::ProcessImage2D( path ) };

        if ( !image || !image->mBufferSpan ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The picture '{}' can't be read", path.GetC_Str() ) );
        }

        const auto *bytes{ static_cast<const u8 *>( image->mBufferSpan->GetData() ) };
        const usize texels{ usize{ image->mWidth } * image->mHeight };
        FracturePicture picture{ .mWidth = image->mWidth, .mHeight = image->mHeight };
        picture.mPixels.resize( texels );

        for ( usize texel{}; texel < texels; ++texel ) {
            float3 color{};

            if ( image->mFormat == asset::ImageFormat::eRGBA32_FLOAT ) {
                std::memcpy( &color, bytes + texel * sizeof( float4 ), sizeof( color ) );
            }
            else if ( image->mFormat == asset::ImageFormat::eRGBA8_UINT ) {
                static constexpr usize kChannels{ 4 };
                static constexpr f32 kWhite{ 255.0f };
                color = float3{ bytes[texel * kChannels], bytes[texel * kChannels + 1], bytes[texel * kChannels + 2] } / kWhite;
            }
            else {
                MKT_THROW_RUNTIME_ERROR( string::Format( "The picture '{}' is compressed; use a PNG", path.GetC_Str() ) );
            }

            picture.mPixels[texel] = static_cast<u8>( glm::clamp( glm::dot( color, kLuminance ), 0.0f, 1.0f ) * 255.0f );
        }

        return picture;
    }

    auto FindFractureEdges( const asset::Fracture &fracture ) -> eastl::vector<FractureEdge> {
        MKT_BEGIN_PROFILER();

        struct Side {
            float3 mNormal{};
            uint2 mCorners{};
            u32 mCount{};
            bool mIsSharp{};
        };

        eastl::vector<FractureEdge> edges{};
        f32 largest{};

        for ( const auto &vertex: fracture.mVertices ) {
            largest = glm::max( largest, glm::max( glm::abs( vertex.mPosition.x ), glm::max( glm::abs( vertex.mPosition.y ), glm::abs( vertex.mPosition.z ) ) ) );
        }

        // Three whole numbers of 21 bits each name a corner.
        static constexpr u64 kAxisBits{ 21 };
        static constexpr u64 kAxisMask{ ( u64{ 1 } << kAxisBits ) - 1 };
        const f32 cell{ glm::max( largest * kWeldShare, eastl::numeric_limits<f32>::min() ) };
        ankerl::unordered_dense::map<u64, u32> corners{};
        ankerl::unordered_dense::map<u64, Side> sides{};
        eastl::vector<float3> places{};

        for ( u32 piece{}; piece < fracture.mPieces.size(); ++piece ) {
            corners.clear();
            sides.clear();
            places.clear();

            const auto getCorner{ [&]( const float3 &position ) {
                const auto grid{ glm::i64vec3{ glm::round( position / cell ) } };
                const u64 key{ ( static_cast<u64>( grid.x ) & kAxisMask ) | ( ( static_cast<u64>( grid.y ) & kAxisMask ) << kAxisBits ) |
                               ( ( static_cast<u64>( grid.z ) & kAxisMask ) << ( 2 * kAxisBits ) ) };
                const auto [found, isNew]{ corners.try_emplace( key, static_cast<u32>( places.size() ) ) };

                if ( isNew ) {
                    places.push_back( position );
                }

                return found->second;
            } };

            const auto &shape{ fracture.mPieces[piece] };

            for ( u32 index{ shape.mFirstSection }; index < shape.mFirstSection + shape.mSectionCount; ++index ) {
                const auto &section{ fracture.mSections[index] };

                for ( u32 first{}; first + 2 < section.mIndexCount; first += 3 ) {
                    uint3 triangle{};

                    for ( i32 corner{}; corner < 3; ++corner ) {
                        const auto vertex{ fracture.mIndices[section.mFirstIndex + first + static_cast<u32>( corner )] };
                        triangle[corner] = getCorner( fracture.mVertices[section.mFirstVertex + vertex].mPosition );
                    }

                    const auto cross{ glm::cross( places[triangle.y] - places[triangle.x], places[triangle.z] - places[triangle.x] ) };
                    const f32 length{ glm::length( cross ) };

                    if ( length <= 0.0f ) {
                        continue;
                    }

                    for ( i32 corner{}; corner < 3; ++corner ) {
                        const u32 from{ triangle[corner] };
                        const u32 to{ triangle[( corner + 1 ) % 3] };
                        const uint2 pair{ glm::min( from, to ), glm::max( from, to ) };
                        auto &side{ sides[u64{ pair.x } << 32 | pair.y] };

                        if ( side.mCount++ == 0 ) {
                            side.mNormal = cross / length;
                            side.mCorners = pair;
                        }
                        else if ( glm::dot( side.mNormal, cross / length ) < kSameFace ) {
                            side.mIsSharp = true;
                        }
                    }
                }
            }

            for ( const auto &[key, side]: sides ) {
                if ( side.mIsSharp || side.mCount == 1 ) {
                    edges.push_back( {
                        .mFrom = places[side.mCorners.x],
                        .mTo = places[side.mCorners.y],
                        .mPiece = piece,
                    } );
                }
            }
        }

        return edges;
    }
}// namespace mikoto::editor
