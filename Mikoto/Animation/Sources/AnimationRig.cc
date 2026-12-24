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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <ankerl/unordered_dense.h>

#include <yaml-cpp/yaml.h>

#include <Animation/AnimationDocument.hh>
#include <Animation/AnimationRig.hh>
#include <Animation/Humanoid.hh>
#include <Animation/Pose.hh>

namespace mikoto::animation {

    using namespace mikoto::core;

    static constexpr cstr kRigKey{ "AnimationRig" };
    static constexpr i32 kRigVersion{ 1 };
    static constexpr eastl::array<cstr, static_cast<usize>( RigSolverType::eCount )> kSolverNames{ "Limb", "LookAt", "Feet", "Body", "Chain" };
    static constexpr eastl::array<cstr, kBodySides> kSideNames{ "Left", "Right" };

    // [Internal constants]: a person's ragdoll. Radii are shares of the body's height.
    static constexpr f32 kPersonMass{ 75.0f };
    static constexpr f32 kHipsRadius{ 0.075f };
    static constexpr f32 kTrunkRadius{ 0.08f };
    static constexpr f32 kHeadRadius{ 0.06f };
    static constexpr f32 kUpperArmRadius{ 0.028f };
    static constexpr f32 kLowerArmRadius{ 0.024f };
    static constexpr f32 kUpperLegRadius{ 0.044f };
    static constexpr f32 kLowerLegRadius{ 0.033f };
    static constexpr f32 kFootRadius{ 0.022f };
    // A bone without a next one is this share of its parent's length.
    static constexpr f32 kEndBoneShare{ 0.6f };
    static constexpr f32 kBodyRadiusShare{ 0.25f };

    struct Range {
        f32 mSwing{};
        f32 mSide{};
        f32 mTwist{};
        f32 mBend{};
    };

    // Half ranges in degrees; elbows, knees and ankles bend one way, so their middle is off the rest pose.
    static constexpr Range kTrunkRange{ .mSwing = 18.0f, .mSide = 15.0f, .mTwist = 15.0f };
    static constexpr Range kHeadRange{ .mSwing = 35.0f, .mSide = 25.0f, .mTwist = 40.0f };
    static constexpr Range kShoulderRange{ .mSwing = 75.0f, .mSide = 60.0f, .mTwist = 45.0f };
    static constexpr Range kElbowRange{ .mSwing = 62.0f, .mSide = 6.0f, .mTwist = 30.0f, .mBend = 65.0f };
    static constexpr Range kHipRange{ .mSwing = 50.0f, .mSide = 30.0f, .mTwist = 20.0f, .mBend = -30.0f };
    static constexpr Range kKneeRange{ .mSwing = 60.0f, .mSide = 5.0f, .mTwist = 8.0f, .mBend = 62.0f };
    static constexpr Range kAnkleRange{ .mSwing = 25.0f, .mSide = 12.0f, .mTwist = 10.0f };

    static auto GetCache() -> DocumentCache<AnimationRig> & {
        static DocumentCache<AnimationRig> cache{};
        return cache;
    }

    template<typename Items>
    static auto FindNamed( const Items &items, const eastl::string_view name ) -> decltype( items.data() ) {
        for ( const auto &item: items ) {
            if ( name == eastl::string_view{ item.mName } ) {
                return &item;
            }
        }

        return nullptr;
    }

    // ---------------------------------------------------------------- The file

    static auto ToNode( const RigSolver &solver ) -> YAML::Node {
        YAML::Node result{};
        result["Type"] = kSolverNames[static_cast<usize>( solver.mType )];
        result["Name"] = solver.mName.c_str();
        result["Enabled"] = solver.mEnabled;
        result["Weight"] = solver.mWeight;
        result["WeightName"] = solver.mWeightName.c_str();
        result["Chain"] = solver.mChain.c_str();
        result["Limit"] = solver.mLimit;
        result["Follow"] = solver.mFollow;
        result["Reach"] = solver.mReach;
        result["Tilt"] = solver.mTilt;

        for ( const auto &goal: solver.mGoals ) {
            result["Goals"].push_back( goal.c_str() );
        }

        return result;
    }

    static auto ToSolver( const YAML::Node &source ) -> RigSolver {
        RigSolver solver{};
        solver.mType = ToEnum<RigSolverType>( source["Type"], kSolverNames );
        solver.mName = ToText( source["Name"] );
        solver.mEnabled = source["Enabled"].as<bool>( solver.mEnabled );
        solver.mWeight = source["Weight"].as<f32>( solver.mWeight );
        solver.mWeightName = ToText( source["WeightName"] );
        solver.mChain = ToText( source["Chain"] );
        solver.mLimit = source["Limit"].as<f32>( solver.mLimit );
        solver.mFollow = source["Follow"].as<f32>( solver.mFollow );
        solver.mReach = source["Reach"].as<f32>( solver.mReach );
        solver.mTilt = source["Tilt"].as<f32>( solver.mTilt );

        for ( const auto &goal: source["Goals"] ) {
            solver.mGoals.push_back( ToText( goal ) );
        }

        return solver;
    }

    static auto ToNode( const RigBody &body ) -> YAML::Node {
        YAML::Node result{};
        result["Joint"] = body.mJoint.c_str();
        result["Start"] = ToNode( body.mStart );
        result["End"] = ToNode( body.mEnd );
        result["Radius"] = body.mRadius;
        result["Mass"] = body.mMass;
        result["Swing"] = body.mSwing;
        result["Side"] = body.mSide;
        result["Twist"] = body.mTwist;
        result["Bend"] = body.mBend;
        result["BendAxis"] = ToNode( body.mBendAxis );
        return result;
    }

    static auto ToBody( const YAML::Node &source ) -> RigBody {
        RigBody body{};
        body.mJoint = ToText( source["Joint"] );
        body.mStart = ToFloat3( source["Start"] );
        body.mEnd = ToFloat3( source["End"] );
        body.mRadius = source["Radius"].as<f32>( body.mRadius );
        body.mMass = source["Mass"].as<f32>( body.mMass );
        body.mSwing = source["Swing"].as<f32>( body.mSwing );
        body.mSide = source["Side"].as<f32>( body.mSide );
        body.mTwist = source["Twist"].as<f32>( body.mTwist );
        body.mBend = source["Bend"].as<f32>( body.mBend );
        body.mBendAxis = ToFloat3( source["BendAxis"], body.mBendAxis );
        return body;
    }

    auto AnimationRig::Read( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationRig> {
        const auto document{ ReadDocument( path, kRigKey, kRigVersion ) };

        if ( !document.IsDefined() ) {
            return nullptr;
        }

        auto rig{ eastl::make_shared<AnimationRig>() };
        rig->mModel = FromDocumentPath( path, document["Model"].as<std::string>( "" ) );
        rig->mHips = ToText( document["Hips"] );

        for ( const auto &source: document["Chains"] ) {
            rig->mChains.push_back( { .mName = ToText( source["Name"] ), .mRoot = ToText( source["Root"] ), .mTip = ToText( source["Tip"] ) } );
        }

        for ( const auto &source: document["Goals"] ) {
            rig->mGoals.push_back( {
                .mName = ToText( source["Name"] ),
                .mJoint = ToText( source["Joint"] ),
                .mPosition = source["Position"].as<f32>( 1.0f ),
                .mRotation = source["Rotation"].as<f32>( 0.0f ),
            } );
        }

        for ( const auto &source: document["Solvers"] ) {
            rig->mSolvers.push_back( ToSolver( source ) );
        }

        for ( const auto &source: document["Masks"] ) {
            RigMask mask{ .mName = ToText( source["Name"] ) };

            for ( const auto &joint: source["Joints"] ) {
                mask.mJoints.push_back( { .mJoint = ToText( joint["Joint"] ), .mWeight = joint["Weight"].as<f32>( 1.0f ) } );
            }

            rig->mMasks.push_back( eastl::move( mask ) );
        }

        for ( const auto &source: document["Bodies"] ) {
            rig->mBodies.push_back( ToBody( source ) );
        }

        return rig;
    }

    auto AnimationRig::Save( const filesystem::Path &path ) const -> bool {
        YAML::Node document{};
        document[kRigKey] = kRigVersion;
        document["Model"] = ToDocumentPath( path, mModel );
        document["Hips"] = mHips.c_str();

        for ( const auto &chain: mChains ) {
            YAML::Node entry{};
            entry["Name"] = chain.mName.c_str();
            entry["Root"] = chain.mRoot.c_str();
            entry["Tip"] = chain.mTip.c_str();
            entry.SetStyle( YAML::EmitterStyle::Flow );
            document["Chains"].push_back( entry );
        }

        for ( const auto &goal: mGoals ) {
            YAML::Node entry{};
            entry["Name"] = goal.mName.c_str();
            entry["Joint"] = goal.mJoint.c_str();
            entry["Position"] = goal.mPosition;
            entry["Rotation"] = goal.mRotation;
            entry.SetStyle( YAML::EmitterStyle::Flow );
            document["Goals"].push_back( entry );
        }

        for ( const auto &solver: mSolvers ) {
            document["Solvers"].push_back( ToNode( solver ) );
        }

        for ( const auto &mask: mMasks ) {
            YAML::Node entry{};
            entry["Name"] = mask.mName.c_str();

            for ( const auto &joint: mask.mJoints ) {
                YAML::Node part{};
                part["Joint"] = joint.mJoint.c_str();
                part["Weight"] = joint.mWeight;
                part.SetStyle( YAML::EmitterStyle::Flow );
                entry["Joints"].push_back( part );
            }

            document["Masks"].push_back( entry );
        }

        for ( const auto &body: mBodies ) {
            document["Bodies"].push_back( ToNode( body ) );
        }

        const auto saved{ WriteDocument( path, document ) };
        Preview( path, *this );
        return saved;
    }

    auto AnimationRig::Load( const filesystem::Path &path ) -> eastl::shared_ptr<const AnimationRig> {
        return GetCache().Find( path, &AnimationRig::Read );
    }

    auto AnimationRig::GetDefaultPath( const filesystem::Path &model ) -> filesystem::Path {
        auto path{ model.GetPathTyped<std::filesystem::path>() };
        path += kExtension;
        return filesystem::Path{ path };
    }

    auto AnimationRig::GetDefault( const filesystem::Path &model, const Skeleton &skeleton ) -> eastl::shared_ptr<const AnimationRig> {
        if ( auto rig{ Load( GetDefaultPath( model ) ) } ) {
            return rig;
        }

        static ankerl::unordered_dense::map<u64, eastl::shared_ptr<const AnimationRig>> made{};
        auto &rig{ made[skeleton.GetSignature()] };

        if ( !rig ) {
            auto automatic{ eastl::make_shared<AnimationRig>( Create( skeleton ) ) };

            // Nobody asked for feet that look for the ground.
            for ( auto &solver: automatic->mSolvers ) {
                solver.mEnabled = solver.mType != RigSolverType::eFeet;
            }

            rig = eastl::move( automatic );
        }

        return rig;
    }

    auto AnimationRig::Preview( const filesystem::Path &path, const AnimationRig &rig ) -> void {
        GetCache().Replace( path, eastl::make_shared<AnimationRig>( rig ) );
    }

    auto AnimationRig::Reload( const filesystem::Path &path ) -> void {
        GetCache().Forget( path );
    }

    auto AnimationRig::GetRevision() -> u64 {
        return GetCache().GetRevision();
    }

    auto AnimationRig::FindChain( const eastl::string_view name ) const -> const RigChain * {
        return FindNamed( mChains, name );
    }

    auto AnimationRig::FindGoal( const eastl::string_view name ) const -> const RigGoal * {
        return FindNamed( mGoals, name );
    }

    auto AnimationRig::FindMask( const eastl::string_view name ) const -> const RigMask * {
        return FindNamed( mMasks, name );
    }

    // ---------------------------------------------------------------- Making one

    static auto GetLabel( const Skeleton &skeleton, const i32 joint ) -> eastl::string {
        return eastl::string{ skeleton.GetJointLabel( joint ) };
    }

    static auto GetCapsuleVolume( const f32 length, const f32 radius ) -> f32 {
        return glm::pi<f32>() * radius * radius * ( length + radius * 4.0f / 3.0f );
    }

    // Builds the parts of a person's ragdoll, limb by limb.
    class RagdollBuilder final {
    public:
        explicit RagdollBuilder( const Skeleton &skeleton, const Humanoid &body );

        MKT_NODISCARD auto Build() -> eastl::vector<RigBody>;

    private:
        // A part between two joints; @p hinge is the axis it bends about, in the model's space.
        auto AddBone( i32 joint, i32 next, f32 radius, const Range &range, const float3 &hinge ) -> void;
        // A part between two points of the model.
        auto AddPart( i32 joint, const float3 &start, const float3 &end, f32 radius, const Range &range, const float3 &hinge ) -> void;

        MKT_NODISCARD auto GetPosition( i32 joint ) const -> const float3 &;

    private:
        const Skeleton &mSkeleton;
        const Humanoid &mPerson;
        SkeletonPose mRest;
        f32 mHeight{};
        eastl::vector<RigBody> mBodies{};
    };

    RagdollBuilder::RagdollBuilder( const Skeleton &skeleton, const Humanoid &body )
        : mSkeleton{ skeleton },
          mPerson{ body },
          mRest{ *skeleton.GetOzzSkeleton(), GetRestPose( *skeleton.GetOzzSkeleton() ) } {
        const auto &foot{ mPerson.mLegs.front().mFoot };
        mHeight = GetPosition( mPerson.mHead ).y - GetPosition( foot ).y;
    }

    auto RagdollBuilder::GetPosition( const i32 joint ) const -> const float3 & {
        return mRest.GetModel( joint ).mPosition;
    }

    auto RagdollBuilder::AddPart( const i32 joint, const float3 &start, const float3 &end, const f32 radius, const Range &range, const float3 &hinge ) -> void {
        const auto &frame{ mRest.GetModel( joint ) };
        const auto toJoint{ glm::inverse( frame.mRotation ) };
        mBodies.push_back( {
            .mJoint = GetLabel( mSkeleton, joint ),
            .mStart = toJoint * ( start - frame.mPosition ) / frame.mScale,
            .mEnd = toJoint * ( end - frame.mPosition ) / frame.mScale,
            .mRadius = radius * mHeight,
            .mMass = GetCapsuleVolume( glm::distance( start, end ), radius * mHeight ),
            .mSwing = range.mSwing,
            .mSide = range.mSide,
            .mTwist = range.mTwist,
            .mBend = range.mBend,
            .mBendAxis = toJoint * hinge,
        } );
    }

    auto RagdollBuilder::AddBone( const i32 joint, const i32 next, const f32 radius, const Range &range, const float3 &hinge ) -> void {
        // The round ends stay inside the bone, so neighbors touch without pushing.
        const auto start{ GetPosition( joint ) };
        const auto end{ GetPosition( next ) };
        const auto length{ glm::max( glm::distance( start, end ), glm::epsilon<f32>() ) };
        const auto inset{ ( end - start ) * glm::min( radius * mHeight / length, 0.45f ) };
        AddPart( joint, start + inset, end - inset, radius, range, hinge );
    }

    auto RagdollBuilder::Build() -> eastl::vector<RigBody> {
        const auto facing{ mPerson.GetFacing( mRest ) };
        constexpr float3 up{ 0.0f, 1.0f, 0.0f };
        const auto left{ glm::cross( up, facing ) };

        const auto &spine{ mPerson.mSpine };
        const auto hips{ ( GetPosition( mPerson.mLegs[0].mUpper ) + GetPosition( mPerson.mLegs[1].mUpper ) ) * 0.5f };
        const auto halfHips{ ( GetPosition( mPerson.mLegs[0].mUpper ) - GetPosition( mPerson.mLegs[1].mUpper ) ) * 0.35f };
        AddPart( mPerson.mHips, hips - halfHips, hips + halfHips, kHipsRadius, kTrunkRange, left );

        // One part for the belly and one for the chest, however many joints there are.
        const auto chest{ spine[spine.size() / 2] };
        const auto neck{ mPerson.mNeck == kInvalidJointID ? mPerson.mHead : mPerson.mNeck };

        if ( chest != spine.front() ) {
            AddBone( spine.front(), chest, kTrunkRadius, kTrunkRange, left );
        }

        AddBone( chest, neck, kTrunkRadius, kTrunkRange, left );

        const auto head{ GetPosition( mPerson.mHead ) };
        AddPart( mPerson.mHead, head + up * mHeight * kHeadRadius, head + up * mHeight * kHeadRadius * 1.5f, kHeadRadius, kHeadRange, left );

        for ( const auto &arm: mPerson.mArms ) {
            const auto along{ glm::normalize( GetPosition( arm.mHand ) - GetPosition( arm.mUpper ) ) };
            // The lower arm swings toward where the person looks.
            const auto hinge{ glm::normalize( glm::cross( along, facing ) ) };
            AddBone( arm.mUpper, arm.mLower, kUpperArmRadius, kShoulderRange, hinge );
            AddBone( arm.mLower, arm.mHand, kLowerArmRadius, kElbowRange, hinge );
        }

        for ( const auto &leg: mPerson.mLegs ) {
            // The lower leg swings back, the thigh forward.
            const auto hinge{ left };
            AddBone( leg.mUpper, leg.mLower, kUpperLegRadius, kHipRange, hinge );
            AddBone( leg.mLower, leg.mFoot, kLowerLegRadius, kKneeRange, hinge );

            const auto foot{ GetPosition( leg.mFoot ) };
            const auto toes{ leg.mToes == kInvalidJointID ? foot + facing * mHeight * 0.08f : GetPosition( leg.mToes ) };
            AddPart( leg.mFoot, foot, toes, kFootRadius, kAnkleRange, hinge );
        }

        // Every part weighs its share of the volume, which is what its mass holds up to here.
        f32 volume{};

        for ( const auto &body: mBodies ) {
            volume += body.mMass;
        }

        for ( auto &body: mBodies ) {
            body.mMass *= kPersonMass / volume;
        }

        return eastl::move( mBodies );
    }

    auto AnimationRig::Create( const Skeleton &skeleton ) -> AnimationRig {
        AnimationRig rig{};
        const auto person{ Humanoid::Find( skeleton ) };

        if ( !person ) {
            return rig;
        }

        const auto label{ [&skeleton]( const i32 joint ) {
            return GetLabel( skeleton, joint );
        } };
        const auto chain{ [&]( const cstr name, const i32 root, const i32 tip ) {
            rig.mChains.push_back( { .mName = name, .mRoot = label( root ), .mTip = label( tip ) } );
        } };

        const auto &spine{ person->mSpine };
        rig.mHips = label( person->mHips );
        chain( "Spine", spine.front(), spine.back() );
        chain( "Neck", person->mNeck == kInvalidJointID ? person->mHead : person->mNeck, person->mHead );
        // Looking turns the chest a little too.
        chain( "Look", spine.back(), person->mHead );

        RigMask upper{ .mName = "UpperBody" };
        RigMask lower{ .mName = "LowerBody", .mJoints = { { .mJoint = label( person->mHips ) }, { .mJoint = label( spine.front() ), .mWeight = 0.0f } } };

        for ( usize index{}; index < spine.size(); ++index ) {
            // Fades in along the spine, so the waist isn't cut.
            upper.mJoints.push_back( { .mJoint = label( spine[index] ), .mWeight = static_cast<f32>( index + 1 ) / static_cast<f32>( spine.size() ) } );
        }

        rig.mMasks.push_back( eastl::move( upper ) );
        rig.mMasks.push_back( eastl::move( lower ) );
        rig.mMasks.push_back( { .mName = "Head", .mJoints = { { .mJoint = label( person->mNeck == kInvalidJointID ? person->mHead : person->mNeck ) } } } );

        eastl::vector<RigSolver> limbs{};
        RigSolver feet{ .mName = "Feet on the ground", .mType = RigSolverType::eFeet };

        for ( usize index{}; index < kBodySides; ++index ) {
            const eastl::string side{ kSideNames[index] };
            const auto &arm{ person->mArms[index] };
            const auto &leg{ person->mLegs[index] };
            const auto armName{ side + "Arm" };
            const auto legName{ side + "Leg" };
            const auto handName{ side + "Hand" };
            const auto footName{ side + "Foot" };

            if ( arm.mShoulder != kInvalidJointID ) {
                chain( ( side + "Shoulder" ).c_str(), arm.mShoulder, arm.mShoulder );
            }

            chain( armName.c_str(), arm.mUpper, arm.mHand );
            chain( legName.c_str(), leg.mUpper, leg.mFoot );

            if ( leg.mToes != kInvalidJointID ) {
                chain( ( side + "Toes" ).c_str(), leg.mToes, leg.mToes );
            }

            const auto shoulder{ arm.mShoulder == kInvalidJointID ? arm.mUpper : arm.mShoulder };
            rig.mMasks.push_back( { .mName = armName, .mJoints = { { .mJoint = label( shoulder ) } } } );
            rig.mMasks.push_back( { .mName = legName, .mJoints = { { .mJoint = label( leg.mUpper ) } } } );
            rig.mGoals.push_back( { .mName = handName, .mJoint = label( arm.mHand ) } );
            rig.mGoals.push_back( { .mName = footName, .mJoint = label( leg.mFoot ) } );
            limbs.push_back( { .mName = armName, .mType = RigSolverType::eLimb, .mGoals = { handName } } );
            limbs.push_back( { .mName = legName, .mType = RigSolverType::eLimb, .mGoals = { footName } } );
            feet.mGoals.push_back( footName );
        }

        const eastl::string look{ kLookGoal };
        rig.mGoals.push_back( { .mName = look, .mJoint = label( person->mHead ) } );
        rig.mSolvers.push_back( eastl::move( feet ) );
        rig.mSolvers.push_back( { .mName = "Look at", .mType = RigSolverType::eLookAt, .mGoals = { look }, .mChain = "Look" } );
        rig.mSolvers.insert( rig.mSolvers.end(), limbs.begin(), limbs.end() );
        rig.mBodies = RagdollBuilder{ skeleton, *person }.Build();
        return rig;
    }

    auto AnimationRig::AddGoal( const Skeleton &skeleton, const i32 joint ) -> const RigGoal * {
        if ( joint < 0 || joint >= skeleton.GetJointCount() ) {
            return nullptr;
        }

        const auto name{ GetLabel( skeleton, joint ) };

        if ( !FindGoal( name ) ) {
            mGoals.push_back( { .mName = name, .mJoint = name } );
            mSolvers.push_back( { .mName = name, .mType = RigSolverType::eLimb, .mGoals = { name } } );
        }

        return FindGoal( name );
    }

    auto AnimationRig::RemoveGoal( const eastl::string_view name ) -> void {
        const eastl::string removed{ name };
        eastl::erase_if( mGoals, [&removed]( const RigGoal &goal ) {
            return goal.mName == removed;
        } );

        for ( auto &solver: mSolvers ) {
            eastl::erase( solver.mGoals, removed );
        }

        eastl::erase_if( mSolvers, []( const RigSolver &solver ) {
            return solver.mGoals.empty();
        } );
    }

    auto AnimationRig::AddBody( const Skeleton &skeleton, const i32 joint ) -> void {
        const SkeletonPose rest{ *skeleton.GetOzzSkeleton(), GetRestPose( *skeleton.GetOzzSkeleton() ) };
        float3 end{ rest.GetLocal( joint ).mPosition * kEndBoneShare };

        for ( i32 child{ joint + 1 }; child < skeleton.GetJointCount(); ++child ) {
            if ( rest.GetParent( child ) == joint ) {
                end = rest.GetLocal( child ).mPosition;
                break;
            }
        }

        const auto axis{ glm::abs( end.x ) < glm::abs( end.y ) ? float3{ 1.0f, 0.0f, 0.0f } : float3{ 0.0f, 1.0f, 0.0f } };
        const auto hinge{ glm::cross( end, axis ) };
        RigBody body{
            .mJoint = GetLabel( skeleton, joint ),
            .mEnd = end,
            .mRadius = glm::max( glm::length( end ) * kBodyRadiusShare, glm::epsilon<f32>() ),
        };

        if ( glm::length( hinge ) > 0.0f ) {
            body.mBendAxis = glm::normalize( hinge );
        }

        mBodies.push_back( eastl::move( body ) );
    }
}// namespace mikoto::animation
