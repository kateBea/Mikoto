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
#include <exception>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Animation/HeadBinding.hh>

#include <Application/FaceShadowModel.hh>

#include <Assets/AssetModel.hh>
#include <Assets/ImageProcessing.hh>

#include <Logging/Logger.hh>

#include <Material/SurfaceMaterial.hh>

#include <Graphics/Core/MeshRenderData.hh>

#include <Scene/Component.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    using material::MapType;
    using material::SurfaceMaterial;

    // Textures are shown small, so larger ones are halved until they are no wider than this.
    static constexpr u32 kWidestPicture{ 1024 };

    // Hair and lashes with soft borders are cut there.
    static constexpr f32 kBlendCutoff{ 0.4f };

    // Two spots of the head are the same if they are nearer than this, in half widths of the face.
    static constexpr f32 kSameSpot{ 0.02f };

    // Both halves of a face share the texture if this share of it shows a spot at the left and one at the right.
    static constexpr f32 kSharedPart{ 0.1f };
    static constexpr f32 kAwayFromMiddle{ 0.1f };

    // =================================================
    // The character

    MKT_NODISCARD static auto GetSurface( const scene::Actor &actor ) -> const SurfaceMaterial * {
        return actor.HasComponent<scene::MaterialComponent>()
            ? dynamic_cast<const SurfaceMaterial *>( actor.GetComponent<scene::MaterialComponent>().GetMaterial().GetPtr() )
            : nullptr;
    }

    MKT_NODISCARD static auto GetGuid( const scene::Actor &actor ) -> u64 {
        return actor.GetComponent<scene::TagComponent>().GetGuid();
    }

    // Copies of a character under one parent are told apart by who moves them.
    MKT_NODISCARD static auto GetAnimator( const scene::Actor &actor ) -> u64 {
        return actor.HasComponent<scene::SkinnedMeshRenderer>() ? actor.GetComponent<scene::SkinnedMeshRenderer>().GetAnimatorID() : 0;
    }

    MKT_NODISCARD static auto DescribeSurface( const SurfaceMaterial &material ) -> FaceShadowSurface {
        const auto mode{ material.GetAlphaMode() };

        return {
            .mSettings = material.GetAnime(),
            .mColor = material.GetOpenPbr().mBase.mColor,
            .mIsDoubleSided = material.IsDoubleSided(),
            .mAlphaCutoff = mode == material::AlphaMode::eOpaque ? 0.0f : mode == material::AlphaMode::eMask ? material.GetAlphaCutoff() : kBlendCutoff,
            .mPicture = material.IsTextureUsed( MapType::eBaseColor ) ? material.GetTexturePath( MapType::eBaseColor ) : filesystem::Path{},
        };
    }

    // One stream of a mesh, copied: its bytes may lie at any address.
    template<typename T>
    MKT_NODISCARD static auto ReadStream( const graphics::MeshRenderData &mesh, const graphics::MeshStream stream ) -> eastl::vector<T> {
        eastl::vector<T> values( mesh.GetVertexCount() );
        std::memcpy( values.data(), mesh.GetAttributes().data() + mesh.GetOffsets()[static_cast<usize>( stream )], values.size() * sizeof( T ) );
        return values;
    }

    // Texture coordinates as the shaders read a texture ( RasterMaterialTextures::GetUv ).
    MKT_NODISCARD static auto ReadUvs( const graphics::MeshRenderData &mesh, const SurfaceMaterial &material, const MapType type ) -> eastl::vector<float2> {
        auto uvs{ ReadStream<float2>( mesh, material.GetUvSet( type ) == 0 ? graphics::MeshStream::UV0 : graphics::MeshStream::UV1 ) };
        const auto &tiling{ material.GetUvTransform() };
        const auto rows{ material.GetTextureTransformRows( type ) };

        for ( auto &uv: uvs ) {
            const float3 place{ uv * float2{ tiling.x, tiling.y } + float2{ tiling.z, tiling.w }, 1.0f };
            uv = { glm::dot( float3{ rows[0] }, place ), glm::dot( float3{ rows[1] }, place ) };
        }

        return uvs;
    }

    // Where a mesh of the character lies before any joint moves it.
    MKT_NODISCARD static auto GetModeledPlace( const scene::Actor &actor, const asset::MeshNode &node ) -> float4x4 {
        return actor.GetComponent<scene::TransformComponent>().GetWorldTransform() * node.GetSkinBinding().mBindPoseTransform;
    }

    static auto AddPart( FaceShadowModel &model, const scene::Actor &actor, const float4x4 &toHead ) -> void {
        const auto *material{ GetSurface( actor ) };
        const auto *node{ actor.GetComponent<scene::MeshComponent>().GetMesh() };

        if ( !material || !node || !node->HasGeometry() || !node->GetRenderData() ) {
            return;
        }

        const auto &mesh{ *node->GetRenderData() };
        const auto place{ toHead * GetModeledPlace( actor, *node ) };
        const auto turn{ glm::transpose( glm::inverse( float3x3{ place } ) ) };
        const auto normals{ ReadStream<float3>( mesh, graphics::MeshStream::Normal ) };
        const auto positions{ mesh.GetPositions() };
        const auto indices{ mesh.GetIndices() };
        const auto firstVertex{ static_cast<u32>( model.mPlaces.size() ) };

        for ( usize vertex{}; vertex < normals.size(); ++vertex ) {
            model.mPlaces.push_back( float3{ place * float4{ positions[vertex], 1.0f } } );
            model.mNormals.push_back( glm::normalize( turn * normals[vertex] ) );
        }

        const auto colorUvs{ ReadUvs( mesh, *material, MapType::eBaseColor ) };
        model.mColorUvs.insert( model.mColorUvs.end(), colorUvs.begin(), colorUvs.end() );

        // The face is the first part.
        if ( model.mParts.empty() ) {
            model.mMapUvs = ReadUvs( mesh, *material, MapType::eFaceShadow );
        }

        model.mParts.push_back( {
            .mFirstIndex = static_cast<u32>( model.mIndices.size() ),
            .mIndexCount = static_cast<u32>( indices.size() ),
            .mSurface = static_cast<u32>( model.mSurfaces.size() ),
        } );
        model.mSurfaces.push_back( DescribeSurface( *material ) );

        // A mirrored mesh shows its triangles from behind.
        const bool isMirrored{ glm::determinant( float3x3{ place } ) < 0.0f };

        for ( usize corner{}; corner + 2 < indices.size(); corner += 3 ) {
            model.mIndices.push_back( firstVertex + indices[corner] );
            model.mIndices.push_back( firstVertex + indices[corner + ( isMirrored ? 2 : 1 )] );
            model.mIndices.push_back( firstVertex + indices[corner + ( isMirrored ? 1 : 2 )] );
        }
    }

    auto CollectFaceShadowModel( scene::World &world, scene::Actor &face ) -> eastl::optional<FaceShadowModel> {
        if ( !face.HasComponent<scene::MeshComponent>() || !GetSurface( face ) ) {
            return {};
        }

        const auto &component{ face.GetComponent<scene::MeshComponent>() };
        const auto *node{ component.GetMesh() };

        if ( !node || !node->HasGeometry() || !node->GetRenderData() ) {
            return {};
        }

        // The head as the renderer finds it ( LoadAnimeHead in base/Geometry_Helpers.slang ).
        const auto &skin{ node->GetSkinBinding() };
        const auto model{ component.GetModel() };
        const auto *skeleton{ model && !skin.mJoints.empty() ? model->GetSkeleton( skin.mRigIndex ) : nullptr };
        const auto head{ skeleton ? animation::FindHead( skin, *skeleton ) : animation::HeadBinding{} };

        const auto &mesh{ *node->GetRenderData() };
        const auto place{ GetModeledPlace( face, *node ) };
        const float3x3 turn{ place };
        const float3 up{ glm::normalize( turn * head.mUp ) };
        const float3 left{ glm::normalize( glm::cross( up, turn * head.mForward ) ) };
        const float3 forward{ glm::cross( left, up ) };
        const float3 center{ place * float4{ mesh.GetSortCenter(), 1.0f } };

        FaceShadowModel result{};
        result.mRadius = glm::max( glm::length( turn * float3{ mesh.GetBoundsExtent().x, 0.0f, 0.0f } ), 1.0e-4f );

        const float3x3 axes{ glm::transpose( float3x3{ left, up, forward } ) / result.mRadius };
        float4x4 toHead{ axes };
        toHead[3] = float4{ -( axes * center ), 1.0f };
        AddPart( result, face, toHead );

        // The rest of the character.
        auto *root{ &face };

        while ( const auto &parent{ root->GetComponent<scene::RelationComponent>().GetParent() } ) {
            auto *actor{ world.FindByID( *parent ) };

            if ( !actor ) {
                break;
            }

            root = actor;
        }

        world.ApplyToChildren( root, [&]( scene::Actor *part, scene::Actor * ) {
            if ( part->HasComponent<scene::MeshComponent>() && GetGuid( *part ) != GetGuid( face ) && GetAnimator( *part ) == GetAnimator( face ) &&
                 part->GetComponent<scene::MeshComponent>().GetModelPath() == component.GetModelPath() ) {
                AddPart( result, *part, toHead );
            }
        } );

        return result;
    }

    // =================================================
    // Textures

    static auto HalvePicture( FaceShadowSurface &surface ) -> void {
        const u32 width{ glm::max( surface.mWidth / 2, 1u ) };
        const u32 height{ glm::max( surface.mHeight / 2, 1u ) };
        eastl::vector<glm::u8vec4> pixels( static_cast<usize>( width ) * height );

        for ( u32 row{}; row < height; ++row ) {
            for ( u32 column{}; column < width; ++column ) {
                uint4 sum{ 2 };

                for ( u32 corner{}; corner < 4; ++corner ) {
                    const auto x{ glm::min( column * 2 + ( corner & 1u ), surface.mWidth - 1 ) };
                    const auto y{ glm::min( row * 2 + ( corner >> 1u ), surface.mHeight - 1 ) };
                    sum += uint4{ surface.mPixels[static_cast<usize>( y ) * surface.mWidth + x] };
                }

                pixels[static_cast<usize>( row ) * width + column] = glm::u8vec4{ sum / 4u };
            }
        }

        surface.mWidth = width;
        surface.mHeight = height;
        surface.mPixels = eastl::move( pixels );
    }

    auto LoadFaceShadowPictures( FaceShadowModel &model ) -> void {
        for ( auto &surface: model.mSurfaces ) {
            if ( surface.mPicture.IsEmpty() ) {
                continue;
            }

            try {
                const auto image{ asset::ProcessImage2D( surface.mPicture ) };

                if ( !image || image->mFormat != asset::ImageFormat::eRGBA8_UINT ) {
                    continue;
                }

                surface.mWidth = image->mWidth;
                surface.mHeight = image->mHeight;
                surface.mPixels.resize( static_cast<usize>( image->mWidth ) * image->mHeight );
                std::memcpy( surface.mPixels.data(), image->mBufferSpan->GetData(), surface.mPixels.size() * sizeof( glm::u8vec4 ) );

                while ( surface.mWidth > kWidestPicture ) {
                    HalvePicture( surface );
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "Face shadow painter can't show {}: {}", surface.mPicture.GetC_Str(), error.what() );
            }
        }
    }

    // =================================================
    // Texels

    // Finds the texel that shows the place nearest to another one.
    class PlaceGrid final {
    public:
        explicit PlaceGrid( const FaceTexels &texels ) : mTexels{ texels }, mStarts( static_cast<usize>( kCells ) * kCells * kCells + 1 ) {
            for ( usize texel{}; texel < texels.mPlaces.size(); ++texel ) {
                if ( texels.mIsCovered[texel] ) {
                    ++mStarts[GetIndex( GetCell( texels.mPlaces[texel] ) ) + 1];
                }
            }

            for ( usize cell{ 1 }; cell < mStarts.size(); ++cell ) {
                mStarts[cell] += mStarts[cell - 1];
            }

            mEntries.resize( mStarts.back() );
            auto next{ mStarts };

            for ( usize texel{}; texel < texels.mPlaces.size(); ++texel ) {
                if ( texels.mIsCovered[texel] ) {
                    mEntries[next[GetIndex( GetCell( texels.mPlaces[texel] ) )]++] = static_cast<u32>( texel );
                }
            }
        }

        MKT_NODISCARD auto Find( const float3 &place, const u32 fallback ) const -> u32 {
            const auto middle{ GetCell( place ) };
            u32 found{ fallback };
            f32 nearest{ kFarthest * kFarthest };

            for ( i32 z{ glm::max( middle.z - 1, 0 ) }; z <= glm::min( middle.z + 1, kCells - 1 ); ++z ) {
                for ( i32 y{ glm::max( middle.y - 1, 0 ) }; y <= glm::min( middle.y + 1, kCells - 1 ); ++y ) {
                    for ( i32 x{ glm::max( middle.x - 1, 0 ) }; x <= glm::min( middle.x + 1, kCells - 1 ); ++x ) {
                        const auto cell{ GetIndex( { x, y, z } ) };

                        for ( u32 entry{ mStarts[cell] }; entry < mStarts[cell + 1]; ++entry ) {
                            const auto offset{ mTexels.mPlaces[mEntries[entry]] - place };

                            if ( const f32 distance{ glm::dot( offset, offset ) }; distance < nearest ) {
                                nearest = distance;
                                found = mEntries[entry];
                            }
                        }
                    }
                }
            }

            return found;
        }

    private:
        // [Internal constants]
        static constexpr i32 kCells{ 128 };
        static constexpr f32 kReach{ 1.6f }; // half of the grid's width
        static constexpr f32 kFarthest{ 0.1f };

    private:
        // [Internal usage]
        MKT_NODISCARD static auto GetCell( const float3 &place ) -> glm::ivec3 {
            return glm::clamp( glm::ivec3{ glm::floor( ( place / kReach + 1.0f ) * 0.5f * static_cast<f32>( kCells ) ) }, glm::ivec3{ 0 }, glm::ivec3{ kCells - 1 } );
        }

        MKT_NODISCARD static auto GetIndex( const glm::ivec3 &cell ) -> usize {
            return static_cast<usize>( ( cell.z * kCells + cell.y ) * kCells + cell.x );
        }

    private:
        const FaceTexels &mTexels;
        eastl::vector<u32> mStarts{};
        eastl::vector<u32> mEntries{};
    };

    MKT_NODISCARD static auto Reflect( const float3 &place ) -> float3 {
        return { -place.x, place.y, place.z };
    }

    static auto FindMirroredTexels( FaceTexels &texels ) -> void {
        const PlaceGrid grid{ texels };
        texels.mMirrored.resize( texels.mPlaces.size() );

        RunRows( texels.mSize, [&]( const u32 begin, const u32 end ) {
            for ( u32 row{ begin }; row < end; ++row ) {
                for ( u32 column{}; column < texels.mSize; ++column ) {
                    const u32 texel{ row * texels.mSize + column };
                    const u32 across{ row * texels.mSize + texels.mSize - 1 - column };

                    if ( !texels.mIsCovered[texel] ) {
                        texels.mMirrored[texel] = texel;
                        continue;
                    }

                    // Most faces are symmetric in the texture too.
                    const auto place{ Reflect( texels.mPlaces[texel] ) };
                    const bool isAcross{ texels.mIsCovered[across] && glm::distance( texels.mPlaces[across], place ) < kSameSpot };
                    texels.mMirrored[texel] = isAcross ? across : grid.Find( place, texel );
                }
            }
        } );
    }

    auto BakeFaceTexels( const FaceShadowModel &model, const u32 size ) -> FaceTexels {
        FaceTexels texels{ .mSize = size };
        texels.mIsCovered.resize( static_cast<usize>( size ) * size );
        texels.mPlaces.resize( texels.mIsCovered.size() );

        const auto &face{ model.mParts.front() };
        usize covered{};
        usize shared{};

        for ( u32 corner{ face.mFirstIndex }; corner + 2 < face.mFirstIndex + face.mIndexCount; corner += 3 ) {
            const eastl::array<u32, 3> vertices{ model.mIndices[corner], model.mIndices[corner + 1], model.mIndices[corner + 2] };
            const float2 tile{ glm::floor( ( model.mMapUvs[vertices[0]] + model.mMapUvs[vertices[1]] + model.mMapUvs[vertices[2]] ) / 3.0f ) };
            const float2 a{ ( model.mMapUvs[vertices[0]] - tile ) * static_cast<f32>( size ) - 0.5f };
            const float2 b{ ( model.mMapUvs[vertices[1]] - tile ) * static_cast<f32>( size ) - 0.5f };
            const float2 c{ ( model.mMapUvs[vertices[2]] - tile ) * static_cast<f32>( size ) - 0.5f };
            const f32 area{ ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ) };

            if ( area == 0.0f ) {
                continue;
            }

            const f32 last{ static_cast<f32>( size - 1 ) };
            const glm::ivec2 low{ glm::ceil( glm::clamp( glm::min( a, glm::min( b, c ) ), 0.0f, last ) ) };
            const glm::ivec2 high{ glm::floor( glm::clamp( glm::max( a, glm::max( b, c ) ), 0.0f, last ) ) };

            for ( i32 row{ low.y }; row <= high.y; ++row ) {
                for ( i32 column{ low.x }; column <= high.x; ++column ) {
                    const float2 place{ column, row };
                    const f32 second{ ( ( place.x - a.x ) * ( c.y - a.y ) - ( place.y - a.y ) * ( c.x - a.x ) ) / area };
                    const f32 third{ ( ( b.x - a.x ) * ( place.y - a.y ) - ( b.y - a.y ) * ( place.x - a.x ) ) / area };

                    if ( second < 0.0f || third < 0.0f || second + third > 1.0f ) {
                        continue;
                    }

                    const auto texel{ static_cast<usize>( row ) * size + column };
                    const float3 spot{ model.mPlaces[vertices[0]] * ( 1.0f - second - third ) + model.mPlaces[vertices[1]] * second + model.mPlaces[vertices[2]] * third };

                    if ( texels.mIsCovered[texel] ) {
                        const bool isAway{ glm::abs( spot.x ) > kAwayFromMiddle && spot.x * texels.mPlaces[texel].x < 0.0f };
                        shared += isAway && glm::distance( Reflect( spot ), texels.mPlaces[texel] ) < kAwayFromMiddle ? 1 : 0;
                        continue;
                    }

                    texels.mIsCovered[texel] = 1;
                    texels.mPlaces[texel] = spot;
                    ++covered;
                }
            }
        }

        texels.mSharesHalves = static_cast<f32>( shared ) > static_cast<f32>( covered ) * kSharedPart;
        texels.mNearest = FindNearestTexels( texels.mIsCovered, size );
        FindMirroredTexels( texels );
        return texels;
    }
}// namespace mikoto::editor
