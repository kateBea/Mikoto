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

#include <cctype>

#include <EASTL/algorithm.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <glm/glm.hpp>

#include <Animation/Humanoid.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr float3 kUp{ 0.0f, 1.0f, 0.0f };
    static constexpr float3 kUsualFacing{ 0.0f, 0.0f, 1.0f };

    // A joint's name in lower case without the program's prefix, the side and the number.
    static constexpr eastl::array<eastl::string_view, 7> kPrefixes{ "mixamorig", "bip", "def", "j", "c", "sec", "armature" };

    static constexpr eastl::array<eastl::string_view, 3> kHips{ "hips", "pelvis", "hip" };
    static constexpr eastl::array<eastl::string_view, 5> kSpine{ "spine", "chest", "upperchest", "torso", "abdomen" };
    static constexpr eastl::array<eastl::string_view, 1> kNeck{ "neck" };
    static constexpr eastl::array<eastl::string_view, 1> kHead{ "head" };
    static constexpr eastl::array<eastl::string_view, 3> kShoulder{ "shoulder", "clavicle", "collarbone" };
    static constexpr eastl::array<eastl::string_view, 3> kUpperArm{ "arm", "upperarm", "uparm" };
    static constexpr eastl::array<eastl::string_view, 4> kLowerArm{ "forearm", "lowerarm", "lowarm", "elbow" };
    static constexpr eastl::array<eastl::string_view, 2> kHand{ "hand", "wrist" };
    static constexpr eastl::array<eastl::string_view, 4> kUpperLeg{ "upleg", "upperleg", "thigh", "hip" };
    static constexpr eastl::array<eastl::string_view, 5> kLowerLeg{ "leg", "lowerleg", "calf", "shin", "knee" };
    static constexpr eastl::array<eastl::string_view, 2> kFoot{ "foot", "ankle" };
    static constexpr eastl::array<eastl::string_view, 4> kToes{ "toe", "toes", "toebase", "ball" };

    struct PlainName {
        eastl::string mPart{};
        eastl::optional<BodySide> mSide{};
    };

    // "mixamorig:LeftForeArm", "lowerarm_l" and "DEF-forearm.L" are all a left forearm.
    static auto GetPlainName( const eastl::string_view label ) -> PlainName {
        PlainName result{};
        eastl::string word{};

        const auto finish{ [&] {
            if ( word == "l" || word == "left" ) {
                result.mSide = BodySide::eLeft;
            }
            else if ( word == "r" || word == "right" ) {
                result.mSide = BodySide::eRight;
            }
            else if ( eastl::find( kPrefixes.begin(), kPrefixes.end(), eastl::string_view{ word } ) == kPrefixes.end() ) {
                result.mPart += word;
            }

            word.clear();
        } };

        for ( usize index{}; index < label.size(); ++index ) {
            const auto letter{ static_cast<unsigned char>( label[index] ) };
            const auto startsWord{ std::isupper( letter ) && index > 0 && std::islower( static_cast<unsigned char>( label[index - 1] ) ) };

            if ( startsWord || !std::isalpha( letter ) ) {
                finish();
            }

            if ( std::isalpha( letter ) ) {
                word.push_back( static_cast<char>( std::tolower( letter ) ) );
            }
        }

        finish();
        return result;
    }

    // The first joint below @p ancestor with one of the names, on @p side if one is given.
    static auto FindPart( const Skeleton &skeleton, const eastl::span<const PlainName> names, const eastl::span<const eastl::string_view> wanted, const i32 ancestor,
        const eastl::optional<BodySide> side = {} ) -> i32 {
        for ( i32 joint{}; joint < skeleton.GetJointCount(); ++joint ) {
            const auto &name{ names[joint] };
            const auto found{ eastl::find( wanted.begin(), wanted.end(), eastl::string_view{ name.mPart } ) != wanted.end() };

            if ( found && name.mSide == side && joint != ancestor && ( ancestor == kInvalidJointID || skeleton.IsBelow( joint, ancestor ) ) ) {
                return joint;
            }
        }

        return kInvalidJointID;
    }

    static auto GetPlainNames( const Skeleton &skeleton ) -> eastl::vector<PlainName> {
        eastl::vector<PlainName> names{};

        for ( i32 joint{}; joint < skeleton.GetJointCount(); ++joint ) {
            names.push_back( GetPlainName( skeleton.GetJointLabel( joint ) ) );
        }

        return names;
    }

    auto Humanoid::FindHead( const Skeleton &skeleton ) -> i32 {
        const auto names{ GetPlainNames( skeleton ) };
        return FindPart( skeleton, names, kHead, kInvalidJointID );
    }

    auto Humanoid::Find( const Skeleton &skeleton ) -> eastl::optional<Humanoid> {
        const auto names{ GetPlainNames( skeleton ) };

        const auto find{ [&]( const eastl::span<const eastl::string_view> wanted, const i32 ancestor, const eastl::optional<BodySide> side = {} ) {
            return FindPart( skeleton, names, wanted, ancestor, side );
        } };

        Humanoid body{};
        body.mHips = find( kHips, kInvalidJointID );

        if ( body.mHips == kInvalidJointID ) {
            return {};
        }

        body.mHead = find( kHead, body.mHips );
        body.mNeck = find( kNeck, body.mHips );

        for ( auto joint{ find( kSpine, body.mHips ) }; joint != kInvalidJointID; joint = find( kSpine, joint ) ) {
            body.mSpine.push_back( joint );
        }

        for ( usize index{}; index < kBodySides; ++index ) {
            const auto side{ static_cast<BodySide>( index ) };

            auto &arm{ body.mArms[index] };
            arm.mShoulder = find( kShoulder, body.mHips, side );
            arm.mUpper = find( kUpperArm, body.mHips, side );
            arm.mLower = find( kLowerArm, arm.mUpper, side );
            arm.mHand = find( kHand, arm.mLower, side );

            auto &leg{ body.mLegs[index] };
            leg.mUpper = find( kUpperLeg, body.mHips, side );
            leg.mLower = find( kLowerLeg, leg.mUpper, side );
            leg.mFoot = find( kFoot, leg.mLower, side );
            leg.mToes = find( kToes, leg.mFoot, side );

            if ( arm.mUpper < 0 || arm.mLower < 0 || arm.mHand < 0 || leg.mUpper < 0 || leg.mLower < 0 || leg.mFoot < 0 ) {
                return {};
            }
        }

        if ( body.mSpine.empty() || body.mHead == kInvalidJointID ) {
            return {};
        }

        return body;
    }

    auto Humanoid::GetFacing( const SkeletonPose &rest ) const -> float3 {
        const auto left{ rest.GetModel( mLegs[static_cast<usize>( BodySide::eLeft )].mUpper ).mPosition };
        const auto right{ rest.GetModel( mLegs[static_cast<usize>( BodySide::eRight )].mUpper ).mPosition };

        // Its left is at +X when it looks along +Z.
        const auto facing{ glm::cross( left - right, kUp ) };
        const auto length{ glm::length( facing ) };
        return length > 0.0f ? facing / length : kUsualFacing;
    }
}// namespace mikoto::animation
