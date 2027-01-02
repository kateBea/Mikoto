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
#include <cfloat>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>

#include <glm/glm.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Scene/Component.hh>
#include <Scene/ComponentSerializer.hh>
#include <Scene/SerializationHelpers.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    template<typename T>
    static auto WritePhysicsValue( T value ) -> yaml::Node {
        yaml::Node node{};

        if constexpr ( std::is_enum_v<T> ) {
            node = static_cast<int>( value );
        }
        else if constexpr ( std::is_arithmetic_v<T> ) {
            node = value;
        }
        else if constexpr ( std::is_same_v<T, eastl::string> ) {
            node = value.c_str();
        }
        else if constexpr ( requires { value.GetPath(); } ) {
            node = value.GetPath().GetC_Str();
        }
        else if constexpr ( std::is_same_v<T, core::quat> ) {
            node.push_back( value.w );
            node.push_back( value.x );
            node.push_back( value.y );
            node.push_back( value.z );
        }
        else if constexpr ( requires { value.x; value.y; } ) {
            node.push_back( value.x );
            node.push_back( value.y );

            if constexpr ( requires { value.z; } ) {
                node.push_back( value.z );
            }
        }
        else if constexpr ( requires { value.begin(); value.end(); } ) {
            node = yaml::Node{ yaml::NodeType::eSequence };

            for ( const auto &item: value ) {
                node.push_back( WritePhysicsValue( item ) );
            }
        }
        else {
            VisitPhysicsFields( value, [&]( const char *name, auto &field ) {
                node[name] = WritePhysicsValue( field );
                return false;
            } );
        }

        return node;
    }

    template<typename T>
    static auto ReadPhysicsValue( const yaml::Node &node, T &value ) -> void {
        if constexpr ( std::is_enum_v<T> ) {
            value = static_cast<T>( node.as<int>() );
        }
        else if constexpr ( std::is_arithmetic_v<T> ) {
            value = node.as<T>();
        }
        else if constexpr ( std::is_same_v<T, eastl::string> ) {
            value = node.as<eastl::string>();
        }
        else if constexpr ( requires { value.GetPath(); } ) {
            value = T{ filesystem::Path{ node.as<eastl::string>() } };
        }
        else if constexpr ( std::is_same_v<T, core::quat> ) {
            value = { node[0].as<float>(), node[1].as<float>(), node[2].as<float>(), node[3].as<float>() };
        }
        else if constexpr ( requires { value.x; value.y; } ) {
            value.x = node[0].as<float>();
            value.y = node[1].as<float>();

            if constexpr ( requires { value.z; } ) {
                value.z = node[2].as<float>();
            }
        }
        else if constexpr ( requires { value.resize( 0 ); } ) {
            if ( !node.IsSequence() || node.size() > 1000000 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid physics array." );
            }

            value.resize( node.size() );

            for ( size_t i{}; i < value.size(); ++i ) {
                ReadPhysicsValue( node[i], value[i] );
            }
        }
        else if constexpr ( requires { value.begin(); value.end(); } ) {
            if ( !node.IsSequence() || node.size() != value.size() ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid physics axis array." );
            }

            for ( size_t i{}; i < value.size(); ++i ) {
                ReadPhysicsValue( node[i], value[i] );
            }
        }
        else {
            VisitPhysicsFields( value, [&]( const char *name, auto &field ) {
                if ( const auto child{ node[name] } ) {
                    ReadPhysicsValue( child, field );
                    return true;
                }

                return false;
            } );
        }
    }

    template<typename T>
    static auto RemapValue( T &value, const std::function<core::u64( core::u64 )> &remap ) -> void {
        if constexpr ( requires { value.begin(); value.end(); } && !std::is_same_v<T, eastl::string> ) {
            for ( auto &item: value ) {
                RemapValue( item, remap );
            }
        }
        else if constexpr ( !std::is_arithmetic_v<T> && !std::is_enum_v<T> && !requires { value.x; } && !requires { value.GetPath(); } && !std::is_same_v<T, eastl::string> ) {
            VisitPhysicsFields( value, [&]( const char *name, auto &field ) {
                using Field = std::remove_cvref_t<decltype( field )>;

                if constexpr ( std::is_same_v<Field, core::u64> ) {
                    if ( eastl::string_view{ name }.ends_with( "EntityID" ) ) {
                        field = remap( field );
                        return true;
                    }
                }
                else if constexpr ( std::is_same_v<Field, eastl::vector<core::u64>> ) {
                    if ( eastl::string_view{ name } == "ColliderEntities" ) {
                        for ( auto &id: field ) {
                            id = remap( id );
                        }

                        return true;
                    }
                }
                else {
                    RemapValue( field, remap );
                    return true;
                }

                return false;
            } );
        }
    }

    static auto SerializeVehicleDetails( const VehicleComponent &vehicle, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kKey << "VehicleType" << yaml::kValue << static_cast<int>( vehicle.GetVehicleType() );
        emitter << yaml::kKey << "Wheels" << yaml::kValue << WritePhysicsValue( vehicle.GetWheelDescriptions() );
    }

    static auto DeserializeVehicleDetails( VehicleComponent &vehicle, const yaml::Node &node ) -> void {
        const int kind{ node["VehicleType"].as<int>( 0 ) };

        if ( kind < 0 || kind > static_cast<int>( VehicleType::eSixDof ) ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid vehicle type." );
        }

        vehicle.SetVehicleType( static_cast<VehicleType>( kind ) );

        if ( node["Wheels"] ) {
            eastl::vector<VehicleWheelDescription> wheels{};
            ReadPhysicsValue( node["Wheels"], wheels );
            vehicle.SetWheelDescriptions( wheels );
        }
    }

    static auto SerializeRigidBody( const RigidBodyComponent &rb ) -> yaml::Node {
        MKT_BEGIN_PROFILER();
        yaml::Node node{};
        node["BodyType"] = static_cast<int>( rb.GetBodyType() );
        node["Mass"] = rb.GetMass();
        node["Friction"] = rb.GetFriction();
        node["Restitution"] = rb.GetRestitution();
        node["UseGravity"] = rb.UseGravity();
        node["FreezeRotation"] = rb.IsRotationFrozen();
        node["LinearVelocity"] = ToYaml( rb.GetLinearVelocity() );
        node["AngularVelocity"] = ToYaml( rb.GetAngularVelocity() );
        return node;
    }

    static auto DeserializeRigidBody( const yaml::Node &node ) -> RigidBodyComponent {
        MKT_BEGIN_PROFILER();
        RigidBodyComponent rb{};

        if ( node["BodyType"] ) {
            const int type = node["BodyType"].as<int>();

            if ( type < 0 || type > 2 ) {
                MKT_THROW_RUNTIME_ERROR( "Invalid rigid body type." );
            }

            rb.SetBodyType( static_cast<RigidBodyComponent::BodyType>( type ) );
        }

        if ( node["Mass"] ) {
            rb.SetMass( ReadScalar( node["Mass"], RigidBodyComponent::GetMinBodyMass(), RigidBodyComponent::GetMaxBodyMass() ) );
        }

        if ( node["Friction"] ) {
            rb.SetFriction( ReadScalar( node["Friction"], 0, 1 ) );
        }

        if ( node["Restitution"] ) {
            rb.SetRestitution( ReadScalar( node["Restitution"], 0, 1 ) );
        }

        if ( node["UseGravity"] ) {
            rb.SetUseGravity( node["UseGravity"].as<bool>() );
        }

        rb.SetFreezeRotation( node["FreezeRotation"].as<bool>( false ) );

        if ( node["LinearVelocity"] ) {
            rb.SetLinearVelocity( ReadVector( node["LinearVelocity"] ) );
        }

        if ( node["AngularVelocity"] ) {
            rb.SetAngularVelocity( ReadVector( node["AngularVelocity"] ) );
        }

        return rb;
    }

    template<typename Collider>
    static yaml::Node SerializeCollider( const Collider &collider ) {
        MKT_BEGIN_PROFILER();
        yaml::Node node;
        node["Offset"] = ToYaml( collider.GetOffset() );
        node["Trigger"] = collider.IsTrigger();

        if constexpr ( std::is_same_v<Collider, BoxColliderComponent> ) {
            node["HalfExtents"] = ToYaml( collider.GetHalfExtents() );
        }

        if constexpr ( std::is_same_v<Collider, SphereColliderComponent> || std::is_same_v<Collider, CapsuleColliderComponent> ) {
            node["Radius"] = collider.GetRadius();
        }

        if constexpr ( std::is_same_v<Collider, CapsuleColliderComponent> ) {
            node["HalfHeight"] = collider.GetHalfHeight();
        }

        if constexpr ( std::is_same_v<Collider, MeshColliderComponent> ) {
            node["Convex"] = collider.IsConvex();
        }

        return node;
    }

    template<typename Collider>
    static Collider DeserializeCollider( const yaml::Node &node ) {
        MKT_BEGIN_PROFILER();
        Collider collider;

        if ( node["Offset"] ) {
            collider.SetOffset( ReadVector( node["Offset"] ) );
        }

        if ( node["Trigger"] ) {
            collider.SetTrigger( node["Trigger"].as<bool>() );
        }

        if constexpr ( std::is_same_v<Collider, BoxColliderComponent> ) {
            if ( node["HalfExtents"] ) {
                const auto extents = ReadVector( node["HalfExtents"] );

                if ( glm::any( glm::lessThan( extents, core::float3{ 0.001f } ) ) ) {
                    MKT_THROW_RUNTIME_ERROR( "Box half extents must be at least 0.001." );
                }

                collider.SetHalfExtents( extents );
            }
        }

        if constexpr ( std::is_same_v<Collider, SphereColliderComponent> || std::is_same_v<Collider, CapsuleColliderComponent> ) {
            if ( node["Radius"] ) {
                collider.SetRadius( ReadScalar( node["Radius"], 0.001f, FLT_MAX ) );
            }
        }

        if constexpr ( std::is_same_v<Collider, CapsuleColliderComponent> ) {
            if ( node["HalfHeight"] ) {
                collider.SetHalfHeight( ReadScalar( node["HalfHeight"], 0, FLT_MAX ) );
            }
        }

        if constexpr ( std::is_same_v<Collider, MeshColliderComponent> ) {
            if ( node["Convex"] ) {
                collider.SetConvex( node["Convex"].as<bool>() );
            }
        }

        return collider;
    }

    static auto SerializeComponent( const VehicleComponent &vehicle, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "HalfTrack" << yaml::kValue << vehicle.mHalfTrack;
        emitter << yaml::kKey << "HalfWheelbase" << yaml::kValue << vehicle.mHalfWheelbase;
        emitter << yaml::kKey << "WheelRadius" << yaml::kValue << vehicle.mWheelRadius;
        emitter << yaml::kKey << "WheelWidth" << yaml::kValue << vehicle.mWheelWidth;
        emitter << yaml::kKey << "SuspensionMin" << yaml::kValue << vehicle.mSuspensionMin;
        emitter << yaml::kKey << "SuspensionMax" << yaml::kValue << vehicle.mSuspensionMax;
        emitter << yaml::kKey << "MaxSteerDegrees" << yaml::kValue << vehicle.mMaxSteerDegrees;
        emitter << yaml::kKey << "EngineTorque" << yaml::kValue << vehicle.mEngineTorque;
        emitter << yaml::kKey << "WheelAnchorHeight" << yaml::kValue << vehicle.mWheelAnchorHeight;
        emitter << yaml::kKey << "CenterOfMassOffsetY" << yaml::kValue << vehicle.mCenterOfMassOffsetY;
        emitter << yaml::kKey << "SuspensionFrequency" << yaml::kValue << vehicle.mSuspensionFrequency;
        emitter << yaml::kKey << "SuspensionDamping" << yaml::kValue << vehicle.mSuspensionDamping;
        emitter << yaml::kKey << "MaxPitchRollDegrees" << yaml::kValue << vehicle.mMaxPitchRollDegrees;
        emitter << yaml::kKey << "LongitudinalImpulseScale" << yaml::kValue << vehicle.mLongitudinalImpulseScale;
        emitter << yaml::kKey << "FourWheelDrive" << yaml::kValue << vehicle.mFourWheelDrive;
        emitter << yaml::kKey << "CylinderWheelCast" << yaml::kValue << vehicle.mCylinderWheelCast;
        SerializeVehicleDetails( vehicle, emitter );
        emitter << yaml::kEndMap;
    }

    static auto SerializeComponent( const BridgeSegmentComponent &segment, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Index" << yaml::kValue << segment.mIndex << yaml::kEndMap;
    }

    static auto SerializeComponent( const VehicleWheelComponent &wheel, yaml::Emitter &emitter ) -> void {
        emitter << yaml::kBeginMap << yaml::kKey << "Index" << yaml::kValue << wheel.mIndex;
        emitter << yaml::kKey << "FollowSpin" << yaml::kValue << wheel.mFollowSpin;
        emitter << yaml::kKey << "VisualCorrection" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence;

        for ( core::u32 column{}; column < 4; ++column ) {
            for ( core::u32 row{}; row < 4; ++row ) {
                emitter << wheel.mVisualCorrection[column][row];
            }
        }

        emitter << yaml::kEndSequence << yaml::kEndMap;
    }

    static auto EmitNumbers( yaml::Emitter &emitter, const eastl::vector<core::u32> &numbers ) -> void {
        emitter << yaml::kFlow << yaml::kBeginSequence;

        for ( const auto number: numbers ) {
            emitter << number;
        }

        emitter << yaml::kEndSequence;
    }

    static auto ReadNumbers( const yaml::Node &node ) -> eastl::vector<core::u32> {
        eastl::vector<core::u32> numbers{};

        for ( const auto &number: node ) {
            numbers.push_back( number.as<core::u32>() );
        }

        return numbers;
    }

    static auto SerializeComponent( const DestructibleComponent &destructible, yaml::Emitter &emitter ) -> void {
        const auto &state{ destructible.mState };

        emitter << yaml::kBeginMap;
        emitter << yaml::kKey << "FracturePath" << yaml::kValue << destructible.mFracture.GetC_Str();
        emitter << yaml::kKey << "InsideMaterialPath" << yaml::kValue << destructible.mInsideMaterial.GetC_Str();
        emitter << yaml::kKey << "IncludesChildren" << yaml::kValue << destructible.mIncludesChildren;
        emitter << yaml::kKey << "Density" << yaml::kValue << destructible.mDensity;
        emitter << yaml::kKey << "Strength" << yaml::kValue << destructible.mStrength;
        emitter << yaml::kKey << "InnerStrength" << yaml::kValue << destructible.mInnerStrength;
        emitter << yaml::kKey << "HitSpeed" << yaml::kValue << destructible.mHitSpeed;
        emitter << yaml::kKey << "HitRadius" << yaml::kValue << destructible.mHitRadius;
        emitter << yaml::kKey << "UsesStress" << yaml::kValue << destructible.mUsesStress;
        emitter << yaml::kKey << "Anchors" << yaml::kValue << static_cast<core::u32>( destructible.mAnchors );
        emitter << yaml::kKey << "Friction" << yaml::kValue << destructible.mFriction;
        emitter << yaml::kKey << "Restitution" << yaml::kValue << destructible.mRestitution;
        emitter << yaml::kKey << "DebrisLifetime" << yaml::kValue << destructible.mDebris.mLifetime;
        emitter << yaml::kKey << "SmallestBody" << yaml::kValue << destructible.mDebris.mSmallestBody;
        emitter << yaml::kKey << "BreakEffectPath" << yaml::kValue << destructible.mBreakEffect.GetC_Str();
        emitter << yaml::kKey << "HitEffectPath" << yaml::kValue << destructible.mHitEffect.GetC_Str();
        emitter << yaml::kKey << "EffectSeconds" << yaml::kValue << destructible.mEffectSeconds;

        if ( state.mIsBroken ) {
            emitter << yaml::kKey << "BrokenBonds" << yaml::kValue;
            EmitNumbers( emitter, state.mBrokenBonds );
            emitter << yaml::kKey << "Islands" << yaml::kValue << yaml::kBeginSequence;

            for ( const auto &island: state.mIslands ) {
                emitter << yaml::kBeginMap;
                emitter << yaml::kKey << "Position" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << island.mPosition.x << island.mPosition.y << island.mPosition.z << yaml::kEndSequence;
                emitter << yaml::kKey << "Rotation" << yaml::kValue << yaml::kFlow << yaml::kBeginSequence << island.mRotation.w << island.mRotation.x << island.mRotation.y
                        << island.mRotation.z << yaml::kEndSequence;
                emitter << yaml::kKey << "Pieces" << yaml::kValue;
                EmitNumbers( emitter, island.mPieces );
                emitter << yaml::kEndMap;
            }

            emitter << yaml::kEndSequence;
        }

        emitter << yaml::kEndMap;
    }

    static auto DeserializeDestructible( const yaml::Node &node ) -> DestructibleComponent {
        const auto read{ [&node]( const char *key, auto &value ) {
            if ( node[key] ) {
                value = node[key].as<std::remove_cvref_t<decltype( value )>>();
            }
        } };
        const auto readPath{ [&node]( const char *key ) { return filesystem::Path{ node[key].as<eastl::string>( "" ) }; } };

        DestructibleComponent destructible{};
        destructible.mFracture = readPath( "FracturePath" );
        destructible.mInsideMaterial = readPath( "InsideMaterialPath" );
        read( "IncludesChildren", destructible.mIncludesChildren );
        read( "Density", destructible.mDensity );
        read( "Strength", destructible.mStrength );
        read( "InnerStrength", destructible.mInnerStrength );
        read( "HitSpeed", destructible.mHitSpeed );
        read( "HitRadius", destructible.mHitRadius );
        read( "UsesStress", destructible.mUsesStress );
        read( "Friction", destructible.mFriction );
        read( "Restitution", destructible.mRestitution );
        read( "DebrisLifetime", destructible.mDebris.mLifetime );
        read( "SmallestBody", destructible.mDebris.mSmallestBody );
        destructible.mBreakEffect = readPath( "BreakEffectPath" );
        destructible.mHitEffect = readPath( "HitEffectPath" );
        read( "EffectSeconds", destructible.mEffectSeconds );

        const auto anchors{ node["Anchors"].as<core::u32>( 0 ) };
        destructible.mAnchors = anchors < static_cast<core::u32>( DestructibleAnchors::eCount ) ? static_cast<DestructibleAnchors>( anchors ) : DestructibleAnchors::eStaticContact;

        // Physics tells states apart by their revision, so that no two that were read may share one.
        static std::atomic<core::u32> sRevision{};
        constexpr core::u32 kRevisionStep{ 1u << 16u };
        destructible.mState.mRevision = sRevision += kRevisionStep;

        if ( const auto islands{ node["Islands"] }; islands && islands.IsSequence() ) {
            destructible.mState.mIsBroken = true;
            destructible.mState.mBrokenBonds = ReadNumbers( node["BrokenBonds"] );

            for ( const auto &entry: islands ) {
                auto &island{ destructible.mState.mIslands.emplace_back() };
                const auto position{ entry["Position"] };
                const auto rotation{ entry["Rotation"] };

                if ( position && position.size() == 3 && rotation && rotation.size() == 4 ) {
                    island.mPosition = { position[0].as<core::f64>(), position[1].as<core::f64>(), position[2].as<core::f64>() };
                    island.mRotation = core::quat{ rotation[0].as<core::f32>(), rotation[1].as<core::f32>(), rotation[2].as<core::f32>(), rotation[3].as<core::f32>() };
                }

                island.mPieces = ReadNumbers( entry["Pieces"] );
            }
        }

        destructible.Sanitize();
        return destructible;
    }

    static auto SerializeComponent( const RigidBodyComponent &physicsComponent, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeRigidBody( physicsComponent );
    }

    static auto SerializeComponent( const MeshColliderComponent &physicsComponent, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( physicsComponent );
    }

    static auto SerializeComponent( const BoxColliderComponent &collider, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }

    static auto SerializeComponent( const SphereColliderComponent &collider, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }

    static auto SerializeComponent( const CapsuleColliderComponent &collider, yaml::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }

    static auto ReadVehicle( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &node{ reader.mNode };
        VehicleComponent vehicle{};
        vehicle.mHalfTrack = node["HalfTrack"].as<core::f32>( vehicle.mHalfTrack );
        vehicle.mHalfWheelbase = node["HalfWheelbase"].as<core::f32>( vehicle.mHalfWheelbase );
        vehicle.mWheelRadius = node["WheelRadius"].as<core::f32>( vehicle.mWheelRadius );
        vehicle.mWheelWidth = node["WheelWidth"].as<core::f32>( vehicle.mWheelWidth );
        vehicle.mSuspensionMin = node["SuspensionMin"].as<core::f32>( vehicle.mSuspensionMin );
        vehicle.mSuspensionMax = node["SuspensionMax"].as<core::f32>( vehicle.mSuspensionMax );
        vehicle.mMaxSteerDegrees = node["MaxSteerDegrees"].as<core::f32>( vehicle.mMaxSteerDegrees );
        vehicle.mEngineTorque = node["EngineTorque"].as<core::f32>( vehicle.mEngineTorque );
        vehicle.mWheelAnchorHeight = node["WheelAnchorHeight"].as<core::f32>( vehicle.mWheelAnchorHeight );
        vehicle.mCenterOfMassOffsetY = node["CenterOfMassOffsetY"].as<core::f32>(
            vehicle.mCenterOfMassOffsetY );
        vehicle.mSuspensionFrequency = node["SuspensionFrequency"].as<core::f32>(
            vehicle.mSuspensionFrequency );
        vehicle.mSuspensionDamping = node["SuspensionDamping"].as<core::f32>( vehicle.mSuspensionDamping );
        vehicle.mMaxPitchRollDegrees = node["MaxPitchRollDegrees"].as<core::f32>(
            vehicle.mMaxPitchRollDegrees );
        vehicle.mLongitudinalImpulseScale = node["LongitudinalImpulseScale"].as<core::f32>(
            vehicle.mLongitudinalImpulseScale );
        vehicle.mFourWheelDrive = node["FourWheelDrive"].as<bool>( vehicle.mFourWheelDrive );
        vehicle.mCylinderWheelCast = node["CylinderWheelCast"].as<bool>( vehicle.mCylinderWheelCast );
        DeserializeVehicleDetails( vehicle, node );

        if ( !vehicle.IsValid() ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid vehicle settings." );
        }

        return InstallComponent( vehicle );
    }

    static auto ReadVehicleWheel( const ComponentReader &reader ) -> ComponentInstaller {
        MKT_BEGIN_PROFILER();
        const auto &node{ reader.mNode };
        VehicleWheelComponent wheel{};
        wheel.mIndex = node["Index"].as<core::u32>();
        wheel.mFollowSpin = node["FollowSpin"].as<bool>( true );
        const auto matrix{ node["VisualCorrection"] };

        if ( !matrix.IsSequence() || matrix.size() != 16 ) {
            MKT_THROW_RUNTIME_ERROR( "Invalid vehicle wheel binding." );
        }

        for ( core::u32 column{}; column < 4; ++column ) {
            for ( core::u32 row{}; row < 4; ++row ) {
                const core::f32 value{ matrix[column * 4 + row].as<core::f32>() };
                wheel.mVisualCorrection[column][row] = value;
            }
        }

        return InstallComponent( wheel );
    }

    // The keys of the basic colliders, of which an actor has at most one.
    static constexpr const char *kColliderKeys[]{ "BoxColliderComponent", "SphereColliderComponent", "CapsuleColliderComponent", "MeshColliderComponent" };

    static auto CountColliders( const yaml::Node &object ) -> core::u32 {
        core::u32 count{};

        for ( const auto *key: kColliderKeys ) {
            count += object[key] ? 1 : 0;
        }

        return count;
    }

    template<typename Collider>
    static auto ReadCollider( const ComponentReader &reader ) -> ComponentInstaller {
        if ( CountColliders( reader.mObject ) > 1 ) {
            MKT_THROW_RUNTIME_ERROR( "Each entity can have only one collider." );
        }

        return InstallComponent( DeserializeCollider<Collider>( reader.mNode ) );
    }

    // Adding a body gives its actor a default box; one saved without a collider loses it again.
    static auto ReadRigidBody( const ComponentReader &reader ) -> ComponentInstaller {
        return [body = DeserializeRigidBody( reader.mNode ), hasCollider = CountColliders( reader.mObject ) != 0]( ComponentTarget &target ) {
            target.mActor.AddComponent<RigidBodyComponent>( body );

            if ( !hasCollider ) {
                target.mActor.RemoveComponent<BoxColliderComponent>();
            }
        };
    }

    static auto CopyRigidBody( ComponentCopy &copy ) -> void {
        CopyComponent<RigidBodyComponent>( copy );

        if ( copy.mSource.HasComponent<RigidBodyComponent>() &&
             !copy.mSource.HasAnyOfComponents<BoxColliderComponent, SphereColliderComponent, CapsuleColliderComponent, MeshColliderComponent>() ) {
            copy.mResult.RemoveComponent<BoxColliderComponent>();
        }
    }

    static auto CopyVehicle( ComponentCopy &copy ) -> void {
        CopyComponent<VehicleComponent>( copy );

        if ( copy.mResult.HasComponent<VehicleComponent>() ) {
            auto &vehicle{ copy.mResult.GetComponent<VehicleComponent>() };
            vehicle.mThrottle = vehicle.mSteer = vehicle.mBrake = vehicle.mHandBrake = 0.0f;
        }
    }

    // The components PhysicsComponents.hh describes by their fields share one set of callbacks.
    template<typename Component>
    static auto AddDescribedSerializer( ComponentSerializers &serializers, const char *key ) -> void {
        serializers.Add( {
            .mKey = key,
            .mStage = ComponentStage::eJoint,
            .mHas = &HasComponentToWrite<Component>,
            .mWrite = []( ComponentWriter &writer ) {
                writer.mOutput << WritePhysicsValue( writer.mActor.GetComponent<Component>() );
            },
            .mRead = []( const ComponentReader &reader ) {
                Component component{};
                ReadPhysicsValue( reader.mNode, component );
                return InstallComponent( eastl::move( component ) );
            },
            .mCopy = []( ComponentCopy &copy ) {
                CopyComponent<Component>( copy );

                if constexpr ( std::is_same_v<Component, CharacterControllerComponent> ) {
                    if ( copy.mResult.HasComponent<Component>() ) {
                        copy.mResult.GetComponent<Component>().ResetInputs();
                    }
                }
            },
            .mReconnect = []( ActorReferences &references ) {
                if ( references.mActor.HasComponent<Component>() ) {
                    RemapValue( references.mActor.GetComponent<Component>(), references.mRequire );
                }
            },
        } );
    }

    auto AddPhysicsSerializers( ComponentSerializers &serializers ) -> void {
        serializers.Add( {
            .mKey = "VehicleComponent",
            .mHas = &HasComponentToWrite<VehicleComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<VehicleComponent>(), writer.mOutput );
            },
            .mRead = &ReadVehicle,
            .mCopy = &CopyVehicle,
        } );

        serializers.Add( {
            .mKey = "VehicleWheelComponent",
            .mHas = &HasComponentToWrite<VehicleWheelComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<VehicleWheelComponent>(), writer.mOutput );
            },
            .mRead = &ReadVehicleWheel,
            .mCopy = &CopyComponent<VehicleWheelComponent>,
        } );

        serializers.Add( {
            .mKey = "BridgeSegmentComponent",
            .mHas = &HasComponentToWrite<BridgeSegmentComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<BridgeSegmentComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( BridgeSegmentComponent{ reader.mNode["Index"].as<core::u32>() } );
            },
            .mCopy = &CopyComponent<BridgeSegmentComponent>,
        } );

        serializers.Add( {
            .mKey = "RigidBodyComponent",
            .mStage = ComponentStage::eBody,
            .mHas = &HasComponentToWrite<RigidBodyComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<RigidBodyComponent>(), writer.mOutput );
            },
            .mRead = &ReadRigidBody,
            .mCopy = &CopyRigidBody,
        } );

        serializers.Add( {
            .mKey = "BoxColliderComponent",
            .mHas = &HasComponentToWrite<BoxColliderComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<BoxColliderComponent>(), writer.mOutput );
            },
            .mRead = &ReadCollider<BoxColliderComponent>,
            .mCopy = &CopyComponent<BoxColliderComponent>,
        } );

        serializers.Add( {
            .mKey = "SphereColliderComponent",
            .mHas = &HasComponentToWrite<SphereColliderComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<SphereColliderComponent>(), writer.mOutput );
            },
            .mRead = &ReadCollider<SphereColliderComponent>,
            .mCopy = &CopyComponent<SphereColliderComponent>,
        } );

        serializers.Add( {
            .mKey = "CapsuleColliderComponent",
            .mHas = &HasComponentToWrite<CapsuleColliderComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<CapsuleColliderComponent>(), writer.mOutput );
            },
            .mRead = &ReadCollider<CapsuleColliderComponent>,
            .mCopy = &CopyComponent<CapsuleColliderComponent>,
        } );

        serializers.Add( {
            .mKey = "MeshColliderComponent",
            .mHas = &HasComponentToWrite<MeshColliderComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<MeshColliderComponent>(), writer.mOutput );
            },
            .mRead = &ReadCollider<MeshColliderComponent>,
            .mCopy = &CopyComponent<MeshColliderComponent>,
        } );

        serializers.Add( {
            .mKey = "DestructibleComponent",
            .mHas = &HasComponentToWrite<DestructibleComponent>,
            .mWrite = []( ComponentWriter &writer ) {
                SerializeComponent( writer.mActor.GetComponent<DestructibleComponent>(), writer.mOutput );
            },
            .mRead = []( const ComponentReader &reader ) {
                return InstallComponent( DeserializeDestructible( reader.mNode ) );
            },
            .mCopy = &CopyComponent<DestructibleComponent>,
        } );

        ForEachExtendedPhysicsComponent( [&]<typename Component>( const char *key ) {
            AddDescribedSerializer<Component>( serializers, key );
        } );
    }
}// namespace mikoto::scene
