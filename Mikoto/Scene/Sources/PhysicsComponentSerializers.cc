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
#include <Scene/World.hh>
#include <Scene/YamlTypes.hh>

namespace mikoto::scene {

    using namespace mikoto::core;

    template<typename T>
    static auto WritePhysicsValue( T value ) -> YAML::Node {
        YAML::Node node{};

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
            node = YAML::Node{ YAML::NodeType::Sequence };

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
    static auto ReadPhysicsValue( const YAML::Node &node, T &value ) -> void {
        if constexpr ( std::is_enum_v<T> ) {
            value = static_cast<T>( node.as<int>() );
        }
        else if constexpr ( std::is_arithmetic_v<T> ) {
            value = node.as<T>();
        }
        else if constexpr ( std::is_same_v<T, eastl::string> ) {
            value = node.as<std::string>().c_str();
        }
        else if constexpr ( requires { value.GetPath(); } ) {
            value = T{ filesystem::Path{ node.as<std::string>() } };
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
                    if ( std::string_view{ name }.ends_with( "EntityID" ) ) {
                        field = remap( field );
                        return true;
                    }
                }
                else if constexpr ( std::is_same_v<Field, eastl::vector<core::u64>> ) {
                    if ( std::string_view{ name } == "ColliderEntities" ) {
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

    static auto SerializeVehicleDetails( const VehicleComponent &vehicle, YAML::Emitter &emitter ) -> void {
        emitter << YAML::Key << "VehicleType" << YAML::Value << static_cast<int>( vehicle.GetVehicleType() );
        emitter << YAML::Key << "Wheels" << YAML::Value << WritePhysicsValue( vehicle.GetWheelDescriptions() );
    }

    static auto DeserializeVehicleDetails( VehicleComponent &vehicle, const YAML::Node &node ) -> void {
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

    static auto SerializeRigidBody( const RigidBodyComponent &rb ) -> YAML::Node {
        MKT_BEGIN_PROFILER();
        YAML::Node node{};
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

    static auto DeserializeRigidBody( const YAML::Node &node ) -> RigidBodyComponent {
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
            rb.SetMass( ReadScalar( node["Mass"], 1, RigidBodyComponent::GetMaxBodyMass() ) );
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
    static YAML::Node SerializeCollider( const Collider &collider ) {
        MKT_BEGIN_PROFILER();
        YAML::Node node;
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
    static Collider DeserializeCollider( const YAML::Node &node ) {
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

    static auto SerializeComponent( const VehicleComponent &vehicle, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap;
        emitter << YAML::Key << "HalfTrack" << YAML::Value << vehicle.mHalfTrack;
        emitter << YAML::Key << "HalfWheelbase" << YAML::Value << vehicle.mHalfWheelbase;
        emitter << YAML::Key << "WheelRadius" << YAML::Value << vehicle.mWheelRadius;
        emitter << YAML::Key << "WheelWidth" << YAML::Value << vehicle.mWheelWidth;
        emitter << YAML::Key << "SuspensionMin" << YAML::Value << vehicle.mSuspensionMin;
        emitter << YAML::Key << "SuspensionMax" << YAML::Value << vehicle.mSuspensionMax;
        emitter << YAML::Key << "MaxSteerDegrees" << YAML::Value << vehicle.mMaxSteerDegrees;
        emitter << YAML::Key << "EngineTorque" << YAML::Value << vehicle.mEngineTorque;
        emitter << YAML::Key << "WheelAnchorHeight" << YAML::Value << vehicle.mWheelAnchorHeight;
        emitter << YAML::Key << "CenterOfMassOffsetY" << YAML::Value << vehicle.mCenterOfMassOffsetY;
        emitter << YAML::Key << "SuspensionFrequency" << YAML::Value << vehicle.mSuspensionFrequency;
        emitter << YAML::Key << "SuspensionDamping" << YAML::Value << vehicle.mSuspensionDamping;
        emitter << YAML::Key << "MaxPitchRollDegrees" << YAML::Value << vehicle.mMaxPitchRollDegrees;
        emitter << YAML::Key << "LongitudinalImpulseScale" << YAML::Value << vehicle.mLongitudinalImpulseScale;
        emitter << YAML::Key << "FourWheelDrive" << YAML::Value << vehicle.mFourWheelDrive;
        emitter << YAML::Key << "CylinderWheelCast" << YAML::Value << vehicle.mCylinderWheelCast;
        SerializeVehicleDetails( vehicle, emitter );
        emitter << YAML::EndMap;
    }

    static auto SerializeComponent( const BridgeSegmentComponent &segment, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap << YAML::Key << "Index" << YAML::Value << segment.mIndex << YAML::EndMap;
    }

    static auto SerializeComponent( const VehicleWheelComponent &wheel, YAML::Emitter &emitter ) -> void {
        emitter << YAML::BeginMap << YAML::Key << "Index" << YAML::Value << wheel.mIndex;
        emitter << YAML::Key << "FollowSpin" << YAML::Value << wheel.mFollowSpin;
        emitter << YAML::Key << "VisualCorrection" << YAML::Value << YAML::Flow << YAML::BeginSeq;

        for ( core::u32 column{}; column < 4; ++column ) {
            for ( core::u32 row{}; row < 4; ++row ) {
                emitter << wheel.mVisualCorrection[column][row];
            }
        }

        emitter << YAML::EndSeq << YAML::EndMap;
    }

    static auto EmitNumbers( YAML::Emitter &emitter, const eastl::vector<core::u32> &numbers ) -> void {
        emitter << YAML::Flow << YAML::BeginSeq;

        for ( const auto number: numbers ) {
            emitter << number;
        }

        emitter << YAML::EndSeq;
    }

    static auto ReadNumbers( const YAML::Node &node ) -> eastl::vector<core::u32> {
        eastl::vector<core::u32> numbers{};

        for ( const auto &number: node ) {
            numbers.push_back( number.as<core::u32>() );
        }

        return numbers;
    }

    static auto SerializeComponent( const DestructibleComponent &destructible, YAML::Emitter &emitter ) -> void {
        const auto &state{ destructible.mState };

        emitter << YAML::BeginMap;
        emitter << YAML::Key << "FracturePath" << YAML::Value << destructible.mFracture.GetC_Str();
        emitter << YAML::Key << "InsideMaterialPath" << YAML::Value << destructible.mInsideMaterial.GetC_Str();
        emitter << YAML::Key << "IncludesChildren" << YAML::Value << destructible.mIncludesChildren;
        emitter << YAML::Key << "Density" << YAML::Value << destructible.mDensity;
        emitter << YAML::Key << "Strength" << YAML::Value << destructible.mStrength;
        emitter << YAML::Key << "InnerStrength" << YAML::Value << destructible.mInnerStrength;
        emitter << YAML::Key << "HitSpeed" << YAML::Value << destructible.mHitSpeed;
        emitter << YAML::Key << "HitRadius" << YAML::Value << destructible.mHitRadius;
        emitter << YAML::Key << "UsesStress" << YAML::Value << destructible.mUsesStress;
        emitter << YAML::Key << "Anchors" << YAML::Value << static_cast<core::u32>( destructible.mAnchors );
        emitter << YAML::Key << "Friction" << YAML::Value << destructible.mFriction;
        emitter << YAML::Key << "Restitution" << YAML::Value << destructible.mRestitution;
        emitter << YAML::Key << "DebrisLifetime" << YAML::Value << destructible.mDebris.mLifetime;
        emitter << YAML::Key << "SmallestBody" << YAML::Value << destructible.mDebris.mSmallestBody;
        emitter << YAML::Key << "BreakEffectPath" << YAML::Value << destructible.mBreakEffect.GetC_Str();
        emitter << YAML::Key << "HitEffectPath" << YAML::Value << destructible.mHitEffect.GetC_Str();
        emitter << YAML::Key << "EffectSeconds" << YAML::Value << destructible.mEffectSeconds;

        if ( state.mIsBroken ) {
            emitter << YAML::Key << "BrokenBonds" << YAML::Value;
            EmitNumbers( emitter, state.mBrokenBonds );
            emitter << YAML::Key << "Islands" << YAML::Value << YAML::BeginSeq;

            for ( const auto &island: state.mIslands ) {
                emitter << YAML::BeginMap;
                emitter << YAML::Key << "Position" << YAML::Value << YAML::Flow << YAML::BeginSeq << island.mPosition.x << island.mPosition.y << island.mPosition.z << YAML::EndSeq;
                emitter << YAML::Key << "Rotation" << YAML::Value << YAML::Flow << YAML::BeginSeq << island.mRotation.w << island.mRotation.x << island.mRotation.y
                        << island.mRotation.z << YAML::EndSeq;
                emitter << YAML::Key << "Pieces" << YAML::Value;
                EmitNumbers( emitter, island.mPieces );
                emitter << YAML::EndMap;
            }

            emitter << YAML::EndSeq;
        }

        emitter << YAML::EndMap;
    }

    static auto DeserializeDestructible( const YAML::Node &node ) -> DestructibleComponent {
        const auto read{ [&node]( const char *key, auto &value ) {
            if ( node[key] ) {
                value = node[key].as<std::remove_cvref_t<decltype( value )>>();
            }
        } };
        const auto readPath{ [&node]( const char *key ) { return filesystem::Path{ node[key].as<std::string>( "" ).c_str() }; } };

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

    static auto SerializeComponent( const RigidBodyComponent &physicsComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeRigidBody( physicsComponent );
    }

    static auto SerializeComponent( const MeshColliderComponent &physicsComponent, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( physicsComponent );
    }

    static auto SerializeComponent( const BoxColliderComponent &collider, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }

    static auto SerializeComponent( const SphereColliderComponent &collider, YAML::Emitter &emitter ) -> void {
        MKT_BEGIN_PROFILER();
        emitter << SerializeCollider( collider );
    }

    static auto SerializeComponent( const CapsuleColliderComponent &collider, YAML::Emitter &emitter ) -> void {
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

    static auto CountColliders( const YAML::Node &object ) -> core::u32 {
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
