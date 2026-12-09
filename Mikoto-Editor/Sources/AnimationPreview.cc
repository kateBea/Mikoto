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
#include <cctype>
#include <string>
#include <vector>

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton_utils.h>
#include <ozz/base/maths/soa_transform.h>

#include <Application/AnimationPreview.hh>
#include <Assets/AnimationFactory.hh>
#include <Core/Exception.hh>

namespace mikoto::editor {

    static constexpr core::f32 kThumbnailPoseRatio{ .35f };
    static constexpr core::f32 kPreviewSampleRate{ 30.0f };
    static constexpr core::f32 kPreviewPoseDuration{ 1.0f };
    static constexpr int kFingerSegmentCount{ 3 };

    auto GetAnimationPreviewModelPath() -> filesystem::Path {
        filesystem::Path path{ "Resources/Prefabs/xbot_multiple_animations/scene.gltf" };
        if ( !path.IsFile() ) {
            path = filesystem::Path{ "Mikoto/Resources/Resources/Prefabs/xbot_multiple_animations/scene.gltf" };
        }
        return path;
    }

    auto IsAnimationPreviewSource( const filesystem::Path &path ) -> bool {
        const auto &extension{ path.GetNormalizedExtension() };
        if ( extension != "fbx" && extension != "gltf" && extension != "glb" && extension != "bvh" ) {
            return false;
        }
        Assimp::Importer parser{};
        const auto *scene{ parser.ReadFile( path.GetAbsolute().c_str(), 0 ) };
        return scene && scene->HasAnimations() && !scene->HasMeshes();
    }

    static auto GetPreviewBoneName( eastl::string_view value ) -> std::string {
        std::string name{ value.data(), value.size() };
        if ( const auto suffix{ name.rfind( "__node_" ) }; suffix != std::string::npos ) {
            name.resize( suffix );
        }
        // Sketchfab's Xbot export appends a node index after each Mixamo name.
        if ( name.starts_with( "mixamorig:" ) ) {
            name.erase( 0, std::string_view{ "mixamorig:" }.size() );
            if ( const auto suffix{ name.rfind( '_' ) }; suffix != std::string::npos ) {
                name.resize( suffix );
            }
        }
        if ( name.starts_with( "B-" ) ) {
            name.erase( 0, 2 );
        }
        std::string key{};
        for ( const unsigned char character: name ) {
            if ( std::isalnum( character ) ) {
                key.push_back( static_cast<char>( std::tolower( character ) ) );
            }
        }
        // Human Melee's B-* rig and Mixamo identify the same humanoid joints
        // differently. Keep this editor preview map separate from strict import binding.
        static constexpr std::array aliases{
            std::pair{ "chest", "spine2" },
            std::pair{ "shoulderl", "leftshoulder" },
            std::pair{ "shoulderr", "rightshoulder" },
            std::pair{ "upperarml", "leftarm" },
            std::pair{ "upperarmr", "rightarm" },
            std::pair{ "forearml", "leftforearm" },
            std::pair{ "forearmr", "rightforearm" },
            std::pair{ "handl", "lefthand" },
            std::pair{ "handr", "righthand" },
            std::pair{ "thighl", "leftupleg" },
            std::pair{ "thighr", "rightupleg" },
            std::pair{ "shinl", "leftleg" },
            std::pair{ "shinr", "rightleg" },
            std::pair{ "footl", "leftfoot" },
            std::pair{ "footr", "rightfoot" },
            std::pair{ "toel", "lefttoebase" },
            std::pair{ "toer", "righttoebase" },
        };
        for ( const auto &[source, target]: aliases ) {
            if ( key == source ) {
                return target;
            }
        }
        static constexpr std::array fingers{ "thumb", "indexfinger", "middlefinger", "ringfinger", "pinky" };
        static constexpr std::array mixamo{ "thumb", "index", "middle", "ring", "pinky" };
        for ( core::usize finger{}; finger < fingers.size(); ++finger ) {
            for ( int joint{ 1 }; joint <= kFingerSegmentCount; ++joint ) {
                for ( const char side: { 'l', 'r' } ) {
                    if ( key == std::string{ fingers[finger] } + "0" + std::to_string( joint ) + side ) {
                        return std::string{ side == 'l' ? "left" : "right" } + "hand" + mixamo[finger] + std::to_string( joint );
                    }
                }
            }
        }
        return key;
    }

    static auto GetSourcePreviewSkeleton( const aiScene &scene ) -> ozz::unique_ptr<ozz::animation::Skeleton> {
        ozz::animation::offline::RawSkeleton raw{};
        raw.roots.resize( 1 );
        core::u32 nodeIndex{};
        const auto visit{ [&]( auto &&self, const aiNode &node, auto &joint ) -> void {
            joint.name = string::Format( "{}__node_{}", node.mName.C_Str(), nodeIndex++ ).c_str();
            aiVector3D scale{};
            aiVector3D translation{};
            aiQuaternion rotation{};
            node.mTransformation.Decompose( scale, rotation, translation );
            joint.transform.translation = { translation.x, translation.y, translation.z };
            joint.transform.rotation = { rotation.x, rotation.y, rotation.z, rotation.w };
            joint.transform.scale = { scale.x, scale.y, scale.z };
            joint.children.resize( node.mNumChildren );
            for ( core::u32 child{}; child < node.mNumChildren; ++child ) {
                self( self, *node.mChildren[child], joint.children[child] );
            }
        } };
        visit( visit, *scene.mRootNode, raw.roots[0] );
        return ozz::animation::offline::SkeletonBuilder{}( raw );
    }

    static auto GetPreviewMatrix( const ozz::math::Float4x4 &source ) -> core::float4x4 {
        core::float4x4 matrix{};
        for ( int column{}; column < 4; ++column ) {
            ozz::math::StorePtrU( source.cols[column], &matrix[column][0] );
        }
        return matrix;
    }

    static auto GetPreviewRotation( const core::float4x4 &matrix ) -> glm::quat {
        core::float3 scale{};
        core::float3 translation{};
        core::float3 skew{};
        core::float4 perspective{};
        glm::quat rotation{};
        if ( !glm::decompose( matrix, scale, rotation, translation, skew, perspective ) ) {
            MKT_THROW_RUNTIME_ERROR( "Animation preview contains a singular joint transform." );
        }
        return glm::normalize( rotation );
    }

    auto GetAnimationPreview( const filesystem::Path &source, const animation::Skeleton &target,
        core::Ref<asset::Animation> animation ) -> core::Ref<asset::Animation> {
        if ( animation && animation->IsCompatible( target ) ) {
            return animation;
        }
        auto description{ animation ? animation->GetImportDescription() : asset::AnimationImportDescription{} };
        description.mSource = animation ? description.mSource : source;
        const auto modelPath{ animation ? description.mSkeletonModel : description.mSource };
        Assimp::Importer parser{};
        const auto *scene{ parser.ReadFile( modelPath.GetAbsolute().c_str(), 0 ) };
        if ( !scene || ( !animation && description.mClipIndex >= scene->mNumAnimations ) ) {
            MKT_THROW_RUNTIME_ERROR( "The animation source or skeleton is unavailable for its Xbot preview." );
        }
        animation::Skeleton sourceSkeleton{ GetSourcePreviewSkeleton( *scene ) };
        core::Ref<asset::Animation> sampled{ animation };
        if ( animation ) {
            // Use saved keys, not a possibly edited source FBX. Reading the
            // skeleton does not import its meshes or allocate GPU geometry.
            if ( !animation->IsCompatible( sourceSkeleton ) ) {
                MKT_THROW_RUNTIME_ERROR( "The preview model no longer matches the saved animation skeleton. Reimport using its matching skeleton." );
            }
        }
        else {
            const auto &take{ *scene->mAnimations[description.mClipIndex] };
            const core::f32 duration{ static_cast<core::f32>( take.mDuration / ( take.mTicksPerSecond > 0 ? take.mTicksPerSecond : 25.0 ) ) };
            const core::f32 sample{ duration * kThumbnailPoseRatio };
            description.mStartTime = sample;
            description.mEndTime = glm::min( duration, sample + 1.0f / kPreviewSampleRate );
            description.mSampleRate = kPreviewSampleRate;
            // Bake only the interval containing the thumbnail pose, rather than
            // resampling a full clip or retaining a source render model.
            sampled = asset::AnimationFactory::Import( description, sourceSkeleton );
        }
        const auto &from{ *sourceSkeleton.GetOzzSkeleton() };
        const auto &to{ *target.GetOzzSkeleton() };
        ozz::animation::SamplingJob::Context context{ from.num_joints() };
        std::vector<ozz::math::SoaTransform> locals( from.num_soa_joints() );
        ozz::animation::SamplingJob sampling{};
        sampling.animation = sampled->GetResource()->GetOzzAnimation();
        sampling.context = &context;
        sampling.ratio = animation ? kThumbnailPoseRatio : 0.0f;
        sampling.output = ozz::make_span( locals );
        if ( !sampling.Run() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot sample the animation preview pose." );
        }
        std::vector<ozz::math::Float4x4> posed( from.num_joints() );
        ozz::animation::LocalToModelJob model{};
        model.skeleton = &from;
        model.input = ozz::make_span( locals );
        model.output = ozz::make_span( posed );
        if ( !model.Run() ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot evaluate the animation preview pose." );
        }
        const auto sourceRest{ ozz::animation::GetRestPoseModelSpace( from ) };
        const auto targetRest{ ozz::animation::GetRestPoseModelSpace( to ) };
        ankerl::unordered_dense::map<std::string, int> sourceBones{};
        for ( int joint{}; joint < from.num_joints(); ++joint ) {
            const auto key{ GetPreviewBoneName( from.joint_names()[joint] ) };
            if ( const auto [entry, inserted]{ sourceBones.emplace( key, joint ) }; !inserted ) {
                entry->second = -1;
            }
        }
        std::vector<int> mapping( to.num_joints(), -1 );
        int targetHips{ -1 };
        int sourceHips{ -1 };
        for ( int joint{}; joint < to.num_joints(); ++joint ) {
            const auto key{ GetPreviewBoneName( to.joint_names()[joint] ) };
            if ( const auto found{ sourceBones.find( key ) }; found != sourceBones.end() ) {
                mapping[joint] = found->second;
                if ( key == "hips" ) {
                    targetHips = joint;
                    sourceHips = found->second;
                }
            }
        }
        
        // TODO: Allow a matching source model or a user-selected preview model
        // for non-humanoid clips. Xbot's mapping assumes humanoid joints; this
        // limitation is editor-only. Runtime import/playback supports other rigs.
        if ( sourceHips < 0 || targetHips < 0 ) {
            MKT_THROW_RUNTIME_ERROR( "Xbot previews require a recognized humanoid hip joint." );
        }
        
        // Rest-space delta retargeting, following the model-space approach in
        // https://wickedengine.net/category/devblog/2022/09/23/animation-retargeting/index.html
        // Only rotations are transferred: target rest translations/scales retain
        // Xbot's proportions. Unmapped helper bones keep their local rest pose.
        // Sampling/model conversion: https://guillaumeblanc.github.io/ozz-animation/documentation/animation_runtime/
        const auto alignment{ GetPreviewRotation( GetPreviewMatrix( targetRest[targetHips] ) ) *
                              glm::inverse( GetPreviewRotation( GetPreviewMatrix( sourceRest[sourceHips] ) ) ) };
        std::vector<glm::quat> targetRotations( to.num_joints() );
        ozz::animation::offline::RawAnimation preview{};
        preview.name = sampled->GetResource()->GetName().c_str();
        preview.duration = kPreviewPoseDuration;
        preview.tracks.resize( to.num_joints() );
        for ( int joint{}; joint < to.num_joints(); ++joint ) {
            const auto rest{ ozz::animation::GetJointRestPoseLocalSpace( to, joint ) };
            const auto parent{ to.joint_parents()[joint] };
            const auto parentRotation{ parent < 0 ? glm::quat{ 1, 0, 0, 0 } : targetRotations[parent] };
            glm::quat rotation{ rest.rotation.w, rest.rotation.x, rest.rotation.y, rest.rotation.z };
            if ( const auto mapped{ mapping[joint] }; mapped >= 0 ) {
                const auto delta{ GetPreviewRotation( GetPreviewMatrix( posed[mapped] ) ) *
                                  glm::inverse( GetPreviewRotation( GetPreviewMatrix( sourceRest[mapped] ) ) ) };
                const auto desired{ alignment * delta * glm::inverse( alignment ) * GetPreviewRotation( GetPreviewMatrix( targetRest[joint] ) ) };
                rotation = glm::normalize( glm::inverse( parentRotation ) * desired );
            }
            targetRotations[joint] = parentRotation * rotation;
            auto &track{ preview.tracks[joint] };
            track.translations.push_back( { 0, rest.translation } );
            track.rotations.push_back( { 0, { rotation.x, rotation.y, rotation.z, rotation.w } } );
            track.scales.push_back( { 0, rest.scale } );
        }
        auto runtime{ ozz::animation::offline::AnimationBuilder{}( preview ) };
        if ( !runtime ) {
            MKT_THROW_RUNTIME_ERROR( "Cannot build the Xbot thumbnail pose." );
        }
        return core::Ref<asset::Animation>::New( eastl::move( runtime ), description, target.GetSignature(), sampled->GetChannelCount() );
    }
}
