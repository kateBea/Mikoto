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

#include <EASTL/array.h>
#include <EASTL/algorithm.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/numeric_limits.h>

#include <assimp/scene.h>
#include <assimp/Importer.hpp>
#include <assimp/DefaultIOSystem.h>
#include <assimp/config.h>
#include <assimp/postprocess.h>
#include <assimp/GltfMaterial.h>

#include <glm/glm.hpp>
#include <glm/gtx/common.hpp>
#include <glm/gtx/compatibility.hpp>

#include <ozz/base/maths/transform.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/runtime/skeleton_utils.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/tools/import2ozz.h>

#include <stb_image.h>
#include <stb_image_write.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Filesystem/FileService.hh>
#include <Filesystem/FileSystem.hh>

#include <Assets/AssimpImporter.hh>
#include <Assets/ImportedModel.hh>
#include <Assets/Utility.hh>
#include <Assets/AnimationFactory.hh>

#include <ozz/animation/offline/animation_builder.h>
#include <Assets/AssetRegistryService.hh>

#include <Animation/Utility.hh>
#include <Animation/SkinningBuilder.hh>
#include <Animation/SkinningPalette.hh>

#include <Material/OpenPbr.hh>

#include <Renderer/Core/LightUnits.hh>

namespace mikoto::asset {

    class ProjectLocalModelIO final : public Assimp::IOSystem {
    public:
        explicit ProjectLocalModelIO( const AssetDependencyResolver &resolver );

        auto getOsSeparator() const -> char override;
        auto Exists( const char *path ) const -> bool override;
        auto Close( Assimp::IOStream *stream ) -> void override;
        auto Open( const char *path, const char *mode ) -> Assimp::IOStream * override;

    private:
        Assimp::DefaultIOSystem mDefault{};
        const AssetDependencyResolver &mResolver;
    };

    ProjectLocalModelIO::ProjectLocalModelIO( const AssetDependencyResolver &resolver )
        : mResolver{ resolver } {
    }

    auto ProjectLocalModelIO::getOsSeparator() const -> char {
        return mDefault.getOsSeparator();
    }

    auto ProjectLocalModelIO::Close( Assimp::IOStream *stream ) -> void {
        mDefault.Close( stream );
    }

    auto ProjectLocalModelIO::Exists( const char *path ) const -> bool {
        return mResolver.GetPath( filesystem::Path{ path } ).IsFile();
    }

    auto ProjectLocalModelIO::Open( const char *path, const char *mode ) -> Assimp::IOStream * {
        return mDefault.Open( mResolver.GetPath( filesystem::Path{ path } ).GetC_Str(), mode );
    }

    using namespace core;
    using namespace filesystem;
    using namespace material;
    using namespace animation;

    // Adapts an already loaded Assimp scene to the existing Ozz cache pipeline.
    class AssimpAnimationImporter final : public ozz::animation::offline::OzzImporter {
    public:
        explicit AssimpAnimationImporter( const aiScene& scene );

        auto Load( core::cstr filename ) -> bool override;
        auto GetAnimationNames() -> AnimationNames override;
        auto GetNodeProperties( core::cstr name ) -> NodeProperties override;
        auto Import( ozz::animation::offline::RawSkeleton* skeleton, const NodeType& types ) -> bool override;
        auto Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloatTrack* ) -> bool override;
        auto Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloat2Track* ) -> bool override;
        auto Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloat3Track* ) -> bool override;
        auto Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloat4Track* ) -> bool override;
        auto Import( core::cstr name, const ozz::animation::Skeleton& skeleton, core::f32 rate,
            ozz::animation::offline::RawAnimation* animation ) -> bool override;

        auto FindNode( core::cstr name ) const -> const aiNode*;
        auto SetTimeRange( core::f32 start, core::f32 end ) -> void;
        auto GetNodeName( const aiNode* node ) const -> const eastl::string&;
        auto SetTargetSkeleton( const ozz::animation::Skeleton &skeleton, const aiAnimation &clip ) -> void;

        /** How many nodes the skeleton gets. Meshes that stand still aren't among them. */
        MKT_NODISCARD auto GetJointCount() const -> core::usize;

    private:
        // [Internal usage]
        auto CollectJoints() -> void;
        auto RegisterNode( const aiNode* node ) -> void;

    private:
        const aiScene& mScene;
        ankerl::unordered_dense::set<const aiNode*> mJoints{};
        ankerl::unordered_dense::map<const aiNode*, eastl::string> mNames{};
        ankerl::unordered_dense::map<eastl::string, const aiNode*> mSourceNodes{};
        ankerl::unordered_dense::map<eastl::string, const aiNode*> mRuntimeNodes{};
        AnimationNames mClipNames{};
        core::f32 mStartTime{};
        core::f32 mEndTime{ -1.0f };
    };

    static auto ValidateRotation( const aiQuaternion& rotation ) -> void {
        const core::f64 lengthSquared{ core::f64{ rotation.x } * rotation.x + core::f64{ rotation.y } * rotation.y +
                                       core::f64{ rotation.z } * rotation.z + core::f64{ rotation.w } * rotation.w };

        if ( lengthSquared <= 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp animation contains a zero-length quaternion." );
        }
    }

    static auto Transform( const aiMatrix4x4& matrix ) -> ozz::math::Transform {
        aiVector3D scale{}, translation{};
        aiQuaternion rotation{};
        matrix.Decompose( scale, rotation, translation );
        ValidateRotation( rotation );
        rotation.Normalize();
        return { { translation.x, translation.y, translation.z },
            { rotation.x, rotation.y, rotation.z, rotation.w },
            { scale.x, scale.y, scale.z } };
    }

    // Assimp keys are in ticks. Preserve default local TRS when a channel
    // omits a component; identity defaults would erase FBX unit scales.
    template<typename Key, typename Value, typename Interpolate>
    static auto Sample( const Key* keys, core::u32 count, core::f64 time, const Value& fallback,
        aiAnimBehaviour before, aiAnimBehaviour after, Interpolate interpolate ) -> Value {
        if ( !count ) {
            return fallback;
        }

        const bool outside{ time < keys[0].mTime || time > keys[count - 1].mTime };
        const auto behavior{ time < keys[0].mTime ? before : after };

        if ( outside && behavior == aiAnimBehaviour_DEFAULT ) {
            return fallback;
        }

        if ( count == 1 ) {
            return keys[0].mValue;
        }

        const core::f64 span{ keys[count - 1].mTime - keys[0].mTime };

        if ( outside && behavior == aiAnimBehaviour_REPEAT && span > 0 ) {
            time = keys[0].mTime + glm::fmod( glm::fmod( time - keys[0].mTime, span ) + span, span );
        }

        if ( behavior != aiAnimBehaviour_LINEAR ) {
            if ( time <= keys[0].mTime ) {
                return keys[0].mValue;
            }

            if ( time >= keys[count - 1].mTime ) {
                return keys[count - 1].mValue;
            }
        }

        core::u32 lower{};
        core::u32 upper{ count - 1 };

        while ( upper - lower > 1 ) {
            const core::u32 middle{ lower + ( upper - lower ) / 2 };

            if ( keys[middle].mTime <= time ) {
                lower = middle;
            }
            else {
                upper = middle;
            }
        }

        const core::f64 duration{ keys[upper].mTime - keys[lower].mTime };
        const core::f32 alpha{ duration > 0 ? static_cast<core::f32>( ( time - keys[lower].mTime ) / duration ) : 0.0f };
        return interpolate( keys[lower].mValue, keys[upper].mValue, alpha );
    }

    static auto Matrix( const aiMatrix4x4& m ) -> core::float4x4 {
        return { { m.a1, m.b1, m.c1, m.d1 }, { m.a2, m.b2, m.c2, m.d2 }, { m.a3, m.b3, m.c3, m.d3 }, { m.a4, m.b4, m.c4, m.d4 } };
    }

    static auto EmbeddedTexture( const aiTexture& texture, const filesystem::Path& modelPath, core::u32 index ) -> filesystem::Path {
        const auto path{ filesystem::PathBuilder{}
            .SetPath( filesystem::CacheDirectories::GetEntry( filesystem::CacheKind::eEmbedded, modelPath, {} ) )
            .SetPath( string::Format( "{}.png", index ) )
            .Build() };

        if ( !texture.pcData || !texture.mWidth || texture.mWidth > static_cast<core::u32>( eastl::numeric_limits<core::i32>::max() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp embedded texture has invalid data or dimensions." );
        }

        core::i32 width{};
        core::i32 height{};
        core::i32 channels{};
        eastl::vector<core::ubyte> pixels{};

        if ( texture.mHeight == 0 ) {
            // Copy decoded pixels, not the compressed source bytes, into
            // owned storage before releasing the decoder allocation.
            eastl::unique_ptr<stbi_uc, void ( * )( void* )> decoded{
                stbi_load_from_memory( reinterpret_cast<const stbi_uc*>( texture.pcData ), static_cast<core::i32>( texture.mWidth ),
                    &width, &height, &channels, STBI_rgb_alpha ),
                stbi_image_free
            };

            if ( !decoded || width <= 0 || height <= 0 || width > eastl::numeric_limits<core::i32>::max() / 4 ) {
                MKT_THROW_RUNTIME_ERROR( "Assimp embedded texture could not be decoded." );
            }

            pixels.assign( decoded.get(), decoded.get() + core::usize{ static_cast<core::u32>( width ) } * static_cast<core::u32>( height ) * 4 );
        }
        else {
            if ( texture.mHeight > static_cast<core::u32>( eastl::numeric_limits<core::i32>::max() ) || texture.mWidth > static_cast<core::u32>( eastl::numeric_limits<core::i32>::max() / 4 ) ) {
                MKT_THROW_RUNTIME_ERROR( "Assimp embedded texture exceeds encoder dimensions." );
            }

            width = static_cast<core::i32>( texture.mWidth );
            height = static_cast<core::i32>( texture.mHeight );

            pixels.resize( core::usize{ texture.mWidth } * texture.mHeight * 4 );
            // aiTexel is BGRA in memory; explicitly export RGBA for the image loader.
            for ( core::usize pixel{}; pixel < core::usize{ texture.mWidth } * texture.mHeight; ++pixel ) {
                const auto& value{ texture.pcData[pixel] };
                pixels[pixel * 4] = value.r;
                pixels[pixel * 4 + 1] = value.g;
                pixels[pixel * 4 + 2] = value.b;
                pixels[pixel * 4 + 3] = value.a;
            }
        }

        eastl::vector<core::ubyte> png{};
        const auto append{ []( void* context, void* data, core::i32 size ) {
            auto& bytes{ *static_cast<eastl::vector<core::ubyte>*>( context ) };
            const auto* first{ static_cast<const core::ubyte*>( data ) };
            bytes.insert( bytes.end(), first, first + size );
        } };

        if ( !stbi_write_png_to_func( append, &png, width, height, 4, pixels.data(), width * 4 ) ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp embedded texture PNG encoding failed." );
        }

        if ( !filesystem::ReplaceFileContents( path, png.data(), png.size() ) ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot write the embedded texture file." );
        }

        return filesystem::Path{ path.GetAbsolute() };
    }

    // An emissive colour of one at intensity one is radiance one in the shaders: 10,000 nits.
    static constexpr core::f32 kAssimpEmissionNitsPerUnit{ renderer::ShaderToLuminance( 1.0f ) };

    // Assimp's materials are glTF-like ( or legacy Phong ), so they map onto OpenPBR through the
    // same Khronos table as glTF's ( MapGltfToOpenPbr ).
    static auto ImportMaterial( const aiMaterial& source ) -> material::SurfaceMaterialDescription {
        material::SurfaceMaterialDescription result{};
        material::GltfPbrInputs inputs{};

        // Legacy materials are usually dielectric and non-emissive.
        inputs.mMetallic = 0.0f;
        inputs.mEmissive = core::float3{};

        aiString name{};
        source.Get( AI_MATKEY_NAME, name );
        result.mName = name.C_Str();
        aiColor4D color{ 1, 1, 1, 1 };

        if ( source.Get( AI_MATKEY_BASE_COLOR, color ) != AI_SUCCESS ) {
            source.Get( AI_MATKEY_COLOR_DIFFUSE, color );
        }

        inputs.mBaseColor = { color.r, color.g, color.b, color.a };
        source.Get( AI_MATKEY_METALLIC_FACTOR, inputs.mMetallic );

        // A metalness map without a factor means the map decides alone.
        if ( source.GetTextureCount( aiTextureType_METALNESS ) && inputs.mMetallic == 0.0f ) {
            core::f32 authored{};

            if ( source.Get( AI_MATKEY_METALLIC_FACTOR, authored ) != AI_SUCCESS ) {
                inputs.mMetallic = 1.0f;
            }
        }

        // Phong shininess n to roughness: Blinn-Phong n matches Beckmann α² = 2 / ( n + 2 ), roughness = √α.
        if ( source.Get( AI_MATKEY_ROUGHNESS_FACTOR, inputs.mRoughness ) != AI_SUCCESS ) {
            core::f32 shininess{};

            if ( source.Get( AI_MATKEY_SHININESS, shininess ) == AI_SUCCESS ) {
                inputs.mRoughness = glm::sqrt( 2.0f / ( eastl::max( shininess, 0.0f ) + 2.0f ) );
            }
        }

        aiColor3D emission{};

        if ( source.Get( AI_MATKEY_COLOR_EMISSIVE, emission ) != AI_SUCCESS &&
             ( source.GetTextureCount( aiTextureType_EMISSIVE ) || source.GetTextureCount( aiTextureType_EMISSION_COLOR ) ) ) {
            emission = aiColor3D{ 1, 1, 1 };
        }

        inputs.mEmissive = { emission.r, emission.g, emission.b };
        source.Get( AI_MATKEY_EMISSIVE_INTENSITY, inputs.mEmissiveStrength );

        core::i32 twoSided{};
        source.Get( AI_MATKEY_TWOSIDED, twoSided );
        result.mDoubleSided = twoSided != 0;

        core::f32 opacity{ color.a };
        source.Get( AI_MATKEY_OPACITY, opacity );
        inputs.mBaseColor.a = glm::clamp( opacity, 0.0f, 1.0f );
        aiString mode{};

        if ( source.Get( AI_MATKEY_GLTF_ALPHAMODE, mode ) == AI_SUCCESS ) {
            const eastl::string_view alpha{ mode.C_Str() };
            result.mAlphaMode = alpha == "MASK" ? material::AlphaMode::eMask : alpha == "BLEND" ? material::AlphaMode::eBlend
                                                                                                : material::AlphaMode::eOpaque;
        }
        else if ( opacity < 1.0f ) {
            result.mAlphaMode = material::AlphaMode::eBlend;
        }

        source.Get( AI_MATKEY_GLTF_ALPHACUTOFF, result.mAlphaCutoff );
        result.mOpenPbr = material::MapGltfToOpenPbr( inputs, kAssimpEmissionNitsPerUnit );
        result.mEmissionFollowsExposure = material::IsPaintedEmission( inputs );
        result.mIsTransmissionTinted = inputs.mTransmission > 0.0f;
        return result;
    }

    struct TextureSlot {
        aiTextureType mType{};
        material::MapType mMap{};
    };

    static auto Textures( const aiScene& scene, const aiMaterial& source, const filesystem::Path& path,
        const AssetDependencyResolver &resolver, material::SurfaceMaterialDescription& target, ankerl::unordered_dense::map<const aiTexture*, filesystem::Path>& embedded ) -> void {
        // Prefer PBR names, then legacy aliases. UV index is returned by
        // GetTexture; texture-stack index and UV-channel index are unrelated.
        static constexpr eastl::array slots{
            TextureSlot{ aiTextureType_BASE_COLOR, material::MapType::eBaseColor },
            TextureSlot{ aiTextureType_DIFFUSE, material::MapType::eBaseColor },
            TextureSlot{ aiTextureType_NORMALS, material::MapType::eNormal },
            TextureSlot{ aiTextureType_NORMAL_CAMERA, material::MapType::eNormal },
            TextureSlot{ aiTextureType_EMISSION_COLOR, material::MapType::eEmission },
            TextureSlot{ aiTextureType_EMISSIVE, material::MapType::eEmission },
            TextureSlot{ aiTextureType_AMBIENT_OCCLUSION, material::MapType::eOcclusion },
            TextureSlot{ aiTextureType_LIGHTMAP, material::MapType::eOcclusion },
            TextureSlot{ aiTextureType_METALNESS, material::MapType::eMetalness },
            TextureSlot{ aiTextureType_DIFFUSE_ROUGHNESS, material::MapType::eRoughness }
        };
        ankerl::unordered_dense::set<material::MapType> loaded{};

        for ( const auto& slot: slots ) {
            if ( loaded.contains( slot.mMap ) ) {
                continue;
            }

            aiString uri{};
            core::u32 uv{};

            if ( source.GetTexture( slot.mType, 0, &uri, nullptr, &uv ) != AI_SUCCESS ) {
                continue;
            }

            if ( uv > 1 ) {
                MKT_CORE_LOGGER_WARN( "Assimp material '{}' uses unsupported UV channel {}.", target.mName, uv );
                continue;
            }

            filesystem::Path texturePath{};

            if ( const auto* texture{ scene.GetEmbeddedTexture( uri.C_Str() ) } ) {
                auto found{ embedded.find( texture ) };

                if ( found == embedded.end() ) {
                    found = embedded.emplace( texture, EmbeddedTexture( *texture, path, static_cast<core::u32>( embedded.size() ) ) ).first;
                }

                texturePath = found->second;
            }
            else {
                texturePath = resolver.GetPath( filesystem::Path{ uri.C_Str() } );

                if ( !texturePath.IsFile() ) {
                    MKT_CORE_LOGGER_WARN( "Assimp texture is missing: {}", texturePath.GetC_Str() );
                    continue;
                }
            }

            // One image named as both the metalness and the roughness map is glTF's packed
            // texture ( blue metalness, green roughness ), as Assimp reports glTF files.
            // MeshFactory owns the single texture upload. Embedded images are exported first
            // so it can consume ordinary file paths.
            const auto existing{ eastl::find_if( target.mTextureBindings.begin(), target.mTextureBindings.end(), [&]( const auto& entry ) {
                return entry.first == texturePath &&
                       ( ( entry.second.mMapType == material::MapType::eMetalness && slot.mMap == material::MapType::eRoughness ) ||
                           ( entry.second.mMapType == material::MapType::eRoughness && slot.mMap == material::MapType::eMetalness ) );
            } ) };

            if ( existing != target.mTextureBindings.end() ) {
                existing->second.mMapType = material::MapType::eMetalnessRoughness;
            }
            else {
                target.mTextureBindings.emplace_back( texturePath, PBRMap{ .mMapType = slot.mMap, .mUvSet = static_cast<core::i32>( uv ) } );
            }

            loaded.insert( slot.mMap );
        }
    }

    static auto AddWeight( VertexDescription_Std430Alignment& vertex, core::u32 joint, core::f32 weight ) -> void {
        if ( weight <= 0 ) {
            return;
        }
        // Keep the strongest eight influences, then normalize once. Input
        // bone order must not decide which influences survive truncation.
        for ( core::u32 index{}; index < 8; ++index ) {
            auto& weights{ index < 4 ? vertex.mWeights0 : vertex.mWeights1 };
            auto& joints{ index < 4 ? vertex.mJoints0 : vertex.mJoints1 };
            const core::u32 component{ index % 4 };

            if ( weight > weights[component] ) {
                const core::f32 previousWeight{ weights[component] };
                const core::u32 previousJoint{ weights[component] > 0 ? joints[component] : 0u };
                weights[component] = weight;
                joints[component] = joint;
                weight = previousWeight;
                joint = previousJoint;
            }
        }
    }


    AssimpAnimationImporter::AssimpAnimationImporter( const aiScene& scene )
        : mScene{ scene } {
        RegisterNode( scene.mRootNode );
        CollectJoints();

        for ( core::u32 index{}; index < scene.mNumAnimations; ++index ) {
            // The index keeps names unique even after filesystem sanitization.
            auto name{ string::Format( "clip_{}_{}", index, scene.mAnimations[index]->mName.C_Str() ) };

            for ( auto& character: name ) {
                if ( !( ( character >= 'a' && character <= 'z' ) || ( character >= 'A' && character <= 'Z' ) ||
                         ( character >= '0' && character <= '9' ) || character == '_' || character == '-' ) ) {
                    character = '_';
                }
            }

            mClipNames.emplace_back( name.c_str() );
        }
    }

    auto AssimpAnimationImporter::GetJointCount() const -> core::usize {
        return mJoints.size();
    }

    auto AssimpAnimationImporter::CollectJoints() -> void {
        MKT_BEGIN_PROFILER();
        ankerl::unordered_dense::set<const aiNode*> moving{};
        bool hasBones{};
        const auto addMoving{ [&]( const aiString& name ) {
            if ( const auto found{ mSourceNodes.find( name.C_Str() ) }; found != mSourceNodes.end() && found->second ) {
                moving.insert( found->second );
            }
        } };

        for ( core::u32 index{}; index < mScene.mNumAnimations; ++index ) {
            const auto& clip{ *mScene.mAnimations[index] };

            for ( core::u32 channel{}; channel < clip.mNumChannels; ++channel ) {
                addMoving( clip.mChannels[channel]->mNodeName );
            }

            // Without a joint there would be no clip for a mesh that only its morph targets move.
            for ( core::u32 channel{}; channel < clip.mNumMorphMeshChannels; ++channel ) {
                const eastl::string name{ clip.mMorphMeshChannels[channel]->mName.C_Str() };
                addMoving( aiString{ name.substr( 0, name.find( '*' ) ).c_str() } );
            }
        }

        for ( core::u32 index{}; index < mScene.mNumMeshes; ++index ) {
            const auto& mesh{ *mScene.mMeshes[index] };
            hasBones |= mesh.HasBones();

            for ( core::u32 bone{}; bone < mesh.mNumBones; ++bone ) {
                if ( mesh.mBones[bone]->mNode ) {
                    moving.insert( mesh.mBones[bone]->mNode );
                }
                else {
                    addMoving( mesh.mBones[bone]->mName );
                }
            }
        }

        if ( moving.empty() ) {
            return;
        }

        // What moves, what hangs on it, and the way up to the root, which holds changes of units and axes.
        const auto addMoved{ [&]( auto&& self, const aiNode* node, const bool isCarried ) -> bool {
            const bool isMoved{ isCarried || moving.contains( node ) };
            bool isJoint{ isMoved };

            for ( core::u32 child{}; child < node->mNumChildren; ++child ) {
                isJoint |= self( self, node->mChildren[child], isMoved );
            }

            if ( isJoint ) {
                mJoints.insert( node );
            }

            return isJoint;
        } };
        addMoved( addMoved, mScene.mRootNode, false );

        if ( !hasBones ) {
            return;
        }

        // A character keeps its helpers without a mesh as well: clips from other files may move them.
        const auto hasMeshes{ []( auto&& self, const aiNode* node ) -> bool {
            bool found{ node->mNumMeshes != 0 };

            for ( core::u32 child{}; child < node->mNumChildren && !found; ++child ) {
                found = self( self, node->mChildren[child] );
            }

            return found;
        } };
        const auto addHelpers{ [&]( auto&& self, const aiNode* node, const bool isHelper ) -> void {
            if ( isHelper ) {
                mJoints.insert( node );
            }

            for ( core::u32 child{}; child < node->mNumChildren; ++child ) {
                const auto* next{ node->mChildren[child] };

                if ( isHelper || mJoints.contains( next ) || !hasMeshes( hasMeshes, next ) ) {
                    self( self, next, isHelper || !mJoints.contains( next ) );
                }
            }
        } };
        addHelpers( addHelpers, mScene.mRootNode, false );
    }

    auto AssimpAnimationImporter::RegisterNode( const aiNode* node ) -> void {
        if ( !node ) {
            return;
        }

        const auto name{ string::Format( "{}__node_{}", node->mName.C_Str(), mNames.size() ) };
        mNames.emplace( node, name );
        mRuntimeNodes.emplace( name, node );
        const auto [entry, inserted]{ mSourceNodes.emplace( node->mName.C_Str(), node ) };

        if ( !inserted ) {
            entry->second = nullptr;// Ambiguous source names must never silently bind to another bone.
        }

        for ( core::u32 child{}; child < node->mNumChildren; ++child ) {
            RegisterNode(
                node->mChildren[child] );
        }
    }

    auto AssimpAnimationImporter::SetTimeRange( core::f32 start, core::f32 end ) -> void {
        mStartTime = start;
        mEndTime = end;
    }

    auto AssimpAnimationImporter::SetTargetSkeleton( const ozz::animation::Skeleton &skeleton, const aiAnimation &clip ) -> void {
        // Reuse a selected Skeleton, as in UE animation-only imports. Bind exact
        // authored names; only Mikoto's own disambiguation suffix may be removed.
        // This is compatible-rig import, not automatic retargeting between rigs.
        // https://dev.epicgames.com/documentation/en-us/unreal-engine/importing-animations-using-fbx-in-unreal-engine
        eastl::vector<const aiNode *> nodes{};
        ankerl::unordered_dense::set<const aiNode *> bound{};
        nodes.reserve( skeleton.num_joints() );
        for ( const auto *name: skeleton.joint_names() ) {
            eastl::string sourceName{ name };
            const auto suffix{ sourceName.rfind( "__node_" ) };
            if ( suffix != eastl::string::npos ) {
                sourceName.resize( suffix );
            }
            const auto found{ mSourceNodes.find( sourceName ) };
            const aiNode *node{};
            if ( found != mSourceNodes.end() ) {
                node = FindNode( sourceName.c_str() );
                bound.insert( node );
            }
            nodes.push_back( node );
            mRuntimeNodes[name] = node;
        }
        // Missing target mesh/attachment nodes may keep their authored rest pose.
        // Terminal source helpers (for example HumanF's spineProxy) may be
        // absent from the model. Animated branching bones must still bind, so a
        // different rig cannot silently produce a rest-pose-only clip.
        core::u32 animatedBindings{};
        for ( core::u32 channel{}; channel < clip.mNumChannels; ++channel ) {
            const auto *node{ FindNode( clip.mChannels[channel]->mNodeName.C_Str() ) };
            if ( bound.contains( node ) ) {
                ++animatedBindings;
            }
            else if ( node->mNumChildren != 0 ) {
                MKT_THROW_RUNTIME_ERROR( string::Format(
                    "The selected skeleton has no animated joint '{}'. Choose the matching character model; different rigs require retargeting. Xbot thumbnails do not select the import skeleton.",
                    node->mName.C_Str() ) );
            }
        }
        if ( animatedBindings == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "The selected skeleton shares no animated joints with this clip. Choose the matching character model or retarget it." );
        }
        for ( core::i32 joint{}; joint < skeleton.num_joints(); ++joint ) {
            if ( !nodes[joint] ) {
                continue;
            }
            const auto parent{ skeleton.joint_parents()[joint] };
            if ( parent >= 0 && ( !nodes[parent] || nodes[joint]->mParent != nodes[parent] ) ) {
                MKT_THROW_RUNTIME_ERROR( string::Format(
                    "Animation hierarchy differs at joint '{}'. Choose its matching skeleton model or retarget the animation.", skeleton.joint_names()[joint] ) );
            }
        }
    }

    auto AssimpAnimationImporter::GetNodeName( const aiNode* node ) const -> const eastl::string& {
        const auto found{ mNames.find( node ) };

        if ( found == mNames.end() ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp bone references a node outside the imported hierarchy." );
        }

        return found->second;
    }

    auto AssimpAnimationImporter::FindNode( core::cstr name ) const -> const aiNode* {
        const auto found{ mSourceNodes.find( name ) };

        if ( found == mSourceNodes.end() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Animation source is missing node '{}'.", name ) );
        }
        if ( !found->second ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Animation source contains multiple nodes named '{}'; the channel cannot be bound unambiguously.", name ) );
        }

        return found->second;
    }

    auto AssimpAnimationImporter::Load( core::cstr ) -> bool {
        return mScene.mRootNode != nullptr;
    }

    auto AssimpAnimationImporter::Import( ozz::animation::offline::RawSkeleton* skeleton, const NodeType& ) -> bool {
        // Include ancestors and moving attachments, not just aiBones. Their local
        // transforms carry unit conversion and can have animation channels too.
        if ( mJoints.empty() ) {
            return false;
        }

        skeleton->roots.resize( 1 );
        const auto visit{ [&]( auto&& self, const aiNode* node, auto& joint ) -> void {
            joint.name = GetNodeName( node ).c_str();
            joint.transform = Transform( node->mTransformation );

            for ( core::u32 index{}; index < node->mNumChildren; ++index ) {
                if ( mJoints.contains( node->mChildren[index] ) ) {
                    joint.children.emplace_back();
                    self( self, node->mChildren[index], joint.children.back() );
                }
            }
        } };
        visit( visit, mScene.mRootNode, skeleton->roots[0] );
        return skeleton->Validate();
    }

    auto AssimpAnimationImporter::GetAnimationNames() -> AnimationNames {
        return mClipNames;
    }

    auto AssimpAnimationImporter::Import( core::cstr name, const ozz::animation::Skeleton& skeleton, core::f32 rate,
        ozz::animation::offline::RawAnimation* output ) -> bool {
        const aiAnimation* clip{};

        for ( core::usize index{}; index < mClipNames.size(); ++index ) {
            if ( mClipNames[index] == name ) {
                clip = mScene.mAnimations[index];
                break;
            }
        }

        if ( !clip ) {
            return false;
        }

        const core::f64 ticksPerSecond{ clip->mTicksPerSecond > 0 ? clip->mTicksPerSecond : 25.0 };
        core::f64 durationTicks{ eastl::max( 0.0, clip->mDuration ) };
        ankerl::unordered_dense::map<const aiNode*, const aiNodeAnim*> channels{};

        for ( core::u32 index{}; index < clip->mNumChannels; ++index ) {
            const auto* channel{ clip->mChannels[index] };
            channels.emplace( FindNode( channel->mNodeName.C_Str() ), channel );

            if ( channel->mNumPositionKeys ) {
                durationTicks = eastl::max( durationTicks, channel->mPositionKeys[channel->mNumPositionKeys - 1].mTime );
            }

            if ( channel->mNumRotationKeys ) {
                durationTicks = eastl::max( durationTicks, channel->mRotationKeys[channel->mNumRotationKeys - 1].mTime );
            }

            if ( channel->mNumScalingKeys ) {
                durationTicks = eastl::max( durationTicks, channel->mScalingKeys[channel->mNumScalingKeys - 1].mTime );
            }
        }

        output->name = name;
        const core::f32 sourceDuration{ static_cast<core::f32>( glm::max( durationTicks / ticksPerSecond, 1.0 / 30.0 ) ) };
        const core::f32 endTime{ mEndTime < 0 ? sourceDuration : mEndTime };
        if ( mStartTime < 0 || endTime <= mStartTime || endTime > sourceDuration ) {
            MKT_THROW_INVALID_ARGUMENT( "Animation time range must lie within the source clip." );
        }
        // Keep sampling in the source's double-precision tick domain. A float
        // duration converted back to ticks can pass the last key (22 becomes
        // 22.00000048), making DEFAULT post behavior bake a rest pose at the end.
        const core::f64 startTicks{ glm::min( core::f64{ mStartTime } * ticksPerSecond, durationTicks ) };
        const core::f64 endTicks{ endTime == sourceDuration ? durationTicks :
            glm::min( core::f64{ endTime } * ticksPerSecond, durationTicks ) };
        const core::f64 duration{ endTicks > startTicks ? ( endTicks - startTicks ) / ticksPerSecond : endTime - mStartTime };
        output->duration = static_cast<core::f32>( duration );
        const core::f32 sampleRate{ rate > 0 ? rate : 30.0f };
        const core::f64 intervalCount{ glm::ceil( duration * sampleRate ) };

        if ( intervalCount > 1000000.0 ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp animation sampling exceeds one million intervals." );
        }

        const core::u32 intervals{ eastl::max( 1u, static_cast<core::u32>( intervalCount ) ) };
        output->tracks.resize( skeleton.num_joints() );

        for ( core::i32 joint{}; joint < skeleton.num_joints(); ++joint ) {
            const auto* node{ mRuntimeNodes.at( skeleton.joint_names()[joint] ) };
            const auto rest{ ozz::animation::GetJointRestPoseLocalSpace( skeleton, joint ) };
            aiVector3D scale{ rest.scale.x, rest.scale.y, rest.scale.z };
            aiVector3D translation{ rest.translation.x, rest.translation.y, rest.translation.z };
            aiQuaternion rotation{ rest.rotation.w, rest.rotation.x, rest.rotation.y, rest.rotation.z };
            auto& track{ output->tracks[joint] };
            const auto found{ channels.find( node ) };
            const auto* channel{ found != channels.end() ? found->second : nullptr };
            // Static ancestors belong to the selected model's bind space. An
            // animation-only FBX can omit its root axis/unit conversion; using
            // that file's static root would rotate the whole skinned character.
            if ( channel ) {
                node->mTransformation.Decompose( scale, rotation, translation );
            }
            const core::u32 samples{ channel ? intervals + 1 : 1 };

            for ( core::u32 sample{}; sample < samples; ++sample ) {
                const core::f64 ratio{ static_cast<core::f64>( sample ) / intervals };
                const core::f32 time{ sample == intervals ? output->duration : static_cast<core::f32>( duration * ratio ) };
                const core::f64 ticks{ sample == intervals ? endTicks : glm::mix( startTicks, endTicks, ratio ) };
                auto position{ translation };
                auto orientation{ rotation };
                auto scaling{ scale };

                if ( channel ) {
                    const auto lerp{ []( const aiVector3D& a, const aiVector3D& b, core::f32 t ) {
                        return a + ( b - a ) * t;
                    } };
                    const auto slerp{ []( const aiQuaternion& a, const aiQuaternion& b, core::f32 t ) {
                        aiQuaternion value{};
                        aiQuaternion::Interpolate( value, a, b, t );
                        return value.Normalize();
                    } };
                    position = Sample( channel->mPositionKeys, channel->mNumPositionKeys, ticks, translation, channel->mPreState, channel->mPostState, lerp );
                    scaling = Sample( channel->mScalingKeys, channel->mNumScalingKeys, ticks, scale, channel->mPreState, channel->mPostState, lerp );
                    orientation = Sample( channel->mRotationKeys, channel->mNumRotationKeys, ticks, rotation, channel->mPreState, channel->mPostState, slerp );
                }

                ValidateRotation( orientation );
                orientation.Normalize();
                track.translations.push_back( { time, { position.x, position.y, position.z } } );
                track.rotations.push_back( { time, { orientation.x, orientation.y, orientation.z, orientation.w } } );
                track.scales.push_back( { time, { scaling.x, scaling.y, scaling.z } } );
            }
        }

        return output->Validate();
    }

    auto AssimpAnimationImporter::GetNodeProperties( core::cstr ) -> NodeProperties {
        return {};
    }

    auto AssimpAnimationImporter::Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloatTrack* ) -> bool {
        return false;
    }

    auto AssimpAnimationImporter::Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloat2Track* ) -> bool {
        return false;
    }

    auto AssimpAnimationImporter::Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloat3Track* ) -> bool {
        return false;
    }

    auto AssimpAnimationImporter::Import( core::cstr, core::cstr, core::cstr, NodeProperty::Type, core::f32, ozz::animation::offline::RawFloat4Track* ) -> bool {
        return false;
    }


    // Assimp puts the name of the group or of the shape's mesh before or after the target's own.
    static auto GetMorphName( const aiAnimMesh& target, const core::usize index ) -> eastl::string {
        const eastl::string name{ target.mName.C_Str() };
        const auto dot{ name.rfind( '.' ) };

        if ( name.empty() ) {
            return string::Format( "Target {}", index + 1 );
        }

        if ( dot == eastl::string::npos || dot == 0 || dot + 1 == name.size() ) {
            return name;
        }

        const auto before{ name.substr( 0, dot ) };
        const auto after{ name.substr( dot + 1 ) };
        return after.find( before ) == 0 ? before : after;
    }

    static auto ReadMorphTargets( const aiMesh& mesh ) -> eastl::vector<renderer::MorphTarget> {
        static constexpr core::f32 kStill{ 1e-7f };
        eastl::vector<renderer::MorphTarget> targets( mesh.mNumAnimMeshes );

        for ( core::u32 index{}; index < mesh.mNumAnimMeshes; ++index ) {
            const auto& source{ *mesh.mAnimMeshes[index] };
            targets[index].mName = GetMorphName( source, index );

            for ( core::u32 vertex{}; vertex < eastl::min( source.mNumVertices, mesh.mNumVertices ); ++vertex ) {
                const auto subtract{ []( const aiVector3D& to, const aiVector3D& from ) { return core::float3{ to.x - from.x, to.y - from.y, to.z - from.z }; } };
                const renderer::MorphDelta delta{
                    .mVertex = vertex,
                    .mPosition = source.HasPositions() ? subtract( source.mVertices[vertex], mesh.mVertices[vertex] ) : core::float3{},
                    .mNormal = source.HasNormals() && mesh.HasNormals() ? subtract( source.mNormals[vertex], mesh.mNormals[vertex] ) : core::float3{},
                };

                if ( glm::length( delta.mPosition ) > kStill ) {
                    targets[index].mDeltas.push_back( delta );
                }
            }
        }

        return targets;
    }

    // The mesh whose morph targets a channel moves. FBX names the node, a star and a number.
    static auto FindMorphedMesh( const aiScene& scene, const eastl::string_view channel ) -> const aiMesh* {
        const eastl::string name{ channel.substr( 0, channel.find( '*' ) ) };
        const aiMesh* any{};

        if ( const auto* node{ scene.mRootNode->FindNode( name.c_str() ) } ) {
            for ( core::u32 index{}; index < node->mNumMeshes; ++index ) {
                if ( const auto* mesh{ scene.mMeshes[node->mMeshes[index]] }; mesh->mNumAnimMeshes != 0 ) {
                    return mesh;
                }
            }
        }

        for ( core::u32 index{}; index < scene.mNumMeshes; ++index ) {
            const auto* mesh{ scene.mMeshes[index] };

            if ( mesh->mNumAnimMeshes != 0 ) {
                any = any ? any : mesh;

                if ( name == mesh->mName.C_Str() ) {
                    return mesh;
                }
            }
        }

        return any;
    }

    // @param start In seconds, for a part of a clip; the end is negative for all of it.
    static auto ReadMorphCurves( const aiScene& scene, const aiAnimation& clip, const core::f32 start = 0.0f, const core::f32 end = -1.0f ) -> eastl::vector<animation::ClipCurve> {
        const core::f64 ticksPerSecond{ clip.mTicksPerSecond > 0 ? clip.mTicksPerSecond : 25.0 };
        eastl::vector<animation::ClipCurve> curves{};

        for ( core::u32 index{}; index < clip.mNumMorphMeshChannels; ++index ) {
            const auto& channel{ *clip.mMorphMeshChannels[index] };
            const auto* mesh{ FindMorphedMesh( scene, channel.mName.C_Str() ) };

            if ( mesh == nullptr ) {
                continue;
            }

            eastl::vector<animation::ClipCurve> found( mesh->mNumAnimMeshes );

            for ( core::u32 key{}; key < channel.mNumKeys; ++key ) {
                const auto& values{ channel.mKeys[key] };
                const auto time{ static_cast<core::f32>( values.mTime / ticksPerSecond ) };

                for ( core::u32 entry{}; entry < values.mNumValuesAndWeights; ++entry ) {
                    if ( values.mValues[entry] < found.size() ) {
                        found[values.mValues[entry]].mKeys.push_back( { .mTime = time, .mValue = static_cast<core::f32>( values.mWeights[entry] ) } );
                    }
                }
            }

            for ( core::u32 target{}; target < found.size(); ++target ) {
                auto& curve{ found[target] };
                curve.mName = GetMorphName( *mesh->mAnimMeshes[target], target );

                if ( start > 0.0f || end >= 0.0f ) {
                    const auto last{ end >= 0.0f ? end : static_cast<core::f32>( clip.mDuration / ticksPerSecond ) };
                    animation::ClipCurve part{ .mName = curve.mName };

                    if ( !curve.mKeys.empty() ) {
                        part.mKeys.push_back( { .mTime = 0.0f, .mValue = curve.Sample( start ) } );

                        for ( const auto& key: curve.mKeys ) {
                            if ( key.mTime > start && key.mTime < last ) {
                                part.mKeys.push_back( { .mTime = key.mTime - start, .mValue = key.mValue } );
                            }
                        }

                        part.mKeys.push_back( { .mTime = last - start, .mValue = curve.Sample( last ) } );
                    }

                    curve = eastl::move( part );
                }

                animation::AddCurve( curves, eastl::move( curve ), false );
            }
        }

        return curves;
    }

    auto AnimationFactory::GetSourceClips( const filesystem::Path &source ) -> eastl::vector<AnimationSourceClip> {
        const AssetDependencyResolver dependencies{ source };
        Assimp::Importer parser{};
        parser.SetIOHandler( new ProjectLocalModelIO{ dependencies } );
        const auto *scene{ parser.ReadFile( source.GetAbsolute().c_str(), 0 ) };
        if ( !scene || !scene->HasAnimations() ) {
            MKT_THROW_RUNTIME_ERROR( scene ? "Source contains no animation takes." : parser.GetErrorString() );
        }
        eastl::vector<AnimationSourceClip> clips{};
        clips.reserve( scene->mNumAnimations );
        for ( core::u32 index{}; index < scene->mNumAnimations; ++index ) {
            const auto &clip{ *scene->mAnimations[index] };
            const core::f64 rate{ clip.mTicksPerSecond > 0 ? clip.mTicksPerSecond : 25.0 };
            clips.push_back( AnimationSourceClip{
                .mName = clip.mName.length ? eastl::string{ clip.mName.C_Str() } : string::Format( "Take {}", index + 1 ),
                .mIndex = index,
                .mChannels = clip.mNumChannels,
                .mDuration = static_cast<core::f32>( glm::max( clip.mDuration / rate, 1.0 / 30.0 ) ),
            } );
        }
        return clips;
    }

    auto AnimationFactory::Import( const AnimationImportDescription &description,
        const animation::Skeleton &skeleton ) -> core::Ref<Animation> {
        if ( !skeleton.GetOzzSkeleton() || description.mSampleRate < 1.0f || description.mSampleRate > 240.0f ) {
            MKT_THROW_INVALID_ARGUMENT( "Animation import requires a target skeleton and a sample rate between 1 and 240 Hz." );
        }
        const AssetDependencyResolver dependencies{ description.mSource };
        Assimp::Importer parser{};
        parser.SetIOHandler( new ProjectLocalModelIO{ dependencies } );
        const auto *scene{ parser.ReadFile( description.mSource.GetAbsolute().c_str(), 0 ) };
        if ( !scene || description.mClipIndex >= scene->mNumAnimations ) {
            MKT_THROW_RUNTIME_ERROR( scene ? "Selected animation take no longer exists." : parser.GetErrorString() );
        }
        AssimpAnimationImporter importer{ *scene };
        importer.SetTargetSkeleton( *skeleton.GetOzzSkeleton(), *scene->mAnimations[description.mClipIndex] );
        importer.SetTimeRange( description.mStartTime, description.mEndTime );
        const auto names{ importer.GetAnimationNames() };
        ozz::animation::offline::RawAnimation raw{};
        if ( !importer.Import( names[description.mClipIndex].c_str(), *skeleton.GetOzzSkeleton(), description.mSampleRate, &raw ) ) {
            MKT_THROW_RUNTIME_ERROR( "Animation source could not be sampled against the selected skeleton." );
        }
        raw.name = description.mName.empty() ? names[description.mClipIndex] : description.mName.c_str();
        ozz::animation::offline::AnimationBuilder builder{};
        auto runtime{ builder( raw ) };
        if ( !runtime ) {
            MKT_THROW_RUNTIME_ERROR( "Could not build the runtime animation." );
        }
        const auto &take{ *scene->mAnimations[description.mClipIndex] };
        return core::Ref<Animation>::New( eastl::move( runtime ), description, skeleton.GetSignature(), take.mNumChannels,
            ReadMorphCurves( *scene, take, description.mStartTime, description.mEndTime ) );
    }

    AssimpImporter::AssimpImporter( renderer::rhi::IGpuDevice* device )
        : ModelImporter{ device } {
    }

    auto AssimpImporter::Import( const ModelLoadDescription& description, ImportedModel& out ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !description.mFile ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp import requires a source file." );
        }

        const filesystem::Path path{ description.mFile->GetPath() };
        // Parser lifetime is scoped to this call; exceptions cannot strand a
        // busy pool slot and parallel imports never share mutable Assimp state.
        const AssetDependencyResolver dependencies{ path };
        Assimp::Importer parser{};
        parser.SetIOHandler( new ProjectLocalModelIO{ dependencies } );

        // Both leave the normals of the file alone.
        const auto& normals{ description.mImportConfig.mMissingNormals };
        const auto normalStep{ normals.mMode == NormalMode::eHard ? aiProcess_GenNormals : aiProcess_GenSmoothNormals };
        parser.SetPropertyFloat( AI_CONFIG_PP_GSN_MAX_SMOOTHING_ANGLE, normals.mMode == NormalMode::eByAngle ? normals.mAngle : 175.0f );
        const auto* scene{ parser.ReadFile( path.GetAbsolute().c_str(),
            aiProcess_Triangulate | normalStep | aiProcess_FlipUVs | aiProcess_PopulateArmatureData ) };

        if ( !scene || !scene->mRootNode || ( scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE ) ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "Assimp '{}' failed: {}", path.GetC_Str(), parser.GetErrorString() ).c_str() );
        }

        ModelDataDescription result{};
        result.mName = scene->mName.length ? scene->mName.C_Str() : description.mFile->GetName().data();
        AssimpAnimationImporter animationImporter{ *scene };
        const auto joints{ animationImporter.GetJointCount() };

        if ( joints != 0 && animation::SkinningBuilder::CanBuild( path, joints ) ) {
            auto skinning{ animation::SkinningBuilder{}
                .SetPath( path )
                .SetImporter( animationImporter )
                // Changes whenever the same file gives another skeleton or other clips.
                .SetSourceFingerprint( 0x415353494d503033ull )
                .SetImportAnimations( scene->HasAnimations() )
                .Build() };

            if ( skinning && skinning->mSkeleton ) {
                result.mSkeleton = eastl::move( skinning->mSkeleton );
                result.mAnimations = eastl::move( skinning->mAnimations );
            }
            else {
                // The meshes are still worth having. They stay in the pose of the file.
                MKT_CORE_LOGGER_ERROR( "The skeleton of '{}' could not be imported. The model is loaded without its animation.", path.GetC_Str() );
            }
        }

        for ( core::u32 index{}; index < scene->mNumAnimations; ++index ) {
            const auto names{ animationImporter.GetAnimationNames() };
            const auto clip{ result.mAnimations.find( names[index].c_str() ) };

            if ( clip != result.mAnimations.end() && clip->second ) {
                clip->second->SetCurves( ReadMorphCurves( *scene, *scene->mAnimations[index] ) );
            }
        }

        ankerl::unordered_dense::map<const aiTexture*, filesystem::Path> embedded{};

        for ( core::u32 index{}; index < scene->mNumMaterials; ++index ) {
            auto material{ ImportMaterial( *scene->mMaterials[index] ) };

            if ( description.mExtractTextures ) {
                Textures( *scene, *scene->mMaterials[index], path, dependencies, material, embedded );
            }

            result.mMaterials.push_back( eastl::move( material ) );
        }

        const core::u32 defaultMaterial{ static_cast<core::u32>( result.mMaterials.size() ) };
        // OpenPBR's defaults: a grey, non-emissive dielectric.
        result.mMaterials.push_back( material::SurfaceMaterialDescription{} );
        const auto jointIndex{ [&]( const aiNode* node ) -> core::u32 {
            const auto* joint{ result.mSkeleton->FindJoint( animationImporter.GetNodeName( node ) ) };

            if ( !joint ) {
                MKT_THROW_RUNTIME_ERROR( "Assimp mesh references a joint absent from the runtime skeleton." );
            }

            return static_cast<core::u32>( joint->GetID() );
        } };
        core::i32 nodeIndex{};
        const auto visit{ [&]( auto&& self, const aiNode* node, const core::float4x4& parent ) -> void {
            const core::float4x4 global{ parent * Matrix( node->mTransformation ) };
            const core::i32 sourceIndex{ nodeIndex++ };

            for ( core::u32 instance{}; instance < node->mNumMeshes; ++instance ) {
                if ( node->mMeshes[instance] >= scene->mNumMeshes ) {
                    MKT_THROW_RUNTIME_ERROR( "Assimp mesh index is out of range." );
                }

                const auto& source{ *scene->mMeshes[node->mMeshes[instance]] };

                if ( !source.HasPositions() ) {
                    continue;
                }

                MeshNodeDescription mesh{};
                mesh.mName = source.mName.length ? source.mName.C_Str() : node->mName.C_Str();
                mesh.mSourceNodeIndex = sourceIndex;
                mesh.mTransform = global;
                mesh.MaterialIndex = source.mMaterialIndex < scene->mNumMaterials ? source.mMaterialIndex : defaultMaterial;
                mesh.mVertices.resize( source.mNumVertices );
                mesh.mMorphTargets = ReadMorphTargets( source );

                for ( core::u32 index{}; index < source.mNumVertices; ++index ) {
                    auto& vertex{ mesh.mVertices[index] };
                    const auto& position{ source.mVertices[index] };
                    vertex.mPosition = { position.x, position.y, position.z };

                    if ( source.HasNormals() ) {
                        const auto& normal{ source.mNormals[index] };
                        vertex.mNormals = { normal.x, normal.y, normal.z };
                    }

                    if ( source.HasVertexColors( 0 ) ) {
                        const auto& color{ source.mColors[0][index] };
                        vertex.mColors = { color.r, color.g, color.b, color.a };
                    }

                    if ( source.HasTextureCoords( 0 ) ) {
                        vertex.mUv0 = { source.mTextureCoords[0][index].x, source.mTextureCoords[0][index].y };
                    }

                    if ( source.HasTextureCoords( 1 ) ) {
                        vertex.mUv1 = { source.mTextureCoords[1][index].x, source.mTextureCoords[1][index].y };
                    }
                }

                for ( core::u32 faceIndex{}; faceIndex < source.mNumFaces; ++faceIndex ) {
                    const auto& face{ source.mFaces[faceIndex] };

                    if ( face.mNumIndices != 3 ) {
                        continue;
                    }

                    for ( core::u32 corner{}; corner < 3; ++corner ) {
                        if ( face.mIndices[corner] >= source.mNumVertices ) {
                            MKT_THROW_RUNTIME_ERROR( "Assimp vertex index is out of range." );
                        }

                        mesh.mIndices.push_back( face.mIndices[corner] );
                    }
                }

                if ( mesh.mIndices.empty() ) {
                    continue;
                }

                // A mesh that stands still has no joint.
                if ( result.mSkeleton && ( source.HasBones() || result.mSkeleton->FindJoint( animationImporter.GetNodeName( node ) ) ) ) {
                    auto& binding{ mesh.mSkinBinding };
                    binding.mIsRigidAttachment = !source.HasBones();
                    InitializeSkinningSpace( mesh.mTransform, binding );

                    if ( source.HasBones() ) {
                        for ( core::u32 boneIndex{}; boneIndex < source.mNumBones; ++boneIndex ) {
                            const auto& bone{ *source.mBones[boneIndex] };
                            const auto* boneNode{ bone.mNode ? bone.mNode : animationImporter.FindNode( bone.mName.C_Str() ) };
                            // Assimp offsets map mesh-local vertices to bone-local.
                            // Ozz evaluates model-space joints; remove the mesh
                            // transform in the palette so unit scales apply once.
                            const core::float4x4 inverseBind{ Matrix( bone.mOffsetMatrix ) };
                            binding.mJoints.push_back( { jointIndex( boneNode ), inverseBind } );

                            for ( core::u32 weightIndex{}; weightIndex < bone.mNumWeights; ++weightIndex ) {
                                const auto& weight{ bone.mWeights[weightIndex] };

                                if ( weight.mVertexId >= mesh.mVertices.size() ) {
                                    MKT_THROW_RUNTIME_ERROR( "Assimp bone vertex index is out of range." );
                                }

                                AddWeight( mesh.mVertices[weight.mVertexId], boneIndex, weight.mWeight );
                            }
                        }

                        for ( auto& vertex: mesh.mVertices ) {
                            NormalizeSkinWeights( vertex.mJoints0, vertex.mWeights0, vertex.mJoints1, vertex.mWeights1, binding.mJoints.size() );
                        }
                    }
                    else {
                        binding.mJoints.push_back( { jointIndex( node ), core::float4x4{ 1.0f } } );

                        for ( auto& vertex: mesh.mVertices ) {
                            vertex.mJoints0 = vertex.mJoints1 = core::uint4{};
                            vertex.mWeights0 = { 1, 0, 0, 0 };
                            vertex.mWeights1 = core::float4{};
                        }
                    }
                }

                result.mMeshNodes.push_back( eastl::move( mesh ) );
            }

            for ( core::u32 child{}; child < node->mNumChildren; ++child ) {
                self( self, node->mChildren[child], global );
            }
        } };
        visit( visit, scene->mRootNode, core::float4x4{ 1.0f } );

        if ( result.mMeshNodes.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "Assimp model contains no triangle meshes." );
        }
        // Publish only a complete import; callers never see partially loaded data.
        out = ImportedModel{ .mData = eastl::move( result ) };
    }
}// namespace mikoto::asset
