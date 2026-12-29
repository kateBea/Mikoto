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


#include <string>

#include <EASTL/algorithm.h>

#include <Application/FractureRecipe.hh>

#include <Core/YamlParser.hh>

#include <Logging/Logger.hh>

namespace mikoto::editor {

    static auto Emit( yaml::Emitter &emitter, const char *key, const core::float3 &value ) -> void {
        emitter << yaml::kKey << key << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << value.x << value.y << value.z << yaml::kEndSequence;
    }

    static auto Read( const yaml::Node &node, const char *key, core::float3 &value ) -> void {
        if ( const auto list{ node[key] }; list && list.IsSequence() && list.size() == 3 ) {
            value = { list[0].as<core::f32>(), list[1].as<core::f32>(), list[2].as<core::f32>() };
        }
    }

    template<typename Value>
    static auto Read( const yaml::Node &node, const char *key, Value &value ) -> void {
        if ( node[key] ) {
            value = node[key].as<Value>();
        }
    }

    auto FractureRecipe::ToText() const -> eastl::string {
        yaml::Emitter emitter{};
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "ByPart" << yaml::kValue << mIsByPart;
        emitter << yaml::kKey << "Thickness" << yaml::kValue << mThickness;
        emitter << yaml::kKey << "Seed" << yaml::kValue << mSeed;
        emitter << yaml::kKey << "Roughness" << yaml::kValue << mRoughness;
        emitter << yaml::kKey << "RoughnessSize" << yaml::kValue << mRoughnessSize;
        emitter << yaml::kKey << "InsideScale" << yaml::kValue << mInsideScale;
        emitter << yaml::kKey << "MergeBelow" << yaml::kValue << mMergeBelow;
        emitter << yaml::kKey << "MostHulls" << yaml::kValue << mMostHulls;
        emitter << yaml::kKey << "Cuts" << yaml::kValue << yaml::kBeginSequence;

        for ( const auto &cut: mCuts ) {
            emitter << yaml::kBeginMap;
            emitter << yaml::kKey << "Pattern" << yaml::kValue << static_cast<core::u32>( cut.mPattern );
            emitter << yaml::kKey << "Pieces" << yaml::kValue << cut.mPieces;
            emitter << yaml::kKey << "Clusters" << yaml::kValue << cut.mClusters;
            emitter << yaml::kKey << "Radius" << yaml::kValue << cut.mRadius;
            Emit( emitter, "Stretch", cut.mStretch );
            Emit( emitter, "Point", cut.mPoint );
            Emit( emitter, "End", cut.mEnd );
            Emit( emitter, "Normal", cut.mNormal );
            emitter << yaml::kKey << "Rings" << yaml::kValue << cut.mRings;
            emitter << yaml::kKey << "Spokes" << yaml::kValue << cut.mSpokes;
            Emit( emitter, "Slices", core::float3{ cut.mSlices } );
            Emit( emitter, "Brick", cut.mBrick );
            emitter << yaml::kKey << "Unevenness" << yaml::kValue << cut.mUnevenness;
            emitter << yaml::kKey << "Picture" << yaml::kValue << cut.mPicture.GetC_Str();
            emitter << yaml::kKey << "PictureSize" << yaml::kValue << cut.mPictureSize;
            emitter << yaml::kKey << "Smallest" << yaml::kValue << cut.mSmallest;
            Emit( emitter, "Center", cut.mCenter );
            emitter << yaml::kKey << "Reach" << yaml::kValue << cut.mReach;
            emitter << yaml::kEndMap;
        }

        emitter << yaml::kEndSequence << yaml::kEndMap;
        return emitter.c_str();
    }

    auto FractureRecipe::FromText( const eastl::string &text ) -> FractureRecipe {
        FractureRecipe recipe{};

        try {
            const auto node{ core::YamlParser::Parse( text.c_str() ) };

            if ( !node.IsMap() ) {
                return recipe;
            }

            Read( node, "ByPart", recipe.mIsByPart );
            Read( node, "Thickness", recipe.mThickness );
            Read( node, "Seed", recipe.mSeed );
            Read( node, "Roughness", recipe.mRoughness );
            Read( node, "RoughnessSize", recipe.mRoughnessSize );
            Read( node, "InsideScale", recipe.mInsideScale );
            Read( node, "MergeBelow", recipe.mMergeBelow );
            Read( node, "MostHulls", recipe.mMostHulls );
            recipe.mCuts.clear();

            for ( const auto &entry: node["Cuts"] ) {
                auto &cut{ recipe.mCuts.emplace_back() };
                core::float3 slices{ cut.mSlices };
                core::u32 pattern{};
                std::string picture{};
                Read( entry, "Pattern", pattern );
                Read( entry, "Pieces", cut.mPieces );
                Read( entry, "Clusters", cut.mClusters );
                Read( entry, "Radius", cut.mRadius );
                Read( entry, "Stretch", cut.mStretch );
                Read( entry, "Point", cut.mPoint );
                Read( entry, "End", cut.mEnd );
                Read( entry, "Normal", cut.mNormal );
                Read( entry, "Rings", cut.mRings );
                Read( entry, "Spokes", cut.mSpokes );
                Read( entry, "Slices", slices );
                Read( entry, "Brick", cut.mBrick );
                Read( entry, "Unevenness", cut.mUnevenness );
                Read( entry, "Picture", picture );
                Read( entry, "PictureSize", cut.mPictureSize );
                Read( entry, "Smallest", cut.mSmallest );
                Read( entry, "Center", cut.mCenter );
                Read( entry, "Reach", cut.mReach );
                cut.mPattern = static_cast<FracturePattern>( eastl::min( pattern, static_cast<core::u32>( FracturePattern::eCount ) - 1 ) );
                cut.mSlices = core::uint3{ glm::max( slices, core::float3{ 0.0f } ) };
                cut.mPicture = filesystem::Path{ picture.c_str() };
            }
        } catch ( const yaml::Exception &error ) {
            MKT_CORE_LOGGER_WARN( "How these pieces were cut can't be read: {}", error.what() );
        }

        return recipe;
    }
}// namespace mikoto::editor
