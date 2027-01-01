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
#include <EASTL/array.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>

#include <glm/common.hpp>
#include <glm/matrix.hpp>

#include <Core/Profiler.hh>

#include <Animation/AnimationWorld.hh>
#include <Animation/Utility.hh>
#include <Assets/AssetModel.hh>
#include <Renderer/Core/MeshRenderData.hh>

#include <Material/SurfaceMaterial.hh>

#include <Assets/Importer.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Hair/HairWorld.hh>

#include <Scene/Components/GroomComponent.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/OutlineSet.hh>
#include <Renderer/Rhi/Utility.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityEnvironmentModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityFrameModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityGeometryModule.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityMeshArena.hh>

namespace mikoto::renderer {
    // Match CompatibilitySurface.slang and CompatibilityPBR_Frag.slang.
    static constexpr core::u32 kDrawSlot{ 1 };
    static constexpr core::u32 kMaterialSamplerSlot{ 2 };
    static constexpr core::u32 kJointSlot{ 4 };// CompatibilityPBR_Vert.slang
    static constexpr core::u32 kShadowMapSlot{ 16 };
    static constexpr core::u32 kFirstMaterialTextureSlot{ 19 };

    static constexpr core::u32 kDoubleSided{ 1u };
    static constexpr core::u32 kMirrored{ 2u };
    static constexpr core::u32 kBaseColorSRGB{ 1u };
    static constexpr core::u32 kEmissiveSRGB{ 2u };
    static constexpr core::u32 kRoughnessInRed{ 4u };
    static constexpr core::u32 kHardPixels{ 8u };

    // Normal-incidence reflectance of a dielectric of index n: F0 = ( ( n - 1 ) / ( n + 1 ) )^2; OpenPBR's
    // default specular_ior 1.5 gives 0.04, for draws without a material.
    static constexpr core::f32 kDefaultDielectricF0{ 0.04f };

    MKT_NODISCARD static auto GetDielectricF0( const core::f32 ior ) -> core::f32 {
        const auto ratio{ ( ior - 1.0f ) / ( ior + 1.0f ) };
        return ratio * ratio;
    }

    static constexpr eastl::array kMaterialMaps{
        material::MapType::eBaseColor, material::MapType::eMetalnessRoughness, material::MapType::eNormal,
        material::MapType::eOcclusion, material::MapType::eEmission,
    };

    struct VertexAttribute {
        const char *mSemantic{};
        core::u32 mLocation{};
        rhi::Format mFormat{};
    };

    // Hair as cards.
    static constexpr core::f32 kHairCutoff{ 0.35f };
    static constexpr core::f32 kHairRoughness{ 0.5f };

    // Selects the skinned variant of CompatibilityPBR_Vert.slang.
    static constexpr eastl::string_view kSkinnedMacro{ "MKT_COMPATIBILITY_SKINNED" };

    static constexpr core::cstr kVertexShader{ "../compatibility/slang/CompatibilityPBR_Vert.slang" };
    static constexpr core::cstr kSurfaceShader{ "../compatibility/slang/CompatibilityPBR_Frag.slang" };
    static constexpr core::cstr kSelectionShader{ "../compatibility/slang/CompatibilitySelection_Frag.slang" };
    static constexpr core::cstr kShadowShader{ "../compatibility/slang/CompatibilityShadow_Frag.slang" };

    // CompatibilityPBR_Vert.slang inputs, fed from the MeshRenderData streams; the skinned variant reads
    // those from Joints0 on.
    static constexpr eastl::array<eastl::pair<MeshStream, VertexAttribute>, CompatibilityMeshArena::kSkinnedStreamCount> kVertexAttributes{ {
        { MeshStream::Position, { "POSITION", 0, rhi::Format::eRGB32_FLOAT } },
        { MeshStream::Normal, { "NORMAL", 1, rhi::Format::eRGB32_FLOAT } },
        { MeshStream::Color, { "COLOR", 3, rhi::Format::eRGBA32_FLOAT } },
        { MeshStream::UV0, { "TEXCOORD", 2, rhi::Format::eRG32_FLOAT } },
        { MeshStream::UV1, { "TEXCOORD", 4, rhi::Format::eRG32_FLOAT } },
        { MeshStream::Joints0, { "JOINTS", 5, rhi::Format::eRGBA32_UINT } },
        { MeshStream::Weights0, { "WEIGHTS", 6, rhi::Format::eRGBA32_FLOAT } },
        { MeshStream::Joints1, { "JOINTS", 7, rhi::Format::eRGBA32_UINT } },
        { MeshStream::Weights1, { "WEIGHTS", 8, rhi::Format::eRGBA32_FLOAT } },
    } };

    /** The draw constant buffer ( CompatibilitySurface.slang, slot kDrawSlot ). */
    struct alignas( 16 ) CompatibilityDrawConstants {
        core::float4x4 mWorld{ 1.0f };
        core::float4x4 mNormalMatrix{ 1.0f };
        core::float4 mBaseColor{ 1.0f };
        core::float4 mEmission{};// Emissive radiance, occlusion strength in W.
        core::float4 mSurface{ 0.0f, 1.0f, 0.0f, 0.0f };// base_metalness, specular_roughness, normal scale, mask cut-off.
        core::uint4 mObject{};// ID, highlighted, alpha mode, blend pass.
        core::float4 mUVTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
        core::uint4 mUVSets{};// Base colour, metalness-roughness, normal and occlusion maps.
        core::uint4 mMaterial{};// Emission UV set, side flags, material::SurfaceModel, how the textures are read.
        core::float4 mCheckerboardColorA{};// RGB tint, CheckerboardSettings::GetKind in W.
        core::float4 mCheckerboardColorB{};// RGB tint, world-space cell size in W.
        core::float4 mCheckerboardOffset{};// line width in W
        core::float4 mLayers{ kDefaultDielectricF0, kDefaultDielectricF0, 0.0f, 0.0f };// dielectric F0, coat F0, coat_weight, coat_roughness.
        core::float4 mAnimeTint{ 1.0f };// of the shade, the edge in W
        core::float4 mAnime{};// softness, own light, brightness, material::AnimePart
    };

    MKT_NODISCARD static auto IsSRGB( const rhi::TextureHandle &texture ) -> bool {
        return texture && rhi::GetFormatInfo( texture->GetFormat() ).mIsSRGB;
    }

    // What the ID pass writes beside the actor: bit 0 selected, bits 1 to 15 the outline group and
    // bits 16 to 31 its style. Matches CompatibilityOutline_Frag.slang.
    MKT_NODISCARD static auto PackCompatibilityOutline( bool selected, const OutlineSet::Item *item ) -> core::u32 {
        constexpr core::u32 kGroupShift{ 1 };
        constexpr core::u32 kStyleShift{ 16 };
        const auto style{ item ? glm::min( item->mStyle, kMaxCompatibilityOutlineStyles - 1 ) : 0u };
        return ( selected ? 1u : 0u ) | ( item ? item->mGroup << kGroupShift | style << kStyleShift : 0u );
    }

    MKT_NODISCARD static auto MakeDrawConstants( const material::SurfaceMaterial *surface, const core::float4x4 &world,
        const core::float4x4 &normalMatrix, core::u32 id, core::u32 outline, bool blendPass ) -> CompatibilityDrawConstants {
        CompatibilityDrawConstants constants{
            .mWorld = world,
            .mNormalMatrix = normalMatrix,
            .mObject = { id, outline, 0u, blendPass ? 1u : 0u },
            .mMaterial = { 0u, glm::determinant( core::float3x3{ world } ) < 0.0f ? kMirrored : 0u, 0u, 0u },
        };

        if ( !surface ) {
            return constants;
        }

        const auto &checker{ surface->GetCheckerboard() };
        const auto &parameters{ surface->GetOpenPbr() };
        const auto uvSet{ [&]( material::MapType type ) { return core::as<core::u32>( surface->GetUvSet( type ) ); } };
        constants.mBaseColor = { parameters.mBase.mColor * parameters.mBase.mWeight, parameters.mGeometry.mOpacity };
        constants.mObject.z = core::as<core::u32>( surface->GetAlphaMode() );
        constants.mEmission = core::float4{ material::GetOpenPbrEmissionRadiance( parameters ), surface->GetOcclusionStrength() };
        constants.mUVTransform = surface->GetUvTransform();
        constants.mCheckerboardColorA = { checker.mColorA, checker.GetKind() };
        constants.mCheckerboardColorB = { checker.mColorB, checker.mCellSize };
        constants.mCheckerboardOffset = { checker.mOffset, checker.mLineWidth };
        constants.mUVSets = {
            uvSet( material::MapType::eBaseColor ),
            uvSet( material::MapType::eMetalnessRoughness ),
            uvSet( material::MapType::eNormal ),
            uvSet( material::MapType::eOcclusion ),
        };
        constants.mMaterial.x = uvSet( material::MapType::eEmission );
        constants.mMaterial.y |= surface->IsDoubleSided() ? kDoubleSided : 0u;
        constants.mMaterial.z = core::as<core::u32>( surface->GetModel() );
        constants.mMaterial.w |= IsSRGB( surface->GetTexture( material::MapType::eBaseColor ) ) ? kBaseColorSRGB : 0u;
        constants.mMaterial.w |= IsSRGB( surface->GetTexture( material::MapType::eEmission ) ) ? kEmissiveSRGB : 0u;
        constants.mMaterial.w |= ( GetTextureChannelBits( *surface ) & kMaterialRoughnessInRedBit ) != 0 ? kRoughnessInRed : 0u;
        constants.mMaterial.w |= surface->HasHardPixels() ? kHardPixels : 0u;
        // specular_weight scales the dielectric's F0 ( OpenPBR's modulated reflectance ).
        constants.mLayers = { GetDielectricF0( parameters.mSpecular.mIor ) * parameters.mSpecular.mWeight, GetDielectricF0( parameters.mCoat.mIor ),
            parameters.mCoat.mWeight, parameters.mCoat.mRoughness };
        const auto &anime{ surface->GetAnime() };
        constants.mAnimeTint = { anime.mShadowTints.front(), anime.mEdge };
        constants.mAnime = { anime.mSoftness, anime.mOwnLight, anime.mBrightness, core::as<core::f32>( anime.mPart ) };
        constants.mSurface = {
            parameters.mBase.mMetalness,
            parameters.mSpecular.mRoughness,
            surface->GetTexture( material::MapType::eNormal ) ? surface->GetNormalScale() : 0.0f,
            surface->GetAlphaMode() == material::AlphaMode::eMask ? surface->GetAlphaCutoff() : 0.0f,
        };

        return constants;
    }

    // Whether a view sees the mesh's bounds. A light's maps also need what stands before their near plane, so there
    // depth is left to the pass.
    MKT_NODISCARD static auto IsInView( const MeshRenderData &mesh, const core::float4x4 &world, const core::float4x4 &viewProjection, const bool testsDepth ) -> bool {
        // Inward planes in the mesh's own space: left, right, bottom, top, near, far.
        const auto rows{ glm::transpose( viewProjection * world ) };
        const eastl::array planes{ rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[2], rows[3] - rows[2] };

        return eastl::all_of( planes.begin(), testsDepth ? planes.end() : planes.begin() + 4, [&mesh]( const core::float4 &plane ) {
            const auto distance{ glm::dot( core::float3{ plane }, mesh.GetSortCenter() ) + plane.w };
            const auto reach{ glm::dot( glm::abs( core::float3{ plane } ), mesh.GetBoundsExtent() ) };
            return distance + reach >= 0.0f;
        } );
    }

    // The coarsest level whose error stays under the limit, or whose height on the screen, where one was set by hand.
    MKT_NODISCARD static auto SelectLevel( const MeshRenderData &mesh, const core::float4x4 &world, const scene::Camera &camera,
        const core::f32 maximumError, const core::uint2 size ) -> core::u32 {
        const auto lods{ mesh.GetLods() };

        if ( maximumError <= 0.0f || lods.size() < 2 ) {
            return 0;
        }

        const auto scale{ glm::max( glm::length( core::float3{ world[0] } ), glm::max( glm::length( core::float3{ world[1] } ), glm::length( core::float3{ world[2] } ) ) ) };
        const auto radius{ glm::length( mesh.GetBoundsExtent() ) * scale };
        const auto &projection{ camera.GetProjection() };
        const bool hasPerspective{ projection[3][3] == 0.0f };
        const auto center{ camera.GetViewMatrix() * world * core::float4{ mesh.GetSortCenter(), 1.0f } };
        const auto distance{ hasPerspective ? glm::length( core::float3{ center } ) - radius : 1.0f };

        if ( distance <= 0.0f ) {
            return 0;
        }

        const auto pixels{ glm::abs( projection[1][1] ) * 0.5f * static_cast<core::f32>( size.y ) / distance };
        const auto height{ radius * glm::abs( projection[1][1] ) / distance };
        core::u32 level{};

        while ( level + 1 < lods.size() ) {
            const auto &next{ lods[level + 1] };

            if ( next.mScreenHeight > 0.0f ? height > next.mScreenHeight : next.mError * scale * pixels > maximumError ) {
                break;
            }

            ++level;
        }

        return level;
    }

    MKT_NODISCARD static auto MakeVertexStream( core::u32 slot ) -> rhi::VertexBindingDescription {
        return rhi::VertexBindingDescription{}
            .SetBinding( slot )
            .SetStride( CompatibilityMeshArena::kStreamStrides[slot] )
            .SetInputRate( rhi::InputRate::ePerVertex );
    }

    // One vertex stream per MeshRenderData stream, in the arena ( see CompatibilityMeshArena ).
    static auto AddVertexStreams( FGPipelineDescription &description, core::u32 first, core::u32 last ) -> void {
        for ( auto i{ first }; i < last; ++i ) {
            const auto &[stream, attribute]{ kVertexAttributes[i] };
            const auto slot{ static_cast<core::u32>( stream ) };

            description.AddVertexStream( MakeVertexStream( slot ) )
                .AddVertexAttribute( rhi::VertexAttributeDescription{}
                    .SetName( attribute.mSemantic )
                    .SetLocation( attribute.mLocation )
                    .SetBinding( slot )
                    .SetFormat( attribute.mFormat ) );
        }
    }

    auto CompatibilityGeometryModule::CreatePipelines( FrameGraph &graph, const FGPipelineDescription &description ) -> Pipelines {
        auto skinned{ description };
        AddVertexStreams( skinned, CompatibilityMeshArena::kStreamCount, CompatibilityMeshArena::kSkinnedStreamCount );
        skinned.SetName( description.mName + "Skinned" )
            .AddMacro( kSkinnedMacro )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kJointSlot ) );

        return Pipelines{
            .mRigid = graph.Create( description ),
            .mSkinned = graph.Create( skinned ),
        };
    }

    auto CompatibilityGeometryModule::GetSkinnedStages() -> eastl::vector<ShaderStageRequest> {
        eastl::vector<ShaderStageRequest> stages{};

        for ( const auto *shader: { kVertexShader, kSurfaceShader, kSelectionShader, kShadowShader } ) {
            stages.push_back( {
                .mUri = shader,
                .mStage = shader == kVertexShader ? rhi::ShaderType::eVertex : rhi::ShaderType::ePixel,
                .mMacros = { { .mName = eastl::string{ kSkinnedMacro } } },
            } );
        }

        return stages;
    }

    auto CompatibilityGeometryModule::Register( FrameGraph &graph, const CompatibilityMeshArena &meshes ) -> void {
        MKT_BEGIN_PROFILER();

        mMeshes = &meshes;

        auto description{ FGPipelineDescription{}
            .SetName( "Compatibility.OpaquePipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetBlendEnable( false )
            .AddColorFormat( kCompatibilitySceneFormat )
            .SetDepthFormat( kCompatibilityDepthFormat )
            .PushShader( kVertexShader, FGStageType::eVertex )
            .PushShader( kSurfaceShader, FGStageType::ePixel )
            .SetBindingVisibility( rhi::ShaderFlagsBits::Vertex | rhi::ShaderFlagsBits::Pixel )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kCompatibilityFrameSlot ) )
            .AddBinding( rhi::BindingLayoutItem::ConstantBuffer( kDrawSlot ) )
            .AddBinding( rhi::BindingLayoutItem::Sampler( kMaterialSamplerSlot ) )
            .AddBinding( rhi::BindingLayoutItem::TextureSRV( kShadowMapSlot ) ) };

        AddVertexStreams( description, 0, CompatibilityMeshArena::kStreamCount );

        for ( core::u32 i{}; i < kMaterialMaps.size(); ++i ) {
            description.AddBinding( rhi::BindingLayoutItem::TextureSRV( kFirstMaterialTextureSlot + i ) );
        }

        CompatibilityEnvironmentModule::AddSourceBindings( description );
        CompatibilityEnvironmentModule::AddLightingBindings( description );
        mOpaquePipelines = CreatePipelines( graph, description );

        // glTF BLEND: source-over composition with opaque depth still tested.
        // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#alpha-coverage
        auto blend{ description };
        mBlendPipelines = CreatePipelines( graph, blend
            .SetName( "Compatibility.BlendPipeline" )
            .SetBlendEnable( true )
            .SetDepthWrite( false ) );

        auto selection{ description };
        selection.mColorFormats.clear();
        selection.mShaders.erase( FGStageType::ePixel );
        mSelectionPipelines = CreatePipelines( graph, selection
            .SetName( "Compatibility.SelectionPipeline" )
            .AddColorFormat( kCompatibilitySelectionFormat )
            .PushShader( kSelectionShader, FGStageType::ePixel ) );

        auto shadow{ description };
        shadow.mColorFormats.clear();
        shadow.mShaders.erase( FGStageType::ePixel );
        mShadowPipelines = CreatePipelines( graph, shadow
            .SetName( "Compatibility.ShadowPipeline" )
            .AddColorFormat( kCompatibilityShadowFormat )
            .PushShader( kShadowShader, FGStageType::ePixel ) );
    }

    auto CompatibilityGeometryModule::DeclareMeshReads( FGTask &task ) const -> void {
        task.VertexBuffer( mMeshes->GetAttributes() ).IndexBuffer( mMeshes->GetIndices() );
    }

    auto CompatibilityGeometryModule::AddPalette( const animation::AnimationWorld &animations, core::u64 animator, const asset::MeshNode &node ) -> core::u32 {
        const auto *source{ animations.Find( animator ) };
        const auto &binding{ node.GetSkinBinding() };

        if ( !source || binding.mJoints.empty() || binding.mJoints.size() > kCompatibilityMaxJoints ) {
            return kNoPalette;
        }

        const auto &pose{ source->GetJointModelMatrices( binding.mRigIndex ) };
        eastl::vector<core::float4x4> joints( binding.mJoints.size() );

        if ( pose.empty() || !animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { joints.data(), joints.size() } ) ) {
            return kNoPalette;
        }

        auto &palette{ mPalettes.emplace_back() };

        for ( core::usize joint{}; joint < binding.mJoints.size(); ++joint ) {
            const auto rows{ glm::transpose( joints[joint] ) };

            for ( core::usize row{}; row < CompatibilityJointPalette::kRows; ++row ) {
                palette.mRows[joint * CompatibilityJointPalette::kRows + row] = rows[core::as<glm::length_t>( row )];
            }
        }

        return core::as<core::u32>( mPalettes.size() - 1 );
    }

    auto CompatibilityGeometryModule::GetMorphedMesh( const entt::registry &registry, const entt::entity entity, const MeshRenderDataHandle &mesh ) -> MeshRenderDataHandle {
        const auto *morph{ mesh->GetMorphTargets() ? registry.try_get<scene::MorphedMeshComponent>( entity ) : nullptr };
        const bool isMorphed{ morph && morph->mWeights.size() == mesh->GetMorphTargets()->GetCount() &&
                              eastl::any_of( morph->mWeights.begin(), morph->mWeights.end(), []( const core::f32 weight ) { return weight != 0.0f; } ) };

        if ( !isMorphed ) {
            return mesh;
        }

        auto &copy{ mMorphed[entity] };
        copy.mLastFrame = mFrame;

        if ( copy.mSource != mesh ) {
            copy = MorphedMesh{ .mSource = mesh, .mMesh = core::Ref<MeshRenderData>::New( *mesh ), .mLastFrame = mFrame };
        }

        if ( copy.mRevision != morph->mRevision ) {
            copy.mMesh->ShowMorphTargets( *mesh, { morph->mWeights.data(), morph->mWeights.size() } );
            copy.mRevision = morph->mRevision;
        }

        return copy.mMesh;
    }

    auto CompatibilityGeometryModule::SetLevelsOfDetail( const core::f32 maximumError, const core::uint2 size, const eastl::optional<core::u32> forced ) -> void {
        mLodError = maximumError;
        mLodSize = size;
        mForcedLevel = forced;
    }

    auto CompatibilityGeometryModule::Prepare( const scene::World &scene, const scene::Camera &camera, core::u32 hoverID,
        const OutlineSet &selection, const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void {
        MKT_BEGIN_PROFILER();

        Clear();

        const auto &view{ camera.GetViewMatrix() };
        const auto &registry{ scene.GetRegistry() };
        ++mFrame;

        for ( const auto &[entity, tag, transform, mesh]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent>().each() ) {
            const auto *node{ tag.IsActive() && !mesh.IsShadowOnly() && !mesh.IsReplaced() ? mesh.GetMesh() : nullptr };

            if ( !node ) {
                continue;
            }

            if ( !node->GetRenderData() ) {
                continue;
            }

            const auto renderData{ GetMorphedMesh( registry, entity, node->GetRenderData() ) };

            meshes.Acquire( renderData );

            const auto *component{ registry.try_get<scene::MaterialComponent>( entity ) };
            const auto *surface{ component ? dynamic_cast<const material::SurfaceMaterial *>( component->GetMaterialReference().GetPtr() ) : nullptr };
            // A posed skin's joints already hold its bind pose.
            const auto *skin{ renderData->IsSkinned() ? registry.try_get<scene::SkinnedMeshRenderer>( entity ) : nullptr };
            const auto palette{ skin ? AddPalette( scene.GetAnimation(), skin->GetAnimatorID(), *node ) : kNoPalette };
            const auto world{ palette == kNoPalette ? transform.GetWorldTransform() * node->GetSkinBinding().mBindPoseTransform
                                                    : transform.GetWorldTransform() };
            const auto id{ core::as<core::u32>( tag.GetGuid() ) };
            const auto outline{ PackCompatibilityOutline( selection.Find( entity ) || ( hoverID && id == hoverID ), outlines.Find( entity ) ) };

            const auto *faded{ registry.try_get<scene::FadedComponent>( entity ) };

            mHasOutlines |= outline != 0;

            Draw draw{
                .mMesh = renderData,
                .mSurface = surface,
                .mWorld = world,
                .mNormalMatrix = glm::transpose( glm::inverse( world ) ),
                .mID = tag.IsPickable() ? id : 0u,
                .mOutline = outline,
                .mPalette = palette,
                .mLevel = mForcedLevel ? eastl::min( *mForcedLevel, static_cast<core::u32>( eastl::max<core::usize>( renderData->GetLods().size(), 1 ) ) - 1 )
                                       : SelectLevel( *renderData, world, camera, mLodError, mLodSize ),
                .mFadeBits = faded ? GetGeometryFadeBits( faded->mAmount ) : 0u,
            };

            if ( surface && surface->GetAlphaMode() == material::AlphaMode::eBlend ) {
                const auto center{ renderData->GetSortCenter() };
                draw.mDepth = ( view * world * core::float4{ center, 1.0f } ).z;
                mTransparent.push_back( eastl::move( draw ) );
            }
            else {
                mOpaque.push_back( eastl::move( draw ) );
            }
        }

        PrepareHair( scene, hoverID, selection, outlines, meshes );
        std::erase_if( mMorphed, [this]( const auto &mesh ) { return mesh.second.mLastFrame != mFrame; } );

        eastl::sort( mTransparent.begin(), mTransparent.end(), []( const Draw &first, const Draw &second ) {
            return first.mDepth == second.mDepth ? first.mID < second.mID : first.mDepth < second.mDepth;
        } );
    }

    static auto MakeHairMesh( const asset::GroomCards &cards ) -> MeshRenderDataHandle {
        core::float3 middle{ 0.0f };

        for ( const auto &point: cards.mPoints ) {
            middle += core::float3{ point } / static_cast<core::f32>( cards.mPoints.size() );
        }

        eastl::vector<asset::VertexDescription_Std430Alignment> vertices{};
        vertices.reserve( cards.mPoints.size() * 2 );

        for ( core::usize index{}; index < cards.mPoints.size(); ++index ) {
            const auto &card{ cards.mCards[index / cards.mPointsPerCard] };
            const auto &point{ cards.mPoints[index] };
            const auto along{ static_cast<core::f32>( index % cards.mPointsPerCard ) / static_cast<core::f32>( cards.mPointsPerCard - 1 ) };
            const auto outward{ core::float3{ point } - middle };

            for ( const auto side: { -1.0f, 1.0f } ) {
                vertices.push_back( {
                    .mPosition = core::float3{ point } + core::float3{ cards.mSides[index] } * ( side * point.w ),
                    .mNormals = glm::dot( outward, outward ) > 0.0f ? glm::normalize( outward ) : core::float3{ 0.0f, 1.0f, 0.0f },
                    .mUv0 = core::float2{ card.mPicture.x, card.mPicture.y } + core::float2{ card.mPicture.z, card.mPicture.w } * core::float2{ 0.5f + 0.5f * side, along },
                } );
            }
        }

        const auto indices{ cards.GetIndices() };
        return MeshRenderDataHandle::New( eastl::span<const asset::VertexDescription_Std430Alignment>{ vertices.data(), vertices.size() },
            eastl::span<const core::u32>{ indices.data(), indices.size() }, false, MeshKind::eCards );
    }

    static auto MakeHairSurface( const scene::GroomComponent &groom, const rhi::TextureHandle &picture ) -> material::SurfaceMaterialHandle {
        auto surface{ material::SurfaceMaterialHandle::New( "Hair cards" ) };
        surface->SetDoubleSided( true );
        surface->SetAlphaMode( material::AlphaMode::eMask );
        surface->SetAlphaCutoff( kHairCutoff );
        surface->SetTexture( material::MapType::eBaseColor, picture );

        // The square root of one pass through a fibre stands for the light that goes back and forth.
        auto parameters{ surface->GetOpenPbr() };
        parameters.mBase.mColor = glm::sqrt( ComputeHairOptics( groom.GetAppearance() ).mColor );
        parameters.mBase.mMetalness = 0.0f;
        parameters.mSpecular.mRoughness = kHairRoughness;
        surface->SetOpenPbr( parameters );
        return surface;
    }

    auto CompatibilityGeometryModule::PrepareHair( const scene::World &scene, const core::u32 hoverID, const OutlineSet &selection,
        const OutlineSet &outlines, CompatibilityMeshArena &meshes ) -> void {
        auto previous{ eastl::move( mHair ) };
        mHair.clear();

        for ( const auto &[entity, tag, transform, groom, strands]:
            scene.GetRegistry().view<scene::TagComponent, scene::TransformComponent, scene::GroomComponent, scene::GroomStrands>().each() ) {
            if ( !tag.IsActive() || !strands.GetCards() ) {
                continue;
            }

            const core::u64 actor{ tag.GetGuid() };
            auto &hair{ mHair[actor] };

            if ( const auto found{ previous.find( actor ) }; found != previous.end() ) {
                hair = found->second;
            }

            if ( hair.mCards != strands.GetCards() || hair.mRevision != groom.GetRevision() ) {
                const bool isSameMesh{ hair.mCards == strands.GetCards() };
                hair.mMesh = isSameMesh ? hair.mMesh : MakeHairMesh( *strands.GetCards() );
                hair.mSurface = MakeHairSurface( groom, strands.GetCards()->GetTexture( *RenderSystem::Get()->GetGpuDevice() ) );
                hair.mCards = strands.GetCards();
                hair.mRevision = groom.GetRevision();
            }

            meshes.Acquire( hair.mMesh );

            const auto &world{ transform.GetWorldTransform() };
            const auto id{ core::as<core::u32>( actor ) };
            const auto outline{ PackCompatibilityOutline( selection.Find( entity ) || ( hoverID && id == hoverID ), outlines.Find( entity ) ) };
            mHasOutlines |= outline != 0;
            mOpaque.push_back( Draw{
                .mMesh = hair.mMesh,
                .mSurface = hair.mSurface.GetPtr(),
                .mWorld = world,
                .mNormalMatrix = glm::transpose( glm::inverse( world ) ),
                .mID = tag.IsPickable() ? id : 0u,
                .mOutline = outline,
                .mPalette = kNoPalette,
            } );
        }
    }

    auto CompatibilityGeometryModule::Clear() -> void {
        mOpaque.clear();
        mTransparent.clear();
        mPalettes.clear();
        mHasOutlines = false;
    }

    auto CompatibilityGeometryModule::BeginPipeline( RasterContext &context, FGPipelineHandle pipeline, const PassInputs &pass ) const -> void {
        context.Bind( pipeline );
        mMeshes->BindIndices( context );
        context.BindConstants( kCompatibilityFrameSlot, *pass.mFrame );
        context.BindSampler( kMaterialSamplerSlot, pass.mTargets->mMaterialSampler );
        context.BindTexture( kShadowMapSlot, pass.mShadowMap );
        pass.mEnvironment->BindSources( context, *pass.mTargets );
        pass.mEnvironment->BindLighting( context, *pass.mTargets );
    }

    auto CompatibilityGeometryModule::DrawList( RasterContext &context, eastl::span<const Draw> draws, const PassInputs &pass ) const -> void {
        // The pipeline changes between rigid meshes and skins, material textures with the surface and
        // the draw constants every draw.
        eastl::optional<bool> boundSkinned{};
        const material::SurfaceMaterial *boundSurface{};
        bool texturesBound{};

        for ( const auto &draw: draws ) {
            const auto *range{ mMeshes->Find( draw.mMesh.GetPtr() ) };

            // A pose may leave its mesh's bounds, so skins are always drawn.
            if ( !range || ( !draw.IsSkinned() && !IsInView( *draw.mMesh, draw.mWorld, pass.mFrame->mViewProjection, !pass.mIsShadowView ) ) ) {
                continue;
            }

            if ( boundSkinned != draw.IsSkinned() ) {
                BeginPipeline( context, draw.IsSkinned() ? pass.mPipelines->mSkinned : pass.mPipelines->mRigid, pass );
                boundSkinned = draw.IsSkinned();
                texturesBound = false;
            }

            if ( !texturesBound || draw.mSurface != boundSurface ) {
                for ( core::u32 i{}; i < kMaterialMaps.size(); ++i ) {
                    const auto texture{ draw.mSurface ? draw.mSurface->GetTexture( kMaterialMaps[i] ) : rhi::TextureHandle{} };

                    if ( texture ) {
                        context.BindExternalTexture( kFirstMaterialTextureSlot + i, texture );
                    }
                    else {
                        context.BindTexture( kFirstMaterialTextureSlot + i, pass.mTargets->mFallback );
                    }
                }

                boundSurface = draw.mSurface;
                texturesBound = true;
            }

            if ( draw.IsSkinned() ) {
                context.BindConstants( kJointSlot, mPalettes[draw.mPalette] );
            }

            auto constants{ MakeDrawConstants( draw.mSurface, draw.mWorld, draw.mNormalMatrix, draw.mID, draw.mOutline, pass.mIsBlendPass ) };
            constants.mMaterial.y |= draw.mFadeBits;
            context.BindConstants( kDrawSlot, constants );
            mMeshes->BindStreams( context, *draw.mMesh, *range, draw.IsSkinned() );

            if ( draw.mLevel == 0 ) {
                context.DrawIndexed( range->mIndexCount, 1, range->mFirstIndex );
            }
            else {
                const auto &lod{ draw.mMesh->GetLods()[draw.mLevel] };
                context.DrawIndexed( lod.mIndexCount, 1, range->mFirstLodIndex + lod.mFirstIndex );
            }
        }
    }

    auto CompatibilityGeometryModule::DrawEverything( RasterContext &context, const PassInputs &pass ) const -> void {
        DrawList( context, mOpaque, pass );
        DrawList( context, mTransparent, pass );
    }

    auto CompatibilityGeometryModule::DrawScene( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame, bool shadowed ) const -> void {
        PassInputs pass{
            .mPipelines = &mOpaquePipelines,
            .mTargets = &targets,
            .mEnvironment = &environment,
            .mFrame = &frame,
            .mShadowMap = shadowed ? targets.mShadowMap : targets.mFallback,
        };

        // Like the forward PBR pass, blended meshes first write depth where their texels
        // are opaque, then composite their remaining coverage back to front.
        DrawEverything( context, pass );

        pass.mPipelines = &mBlendPipelines;
        pass.mIsBlendPass = true;
        DrawList( context, mTransparent, pass );
    }

    auto CompatibilityGeometryModule::DrawSelection( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        DrawEverything( context, PassInputs{
            .mPipelines = &mSelectionPipelines,
            .mTargets = &targets,
            .mEnvironment = &environment,
            .mFrame = &frame,
            .mShadowMap = targets.mFallback,
        } );
    }

    auto CompatibilityGeometryModule::DrawShadows( RasterContext &context, const CompatibilityTargets &targets,
        const CompatibilityEnvironmentModule &environment, const CompatibilityFrameConstants &frame ) const -> void {
        DrawEverything( context, PassInputs{
            .mPipelines = &mShadowPipelines,
            .mTargets = &targets,
            .mEnvironment = &environment,
            .mFrame = &frame,
            .mShadowMap = targets.mFallback,
            .mIsShadowView = true,
        } );
    }
}// namespace mikoto::renderer
