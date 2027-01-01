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


#include <atomic>
#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/numeric.h>
#include <EASTL/optional.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/utility.h>

#include <ankerl/unordered_dense.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Animation/Utility.hh>

#include <Assets/ImageProcessing.hh>
#include <Assets/MeshCook.hh>
#include <Assets/MeshOptimizer.hh>
#include <Assets/TextureCook.hh>
#include <Assets/TextureFile.hh>
#include <Assets/Utility.hh>

#include <Renderer/Core/MeshRenderData.hh>
#include <Renderer/VirtualGeometry/VirtualMeshBuilder.hh>

#include <Threading/MemoryBudget.hh>

namespace mikoto::asset {

    using filesystem::Path;

    // What a mesh takes while it is worked on. Clusters: measured with meshes of one to nine million triangles, which
    // took 175 to 255 bytes for each triangle, leaves the most.
    static constexpr core::u64 kClusterWorkBytes{ 256 };
    static constexpr core::u64 kVertexWorkBytes{ 3 * sizeof( VertexDescription_Std430Alignment ) };
    static constexpr core::u64 kTriangleWorkBytes{ 48 };

    // Measured as well, with every level: from 19 bytes for each triangle of a closed surface to 40 for blades of grass,
    // which hardly share a vertex.
    static constexpr core::u64 kTriangleDiskBytes{ 7 };
    static constexpr core::u64 kVertexDiskBytes{ 22 };
    static constexpr core::u64 kVertexUvDiskBytes{ 11 };

    // A mesh that is kept: its vertex streams, indices with levels and meshlets, once in memory and once on their way
    // into the cook and to the GPU Device.
    static constexpr core::u64 kKeptVertexBytes{ 2 * 56 };
    static constexpr core::u64 kKeptTriangleBytes{ 2 * 36 };

    // "Tree_LOD2_Bark": level 2 of "Tree_Bark".
    struct LevelName {
        eastl::string mBase{};
        core::i32 mLevel{ -1 };
    };

    static auto ParseLevelName( const eastl::string& name ) -> LevelName {
        static constexpr eastl::string_view kMark{ "_lod" };
        eastl::string lower{ name };
        lower.make_lower();
        const auto mark{ lower.rfind( kMark.data() ) };
        const auto digits{ mark == eastl::string::npos ? name.size() : mark + kMark.size() };
        auto end{ digits };
        core::i32 level{};

        while ( end < name.size() && name[end] >= '0' && name[end] <= '9' && end - digits < 2 ) {
            level = level * 10 + ( name[end] - '0' );
            ++end;
        }

        return end > digits ? LevelName{ name.substr( 0, mark ) + name.substr( end ), level } : LevelName{ name };
    }

    auto FindFileLevels( ModelDataDescription& data ) -> void {
        MKT_BEGIN_PROFILER();

        auto& nodes{ data.mMeshNodes };
        ankerl::unordered_dense::map<eastl::string, core::i32> finest{};
        eastl::vector<LevelName> names( nodes.size() );

        const auto getKey{ []( const eastl::string& base, core::u32 material ) {
            return string::Format( "{}|{}", base, material );
        } };

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( !nodes[index].mHasGeometry ) {
                continue;
            }

            names[index] = ParseLevelName( nodes[index].mName );

            if ( names[index].mLevel == 0 ) {
                finest.try_emplace( getKey( names[index].mBase, nodes[index].MaterialIndex ), static_cast<core::i32>( index ) );
                finest.try_emplace( names[index].mBase, static_cast<core::i32>( index ) );
            }
        }

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( names[index].mLevel <= 0 || !nodes[index].mSkinBinding.mJoints.empty() ) {
                continue;
            }

            // A level in a material its full mesh doesn't have ( an old crossed card ) hides behind the first part.
            auto found{ finest.find( getKey( names[index].mBase, nodes[index].MaterialIndex ) ) };
            found = found != finest.end() ? found : finest.find( names[index].mBase );

            if ( found != finest.end() ) {
                nodes[index].mLevelOf = found->second;
            }
        }
    }

    /** A mesh from the file, ready to be drawn. @param node The one that owns it. */
    static auto ReadMesh( const MeshNodeDescription& node, const IMeshGeometrySource& geometry, const core::usize index ) -> MeshNodeDescription {
        MKT_BEGIN_PROFILER();

        const auto& binding{ node.mSkinBinding };
        MeshNodeDescription mesh{ .mName = node.mName };

        {
            auto lists{ geometry.Read( index ) };
            mesh.mIndices = eastl::move( lists.mIndices );
            mesh.mMorphTargets = eastl::move( lists.mMorphTargets );
            mesh.mVertices = GetVertices( lists );
        }

        for ( auto& vertex: mesh.mVertices ) {
            if ( binding.mJoints.empty() || binding.mIsRigidAttachment ) {
                // Also without joints: another node may draw the same mesh and be moved by one.
                vertex.mJoints0 = vertex.mJoints1 = core::uint4{};
                vertex.mWeights0 = { 1.0f, 0.0f, 0.0f, 0.0f };
                vertex.mWeights1 = {};
            }
            else {
                animation::NormalizeSkinWeights( vertex.mJoints0, vertex.mWeights0, vertex.mJoints1, vertex.mWeights1, binding.mJoints.size() );
            }
        }

        OptimizeMesh( mesh );
        return mesh;
    }

    /** What the file's levels of one node are made of, in the node's own space. */
    struct FileLevels {
        eastl::vector<eastl::vector<VertexDescription_Std430Alignment>> mVertices{};
        eastl::vector<eastl::vector<core::u32>> mIndices{};
        eastl::vector<renderer::MeshLevelSource> mLevels{};
    };

    static auto GatherFileLevels( const ModelDataDescription& data, const IMeshGeometrySource* geometry, const core::usize node ) -> FileLevels {
        const auto& nodes{ data.mMeshNodes };
        eastl::vector<core::usize> found{};

        for ( core::usize index{}; index < nodes.size(); ++index ) {
            if ( nodes[index].mLevelOf == static_cast<core::i32>( node ) && nodes[index].MaterialIndex == nodes[node].MaterialIndex ) {
                found.push_back( index );
            }
        }

        eastl::sort( found.begin(), found.end(), [&]( const core::usize left, const core::usize right ) {
            return ParseLevelName( nodes[left].mName ).mLevel < ParseLevelName( nodes[right].mName ).mLevel;
        } );

        FileLevels levels{};
        levels.mVertices.reserve( found.size() );
        levels.mIndices.reserve( found.size() );

        for ( const auto index: found ) {
            const auto source{ GetGeometrySource( nodes[index], index ) };
            auto level{ geometry != nullptr ? ReadMesh( nodes[source], *geometry, source ) : nodes[source] };
            auto& vertices{ levels.mVertices.emplace_back( eastl::move( level.mVertices ) ) };
            const auto& indices{ levels.mIndices.emplace_back( eastl::move( level.mIndices ) ) };

            // Files lay their levels out side by side at times: only turn and size count.
            const auto turn{ glm::inverse( core::float3x3{ nodes[node].mTransform } ) * core::float3x3{ nodes[index].mTransform } };

            if ( turn != core::float3x3{ 1.0f } ) {
                const auto normalTurn{ glm::transpose( glm::inverse( turn ) ) };

                for ( auto& vertex: vertices ) {
                    vertex.mPosition = turn * vertex.mPosition;
                    const auto normal{ normalTurn * vertex.mNormals };
                    vertex.mNormals = glm::dot( normal, normal ) > 0.0f ? glm::normalize( normal ) : vertex.mNormals;
                }
            }

            levels.mLevels.push_back( renderer::MeshLevelSource{
                .mVertices = { vertices.data(), vertices.size() },
                .mIndices = { indices.data(), indices.size() },
            } );
        }

        return levels;
    }

    // What a material's base color cuts out, with a bit per texel.
    static auto ReadCutout( const material::SurfaceMaterialDescription& material, const Path& source ) -> renderer::VirtualMeshCutout {
        static constexpr core::usize kChannels{ 4 };
        static constexpr core::usize kAlpha{ 3 };
        static constexpr core::f32 kByteScale{ 1.0f / 255.0f };
        static constexpr core::u32 kMostCutoutTexels{ 2'048 };

        renderer::VirtualMeshCutout cutout{ .mIsCutout = material.mAlphaMode != material::AlphaMode::eOpaque };
        const auto binding{ eastl::find_if( material.mTextureBindings.begin(), material.mTextureBindings.end(), []( const auto& entry ) { return entry.second.mMapType == material::MapType::eBaseColor; } ) };

        if ( material.mAlphaMode != material::AlphaMode::eMask || binding == material.mTextureBindings.end() ) {
            return cutout;
        }

        const Path path{ ( source.GetDirectory().GetPathTyped<std::filesystem::path>() / binding->first.GetPathTyped<std::filesystem::path>() ).lexically_normal() };
        ImageHandle image{};

        try {
            // Compressed files have their smaller levels ready.
            if ( const auto file{ TextureFile::Open( path ) } ) {
                core::u32 level{};

                while ( level + 1 < file->GetLevelCount() && glm::max( file->GetWidth( level ), file->GetHeight( level ) ) > kMostCutoutTexels ) {
                    ++level;
                }

                image = file->Read( level );
            }
            else {
                image = ProcessImage2D( path );
            }

            if ( image && IsBlockCompressed( image->mFormat ) ) {
                image = DecompressImage( image );
            }
        }
        catch ( const std::exception& error ) {
            MKT_CORE_LOGGER_WARN( "Leaves count as whole, since {} can't be read: {}", path.GetC_Str(), error.what() );
        }

        const bool isBytes{ image && image->mFormat == ImageFormat::eRGBA8_UINT };

        if ( !image || !image->mBufferSpan || image->mWidth == 0 || image->mHeight == 0 || image->mChannels != kChannels || ( !isBytes && image->mFormat != ImageFormat::eRGBA32_FLOAT ) ) {
            return cutout;
        }

        auto kept{ eastl::make_shared<eastl::vector<bool>>( core::usize{ image->mWidth } * image->mHeight ) };
        const void* texels{ image->mBufferSpan->GetData() };

        for ( core::usize texel{}; texel < kept->size(); ++texel ) {
            const auto place{ texel * kChannels + kAlpha };
            const auto alpha{ isBytes ? static_cast<core::f32>( static_cast<const core::ubyte*>( texels )[place] ) * kByteScale : static_cast<const core::f32*>( texels )[place] };
            ( *kept )[texel] = alpha >= material.mAlphaCutoff;
        }

        cutout.mIsKept = [kept, size = core::uint2{ image->mWidth, image->mHeight }, rows = material::GetTextureTransformRows( binding->second.mTransform ),
                             isSecondSet = binding->second.mUvSet == 1]( const core::float2& uv0, const core::float2& uv1 ) {
            const core::float3 uv{ isSecondSet ? uv1 : uv0, 1.0f };
            const core::float2 place{ glm::fract( core::float2{ glm::dot( core::float3{ rows[0] }, uv ), glm::dot( core::float3{ rows[1] }, uv ) } ) };
            const auto texel{ glm::min( core::uint2{ place * core::float2{ size } }, size - 1u ) };
            return ( *kept )[core::usize{ texel.y } * size.x + texel.x];
        };
        return cutout;
    }

    static auto GetClusterSource( const MeshNodeDescription& mesh ) -> renderer::VirtualMeshGeometry {
        return renderer::GetVirtualGeometry( eastl::span<const VertexDescription_Std430Alignment>{ mesh.mVertices.data(), mesh.mVertices.size() }, { mesh.mIndices.data(), mesh.mIndices.size() } );
    }

    // Clusters from building blocks, and the node becomes the ordinary version of them. Where that isn't possible, the
    // blocks join the node like all others.
    static auto CookBlocks( MeshNodeDescription& node, eastl::vector<MeshBlock>& blocks, const renderer::VirtualMeshCutout& cutout, const core::usize ordinaryTriangles ) -> core::Ref<renderer::VirtualMesh> {
        MKT_BEGIN_PROFILER();

        eastl::vector<renderer::VirtualBlock> sources{};
        OptimizeMesh( node );

        for ( auto& block: blocks ) {
            OptimizeMesh( block.mMesh );
            sources.push_back( { .mGeometry = GetClusterSource( block.mMesh ), .mPlaces = block.mPlaces } );
        }

        if ( auto assembly{ renderer::BuildVirtualAssembly( GetClusterSource( node ), sources, cutout, ordinaryTriangles ) }; assembly.mMesh ) {
            node.mVertices = eastl::move( assembly.mVertices );
            node.mIndices = eastl::move( assembly.mIndices );
            return assembly.mMesh;
        }

        for ( const auto& block: blocks ) {
            for ( const auto& place: block.mPlaces ) {
                AppendMesh( block.mMesh, place, node );
            }
        }

        return {};
    }

    auto EstimateClusterBytes( const MeshGeometrySize &size ) -> core::u64 {
        if ( size.mTriangles < renderer::kVirtualFewestTriangles ) {
            return 0;
        }

        return size.mTriangles * kTriangleDiskBytes + size.mVertices * ( kVertexDiskBytes + ( size.mHasUv ? kVertexUvDiskBytes : 0 ) );
    }

    auto EstimateWholeBytes( const MeshGeometrySize &size ) -> core::u64 {
        return size.mVertices * kKeptVertexBytes + size.mTriangles * kKeptTriangleBytes;
    }

    auto ReadAllMeshes( ModelDataDescription& data, const IMeshGeometrySource& geometry ) -> void {
        MKT_BEGIN_PROFILER();

        auto& nodes{ data.mMeshNodes };
        RunImportJobs( nodes.size(), [&]( const core::usize index ) {
            if ( nodes[index].mHasGeometry && GetGeometrySource( nodes[index], index ) == index ) {
                auto mesh{ ReadMesh( nodes[index], geometry, index ) };
                nodes[index].mVertices = eastl::move( mesh.mVertices );
                nodes[index].mIndices = eastl::move( mesh.mIndices );
                nodes[index].mMorphTargets = eastl::move( mesh.mMorphTargets );
            }
        } );
    }

    /** Cooks the meshes of one model; made for a single run. */
    class MeshCooker {
    public:
        MeshCooker( CookedModel& model, MeshCookDescription description );

        auto Run() -> void;

    private:
        // [Internal usage]
        auto ReadCutouts() -> void;
        auto PrepareNodes() -> void;
        auto CookMesh( core::usize index ) -> void;
        auto Finish( core::usize index, const renderer::VirtualMeshGeometry& full, core::Ref<renderer::VirtualMesh> clusters ) -> void;

        MKT_NODISCARD auto IsStandIn( core::usize index ) const -> bool;
        MKT_NODISCARD auto GetCutout( core::usize index ) const -> renderer::VirtualMeshCutout;
        MKT_NODISCARD auto HasClusters( core::usize index ) const -> bool;
        MKT_NODISCARD auto GetSize( core::usize index ) const -> MeshGeometrySize;
        MKT_NODISCARD auto GetWorkBytes( core::usize index ) const -> core::u64;
        MKT_NODISCARD auto CreateRenderData( core::usize index, const MeshNodeDescription& mesh, const FileLevels& levels ) const -> core::Ref<renderer::MeshRenderData>;

    private:
        CookedModel& mModel;
        eastl::vector<MeshNodeDescription>& mNodes;
        MeshCookDescription mDescription{};

        eastl::vector<renderer::VirtualMeshCutout> mCutouts{};              /**< by material */
        eastl::vector<core::Ref<renderer::VirtualMesh>> mAssemblies{};      /**< by node, made of blocks */
        eastl::vector<core::ubyte> mIsUsed{};                               /**< by node: some node draws its mesh */
        eastl::vector<core::ubyte> mIsSkinned{};
        eastl::vector<core::ubyte> mIsPosed{}; /**< a skeleton places its vertices, so they are needed later */
    };

    MeshCooker::MeshCooker( CookedModel& model, MeshCookDescription description )
        : mModel{ model },
          mNodes{ model.mData.mMeshNodes },
          mDescription{ eastl::move( description ) } {
    }

    auto MeshCooker::GetCutout( const core::usize index ) const -> renderer::VirtualMeshCutout {
        const auto material{ mNodes[index].MaterialIndex };
        return material < mCutouts.size() ? mCutouts[material] : renderer::VirtualMeshCutout{};
    }

    auto MeshCooker::GetSize( const core::usize index ) const -> MeshGeometrySize {
        static constexpr core::usize kCorners{ 3 };
        const auto& node{ mNodes[index] };
        return mDescription.mGeometry != nullptr ? mDescription.mGeometry->GetSize( index )
                                                 : MeshGeometrySize{
                                                       .mVertices = node.mVertices.size(),
                                                       .mTriangles = node.mIndices.size() / kCorners,
                                                       .mHasMorphTargets = !node.mMorphTargets.empty(),
                                                   };
    }

    // Glass and other blended meshes are drawn without clusters, so they stay as they are. What moves its vertices does too.
    auto MeshCooker::HasClusters( const core::usize index ) const -> bool {
        const auto& materials{ mModel.mData.mMaterials };
        const auto material{ mNodes[index].MaterialIndex };
        const bool isBlended{ material < materials.size() && materials[material].mAlphaMode == material::AlphaMode::eBlend };
        return mDescription.mIsVirtual && mIsSkinned[index] == 0 && !isBlended && !GetSize( index ).mHasMorphTargets;
    }

    auto MeshCooker::IsStandIn( const core::usize index ) const -> bool {
        return HasClusters( index ) && mDescription.mStandIn.mIsUsed && GetSize( index ).mTriangles >= renderer::kVirtualFewestTriangles;
    }

    auto MeshCooker::GetWorkBytes( const core::usize index ) const -> core::u64 {
        const auto size{ GetSize( index ) };
        const auto clusters{ mDescription.mIsVirtual ? size.mTriangles * kClusterWorkBytes : 0 };
        return clusters + ( IsStandIn( index ) ? 0 : size.mVertices * kVertexWorkBytes + size.mTriangles * kTriangleWorkBytes );
    }

    auto MeshCooker::ReadCutouts() -> void {
        const auto& materials{ mModel.mData.mMaterials };
        mCutouts.resize( materials.size() );

        if ( mDescription.mIsVirtual ) {
            RunImportJobs( mCutouts.size(), [&]( const core::usize index ) { mCutouts[index] = ReadCutout( materials[index], mDescription.mSource ); } );
        }
    }

    // What the nodes have in memory is made ready, and who draws which mesh is found out.
    auto MeshCooker::PrepareNodes() -> void {
        MKT_BEGIN_PROFILER();

        mAssemblies.resize( mNodes.size() );
        mIsUsed.resize( mNodes.size() );
        mIsSkinned.resize( mNodes.size() );
        mIsPosed.resize( mNodes.size() );

        if ( mDescription.mGeometry == nullptr ) {
            const auto ordinaryTriangles{ mDescription.mStandIn.mIsUsed ? core::usize{ mDescription.mStandIn.mTriangles } : renderer::kOrdinaryTriangles };
            RunImportJobs( mNodes.size(), [&]( const core::usize index ) {
                auto& mesh{ mNodes[index] };

                if ( index < mDescription.mBlocks.size() && !mDescription.mBlocks[index].empty() ) {
                    mAssemblies[index] = CookBlocks( mesh, mDescription.mBlocks[index], GetCutout( index ), ordinaryTriangles );
                }

                if ( mesh.mHasGeometry && GetGeometrySource( mesh, index ) == index ) {
                    OptimizeMesh( mesh );
                }
            } );
        }

        // A mesh is skinned when a node drawing it has joints. The others draw it as it is.
        for ( core::usize index{}; index < mNodes.size(); ++index ) {
            const auto& node{ mNodes[index] };
            const auto source{ GetGeometrySource( node, index ) };

            if ( !node.mHasGeometry || node.mLevelOf >= 0 || source >= mNodes.size() ) {
                continue;
            }

            mIsSkinned[source] |= static_cast<core::ubyte>( !node.mSkinBinding.mJoints.empty() );
            mIsUsed[source] = 1;
            mIsPosed[source] |= static_cast<core::ubyte>( !node.mSkinBinding.mJoints.empty() || node.mSkinBinding.mBindPoseTransform != core::float4x4{ 1.0f } );
        }
    }

    auto MeshCooker::CreateRenderData( const core::usize index, const MeshNodeDescription& mesh, const FileLevels& levels ) const -> core::Ref<renderer::MeshRenderData> {
        const auto& materials{ mModel.mData.mMaterials };
        const auto material{ mNodes[index].MaterialIndex };
        const bool isCutout{ material < materials.size() && materials[material].mAlphaMode != material::AlphaMode::eOpaque };
        return core::Ref<renderer::MeshRenderData>::New(
            eastl::span<const VertexDescription_Std430Alignment>{ mesh.mVertices.data(), mesh.mVertices.size() },
            eastl::span<const core::u32>{ mesh.mIndices.data(), mesh.mIndices.size() }, mIsSkinned[index] != 0,
            isCutout ? renderer::MeshKind::eCards : renderer::MeshKind::eSolid,
            eastl::span<const renderer::MeshLevelSource>{ levels.mLevels.data(), levels.mLevels.size() },
            eastl::span<const renderer::MorphTarget>{ mesh.mMorphTargets.data(), mesh.mMorphTargets.size() } );
    }

    // Where the clusters go, and what the ordinary mesh has to know about the full one.
    auto MeshCooker::Finish( const core::usize index, const renderer::VirtualMeshGeometry& full, core::Ref<renderer::VirtualMesh> clusters ) -> void {
        core::float3 low{ full.mPositions.Get( 0 ) };
        core::float3 high{ low };

        for ( core::usize vertex{}; vertex < full.mVertexCount; ++vertex ) {
            low = glm::min( low, full.mPositions.Get( vertex ) );
            high = glm::max( high, full.mPositions.Get( vertex ) );
        }

        mModel.mRenderData[index]->EncloseBounds( low, high );

        if ( mDescription.mPages != nullptr ) {
            mDescription.mPages->Append( *clusters );
        }

        mModel.mRenderData[index]->SetVirtualMesh( eastl::move( clusters ) );
    }

    auto MeshCooker::CookMesh( const core::usize index ) -> void {
        MKT_BEGIN_PROFILER();

        auto& node{ mNodes[index] };
        const auto* geometry{ mDescription.mGeometry };

        // From lists straight to clusters: whole vertices would take five times as much.
        if ( geometry != nullptr && IsStandIn( index ) ) {
            auto lists{ geometry->Read( index ) };
            lists.mJoints0 = {};
            lists.mWeights0 = {};
            lists.mJoints1 = {};
            lists.mWeights1 = {};
            MergeVertices( lists );
            const auto full{ renderer::GetVirtualGeometry( lists ) };

            if ( auto built{ renderer::BuildVirtualMesh( full, GetCutout( index ), mDescription.mStandIn.mTriangles ) }; built.mMesh && !built.mIndices.empty() ) {
                MeshNodeDescription standIn{ .mName = node.mName, .mIndices = eastl::move( built.mIndices ), .mVertices = eastl::move( built.mVertices ) };
                OptimizeMesh( standIn );
                mModel.mRenderData[index] = CreateRenderData( index, standIn, {} );
                Finish( index, full, eastl::move( built.mMesh ) );

                if ( mIsPosed[index] != 0 ) {
                    node.mVertices = eastl::move( standIn.mVertices );
                    node.mIndices = eastl::move( standIn.mIndices );
                }

                return;
            }
        }

        if ( geometry != nullptr ) {
            auto mesh{ ReadMesh( node, *geometry, index ) };
            node.mVertices = eastl::move( mesh.mVertices );
            node.mIndices = eastl::move( mesh.mIndices );
            node.mMorphTargets = eastl::move( mesh.mMorphTargets );
        }

        // Empty primitives are reported by ConstructModel.
        if ( node.mVertices.empty() || node.mIndices.empty() ) {
            return;
        }

        const auto full{ GetClusterSource( node ) };
        renderer::BuiltVirtualMesh built{ .mMesh = mAssemblies[index] };

        if ( HasClusters( index ) && !built.mMesh ) {
            built = renderer::BuildVirtualMesh( full, GetCutout( index ), IsStandIn( index ) ? mDescription.mStandIn.mTriangles : 0 );
        }

        if ( built.mIndices.empty() ) {
            mModel.mRenderData[index] = CreateRenderData( index, node, GatherFileLevels( mModel.mData, geometry, index ) );
        }
        else {
            MeshNodeDescription standIn{ .mName = node.mName, .mIndices = eastl::move( built.mIndices ), .mVertices = eastl::move( built.mVertices ) };
            OptimizeMesh( standIn );
            mModel.mRenderData[index] = CreateRenderData( index, standIn, {} );
        }

        if ( built.mMesh ) {
            Finish( index, full, eastl::move( built.mMesh ) );
        }

        // Packed in the render data now.
        node.mMorphTargets = {};

        // Other meshes may still read what lies in the nodes: a level of theirs.
        if ( geometry != nullptr && mIsPosed[index] == 0 ) {
            node.mVertices = {};
            node.mIndices = {};
        }
    }

    auto MeshCooker::Run() -> void {
        MKT_BEGIN_PROFILER();

        ReadCutouts();
        PrepareNodes();
        mModel.mRenderData.clear();
        mModel.mRenderData.resize( mNodes.size() );

        // The largest first: they take longest, and what is left fits around them.
        eastl::vector<core::usize> order{};
        core::u64 triangles{};

        for ( core::usize index{}; index < mNodes.size(); ++index ) {
            if ( mIsUsed[index] != 0 ) {
                order.push_back( index );
                triangles += GetSize( index ).mTriangles;
            }
        }

        eastl::stable_sort( order.begin(), order.end(), [this]( const core::usize left, const core::usize right ) { return GetSize( left ).mTriangles > GetSize( right ).mTriangles; } );

        auto* progress{ mDescription.mProgress };
        threading::MemoryBudget budget{ mDescription.mMemory != 0 ? mDescription.mMemory : ~core::u64{} >> 1 };
        std::atomic<bool> hasFailed{};

        if ( progress != nullptr ) {
            progress->SetTriangles( triangles );
        }

        // Meshes wait for memory and take minutes: the shared workers stay free for textures and icons meanwhile.
        RunLongImportJobs( order.size(), [&]( const core::usize place ) {
            const auto index{ order[place] };
            const threading::MemoryBudget::Share share{ budget, GetWorkBytes( index ) };

            if ( hasFailed || ( progress != nullptr && progress->IsCancelled() ) ) {
                return;
            }

            const auto size{ GetSize( index ).mTriangles };

            if ( progress != nullptr ) {
                progress->SetMemory( budget.GetUsedBytes() );
            }

            try {
                CookMesh( index );
            }
            catch ( ... ) {
                hasFailed = true;
                throw;
            }

            if ( progress != nullptr ) {
                const auto& data{ mModel.mRenderData[index] };
                progress->Advance( size, data && data->GetVirtualMesh() ? data->GetVirtualMesh()->GetSource().mBytes : 0 );
            }
        } );

        if ( progress != nullptr && progress->IsCancelled() ) {
            MKT_THROW_RUNTIME_ERROR( "The import was cancelled." );
        }

        // The render data has what is drawn. Only a skeleton needs the vertices themselves.
        for ( core::usize index{}; index < mNodes.size(); ++index ) {
            if ( mIsPosed[index] == 0 ) {
                mNodes[index].mVertices = {};
                mNodes[index].mIndices = {};
            }
        }
    }

    auto CookMeshes( CookedModel& model, MeshCookDescription description ) -> void {
        MeshCooker{ model, eastl::move( description ) }.Run();
    }
}// namespace mikoto::asset
