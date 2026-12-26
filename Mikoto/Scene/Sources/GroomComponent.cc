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

#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <yaml-cpp/yaml.h>

#include <Assets/AssetModel.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/MeshRenderData.hh>

#include <Threading/TaskService.hh>

#include <Scene/Components/GroomComponent.hh>
#include <Scene/Components/RenderingComponents.hh>

namespace mikoto::scene {
    using namespace core;

    // Limits the inspector and scene files keep values within.
    static constexpr f32 kMinimumCapRadius{ 0.01f };
    static constexpr u32 kMaximumIterations{ 16 };

    auto GroomComponent::ChangeShape() -> void {
        ++mShapeRevision;
        BumpRevision();
    }

    auto GroomComponent::SetSource( GroomSource source ) -> void {
        if ( source != mSource && source < GroomSource::eCount ) {
            mSource = source;
            ChangeShape();
        }
    }

    auto GroomComponent::SetShape( const asset::GroomShape &shape ) -> void {
        if ( !( shape == mShape ) ) {
            mShape = shape;
            mShape.mPointsPerStrand = glm::clamp( mShape.mPointsPerStrand, asset::kGroomMinimumPoints, asset::kGroomMaximumPoints );
            mShape.mStrandCount = glm::clamp( mShape.mStrandCount, 1u, asset::kGroomMaximumStrands );
            mShape.mClumpCount = glm::clamp( mShape.mClumpCount, 1u, mShape.mStrandCount );
            ChangeShape();
        }
    }

    auto GroomComponent::SetCapRadius( f32 radius ) -> void {
        radius = glm::max( radius, kMinimumCapRadius );

        if ( radius != mCapRadius ) {
            mCapRadius = radius;
            ChangeShape();
        }
    }

    auto GroomComponent::SetFile( const filesystem::Path &file ) -> void {
        if ( file.GetPath() != mFile.GetPath() ) {
            mFile = file;
            ChangeShape();
        }
    }

    auto GroomComponent::SetFittedToHead( bool fitted ) -> void {
        if ( fitted != mFitToHead ) {
            mFitToHead = fitted;
            ChangeShape();
        }
    }

    auto GroomComponent::SetAppearance( const GroomAppearance &appearance ) -> void {
        if ( !( appearance == mAppearance ) ) {
            mAppearance = appearance;
            BumpRevision();
        }
    }

    auto GroomComponent::SetMaterial( const filesystem::Path &material ) -> void {
        if ( material.GetPath() != mMaterial.GetPath() ) {
            mMaterial = material;
            BumpRevision();
        }
    }

    auto GroomComponent::SetSimulation( const GroomSimulation &simulation ) -> void {
        if ( !( simulation == mSimulation ) ) {
            mSimulation = simulation;
            mSimulation.mIterations = glm::clamp( mSimulation.mIterations, 1u, kMaximumIterations );
            BumpRevision();
        }
    }

    auto GroomComponent::SetLod( const GroomLod &lod ) -> void {
        if ( !( lod == mLod ) ) {
            mLod = lod;
            BumpRevision();
        }
    }

    // Area-weighted vertex normals of an indexed mesh.
    static auto ComputeNormals( eastl::span<const float3> positions, eastl::span<const u32> indices ) -> eastl::vector<float3> {
        eastl::vector<float3> normals( positions.size(), float3{} );

        for ( usize index{}; index + 2 < indices.size(); index += 3 ) {
            const auto a{ indices[index] }, b{ indices[index + 1] }, c{ indices[index + 2] };
            const auto normal{ glm::cross( positions[b] - positions[a], positions[c] - positions[a] ) };
            normals[a] += normal;
            normals[b] += normal;
            normals[c] += normal;
        }

        for ( auto &normal: normals ) {
            normal = glm::dot( normal, normal ) > 0.0f ? glm::normalize( normal ) : float3{ 0.0f, 1.0f, 0.0f };
        }

        return normals;
    }

    auto GroomComponent::SetCards( const GroomCardSettings &cards ) -> void {
        if ( !( cards == mCards ) ) {
            mCards = cards;
            BumpRevision();
        }
    }

    auto GroomStrands::FollowCards( const GroomCardSettings &settings ) -> void {
        if ( mJob && mJob->mIsDone ) {
            mCards = mJob->mCards;
            mJob = nullptr;
        }

        if ( !settings.mEnabled || !mGroom || !mGroom->IsValid() || mGroom->mPointsPerStrand < 2 ) {
            mCards = nullptr;
            mCardsGroom = nullptr;
            return;
        }

        // One at a time: a slider that is dragged asks for many.
        if ( mJob || ( mCardsGroom == mGroom && mCardsShape == settings.mShape ) ) {
            return;
        }

        if ( mCardsGroom != mGroom ) {
            mCards = nullptr;
        }

        mCardsGroom = mGroom;
        mCardsShape = settings.mShape;
        mJob = eastl::make_shared<CardsJob>();
        threading::TaskService::Get()->ExecuteWorkerTask( [job = mJob, groom = mGroom, shape = settings.mShape]() {
            job->mCards = eastl::make_shared<asset::GroomCards>( *groom, shape );
            job->mIsDone = true;
        } );
    }

    auto GroomStrands::Follow( const GroomComponent &component, const MeshComponent *mesh ) -> void {
        FollowCards( component.GetCards() );

        if ( mBuiltRevision == component.GetShapeRevision() ) {
            return;
        }

        mBuiltRevision = component.GetShapeRevision();
        mGroom = nullptr;

        try {
            switch ( component.GetSource() ) {
                case GroomSource::eHairCap:
                    mGroom = eastl::make_shared<asset::Groom>( asset::GenerateHairCap( component.GetShape(), component.GetCapRadius() ) );
                    break;

                case GroomSource::eFur: {
                    const auto *node{ mesh ? mesh->GetMesh() : nullptr };
                    const auto renderData{ node ? node->GetRenderData() : renderer::MeshRenderDataHandle{} };

                    // A model still streaming in is not an error: build once it is resident.
                    if ( !node || !renderData ) {
                        mBuiltRevision = 0;
                        break;
                    }

                    const auto &vertices{ node->GetCollisionVertices() };
                    const eastl::span<const float3> positions{ vertices.data(), vertices.size() };
                    const auto indices{ renderData->GetIndices() };
                    const auto normals{ ComputeNormals( positions, indices ) };
                    mGroom = eastl::make_shared<asset::Groom>( asset::GenerateFur( component.GetShape(), positions, { normals.data(), normals.size() }, indices ) );
                    break;
                }

                case GroomSource::eFile: {
                    // No file chosen yet is not an error: the inspector asks for one.
                    if ( component.GetFile().IsEmpty() ) {
                        break;
                    }

                    auto groom{ eastl::make_shared<asset::Groom>( asset::ReadGroom( component.GetFile() ) ) };

                    if ( component.IsFittedToHead() ) {
                        asset::FitToHead( *groom, component.GetCapRadius() );
                    }

                    mGroom = eastl::move( groom );
                    break;
                }

                default:
                    break;
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Groom could not be built: {}", error.what() );
            mGroom = nullptr;
        }
    }

    // =================================================
    // Serialization
    // =================================================

    static auto EmitFloat3( YAML::Emitter &out, const float3 &value ) -> void {
        out << YAML::Flow << YAML::BeginSeq << value.x << value.y << value.z << YAML::EndSeq;
    }

    static auto ReadFloat3( const YAML::Node &node, const float3 &fallback ) -> float3 {
        return node && node.IsSequence() && node.size() == 3 ? float3{ node[0].as<f32>(), node[1].as<f32>(), node[2].as<f32>() } : fallback;
    }

    auto GroomComponent::Serialize( YAML::Emitter &out ) const -> void {
        out << YAML::BeginMap;
        out << YAML::Key << "Source" << YAML::Value << static_cast<i32>( mSource );
        out << YAML::Key << "GroomPath" << YAML::Value << mFile.GetC_Str();
        out << YAML::Key << "CapRadius" << YAML::Value << mCapRadius;
        out << YAML::Key << "FitToHead" << YAML::Value << mFitToHead;
        out << YAML::Key << "MaterialPath" << YAML::Value << mMaterial.GetC_Str();

        out << YAML::Key << "Shape" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Strands" << YAML::Value << mShape.mStrandCount;
        out << YAML::Key << "Points" << YAML::Value << mShape.mPointsPerStrand;
        out << YAML::Key << "Clumps" << YAML::Value << mShape.mClumpCount;
        out << YAML::Key << "Length" << YAML::Value << mShape.mLength;
        out << YAML::Key << "LengthVariation" << YAML::Value << mShape.mLengthVariation;
        out << YAML::Key << "RootRadius" << YAML::Value << mShape.mRootRadius;
        out << YAML::Key << "TipRadius" << YAML::Value << mShape.mTipRadius;
        out << YAML::Key << "Clumping" << YAML::Value << mShape.mClumping;
        out << YAML::Key << "CurlRadius" << YAML::Value << mShape.mCurlRadius;
        out << YAML::Key << "CurlTurns" << YAML::Value << mShape.mCurlTurns;
        out << YAML::Key << "Droop" << YAML::Value << mShape.mDroop;
        out << YAML::Key << "Frizz" << YAML::Value << mShape.mFrizz;
        out << YAML::Key << "Seed" << YAML::Value << mShape.mSeed;
        out << YAML::EndMap;

        out << YAML::Key << "Appearance" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Eumelanin" << YAML::Value << mAppearance.mEumelanin;
        out << YAML::Key << "Pheomelanin" << YAML::Value << mAppearance.mPheomelanin;
        out << YAML::Key << "UseColor" << YAML::Value << mAppearance.mUseColor;
        out << YAML::Key << "Color" << YAML::Value;
        EmitFloat3( out, mAppearance.mColor );
        out << YAML::Key << "LongitudinalRoughness" << YAML::Value << mAppearance.mLongitudinalRoughness;
        out << YAML::Key << "AzimuthalRoughness" << YAML::Value << mAppearance.mAzimuthalRoughness;
        out << YAML::Key << "CuticleTilt" << YAML::Value << mAppearance.mCuticleTilt;
        out << YAML::Key << "IndexOfRefraction" << YAML::Value << mAppearance.mIndexOfRefraction;
        out << YAML::EndMap;

        out << YAML::Key << "Simulation" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << mSimulation.mEnabled;
        out << YAML::Key << "Damping" << YAML::Value << mSimulation.mDamping;
        out << YAML::Key << "LocalStiffness" << YAML::Value << mSimulation.mLocalStiffness;
        out << YAML::Key << "GlobalStiffness" << YAML::Value << mSimulation.mGlobalStiffness;
        out << YAML::Key << "Gravity" << YAML::Value << mSimulation.mGravity;
        out << YAML::Key << "Wind" << YAML::Value << mSimulation.mWind;
        out << YAML::Key << "Iterations" << YAML::Value << mSimulation.mIterations;
        out << YAML::Key << "CollisionRadius" << YAML::Value << mSimulation.mCollisionRadius;
        out << YAML::EndMap;

        out << YAML::Key << "Lod" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << mLod.mEnabled;
        out << YAML::Key << "StrandPixels" << YAML::Value << mLod.mStrandPixels;
        out << YAML::Key << "MinimumFraction" << YAML::Value << mLod.mMinimumFraction;
        out << YAML::EndMap;

        out << YAML::Key << "Cards" << YAML::Value << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << mCards.mEnabled;
        out << YAML::Key << "ScreenSize" << YAML::Value << mCards.mScreenSize;
        out << YAML::Key << "Count" << YAML::Value << mCards.mShape.mCount;
        out << YAML::Key << "Points" << YAML::Value << mCards.mShape.mPoints;
        out << YAML::Key << "TextureSize" << YAML::Value << mCards.mShape.mTextureSize;
        out << YAML::EndMap;

        out << YAML::EndMap;
    }

    auto GroomComponent::Deserialize( const YAML::Node &node ) -> void {
        if ( !node || !node.IsMap() ) {
            return;
        }

        const auto source{ node["Source"].as<i32>( 0 ) };
        SetSource( source >= 0 && source < static_cast<i32>( GroomSource::eCount ) ? static_cast<GroomSource>( source ) : GroomSource::eHairCap );
        SetFile( filesystem::Path{ node["GroomPath"].as<std::string>( "" ).c_str() } );
        SetCapRadius( node["CapRadius"].as<f32>( mCapRadius ) );
        SetFittedToHead( node["FitToHead"].as<bool>( mFitToHead ) );
        SetMaterial( filesystem::Path{ node["MaterialPath"].as<std::string>( "" ).c_str() } );

        if ( const auto shape{ node["Shape"] } ) {
            asset::GroomShape value{ mShape };
            value.mStrandCount = shape["Strands"].as<u32>( value.mStrandCount );
            value.mPointsPerStrand = shape["Points"].as<u32>( value.mPointsPerStrand );
            value.mClumpCount = shape["Clumps"].as<u32>( value.mClumpCount );
            value.mLength = shape["Length"].as<f32>( value.mLength );
            value.mLengthVariation = shape["LengthVariation"].as<f32>( value.mLengthVariation );
            value.mRootRadius = shape["RootRadius"].as<f32>( value.mRootRadius );
            value.mTipRadius = shape["TipRadius"].as<f32>( value.mTipRadius );
            value.mClumping = shape["Clumping"].as<f32>( value.mClumping );
            value.mCurlRadius = shape["CurlRadius"].as<f32>( value.mCurlRadius );
            value.mCurlTurns = shape["CurlTurns"].as<f32>( value.mCurlTurns );
            value.mDroop = shape["Droop"].as<f32>( value.mDroop );
            value.mFrizz = shape["Frizz"].as<f32>( value.mFrizz );
            value.mSeed = shape["Seed"].as<u32>( value.mSeed );
            SetShape( value );
        }

        if ( const auto appearance{ node["Appearance"] } ) {
            GroomAppearance value{ mAppearance };
            value.mEumelanin = appearance["Eumelanin"].as<f32>( value.mEumelanin );
            value.mPheomelanin = appearance["Pheomelanin"].as<f32>( value.mPheomelanin );
            value.mUseColor = appearance["UseColor"].as<bool>( value.mUseColor );
            value.mColor = ReadFloat3( appearance["Color"], value.mColor );
            value.mLongitudinalRoughness = appearance["LongitudinalRoughness"].as<f32>( value.mLongitudinalRoughness );
            value.mAzimuthalRoughness = appearance["AzimuthalRoughness"].as<f32>( value.mAzimuthalRoughness );
            value.mCuticleTilt = appearance["CuticleTilt"].as<f32>( value.mCuticleTilt );
            value.mIndexOfRefraction = appearance["IndexOfRefraction"].as<f32>( value.mIndexOfRefraction );
            SetAppearance( value );
        }

        if ( const auto simulation{ node["Simulation"] } ) {
            GroomSimulation value{ mSimulation };
            value.mEnabled = simulation["Enabled"].as<bool>( value.mEnabled );
            value.mDamping = simulation["Damping"].as<f32>( value.mDamping );
            value.mLocalStiffness = simulation["LocalStiffness"].as<f32>( value.mLocalStiffness );
            value.mGlobalStiffness = simulation["GlobalStiffness"].as<f32>( value.mGlobalStiffness );
            value.mGravity = simulation["Gravity"].as<f32>( value.mGravity );
            value.mWind = simulation["Wind"].as<f32>( value.mWind );
            value.mIterations = simulation["Iterations"].as<u32>( value.mIterations );
            value.mCollisionRadius = simulation["CollisionRadius"].as<f32>( value.mCollisionRadius );
            SetSimulation( value );
        }

        if ( const auto lod{ node["Lod"] } ) {
            GroomLod value{ mLod };
            value.mEnabled = lod["Enabled"].as<bool>( value.mEnabled );
            value.mStrandPixels = lod["StrandPixels"].as<f32>( value.mStrandPixels );
            value.mMinimumFraction = lod["MinimumFraction"].as<f32>( value.mMinimumFraction );
            SetLod( value );
        }

        if ( const auto cards{ node["Cards"] } ) {
            GroomCardSettings value{ mCards };
            value.mEnabled = cards["Enabled"].as<bool>( value.mEnabled );
            value.mScreenSize = cards["ScreenSize"].as<f32>( value.mScreenSize );
            value.mShape.mCount = cards["Count"].as<u32>( value.mShape.mCount );
            value.mShape.mPoints = cards["Points"].as<u32>( value.mShape.mPoints );
            value.mShape.mTextureSize = cards["TextureSize"].as<u32>( value.mShape.mTextureSize );
            SetCards( value );
        }
    }
}// namespace mikoto::scene
