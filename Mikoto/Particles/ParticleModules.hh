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

// =================================================
// Particle modules
//
// A module is one entry in an emitter stack ( Niagara's module stack ): a type, an enabled
// flag and typed parameters. Every module type is described once in a static library
// ( ParticleModuleDescriptor ): the stages it may sit in and its parameters with defaults
// and ranges. Files, the editor and the GPU parameter blocks all read the library, so a
// new module is one descriptor plus its evaluators.
// =================================================

#ifndef MIKOTO_PARTICLES_PARTICLE_MODULES_HH
#define MIKOTO_PARTICLES_PARTICLE_MODULES_HH

#include <EASTL/fixed_vector.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Particles/ParticleTypes.hh>

namespace mikoto::particles {

    /** What a module does. */
    enum class ParticleModuleType : core::u16 {
        /** Emitter spawn and update: how many particles are born. */
        eSpawnRate,
        eSpawnBurst,
        eSpawnPerDistance,

        // Particle spawn: initial attributes.
        eShapeLocation,
        eInitialVelocity,
        eInitialLifetime,
        eInitialSize,
        eInitialColor,
        eInitialRotation,

        // Particle update.
        eAcceleration,
        eDrag,
        eSizeOverLife,
        eColorOverLife,
        eAlphaFade,
        eRotationRate,
        eCollision, /**< GPU emitters only: collides with the main view's depth. */

        /** Particle spawn again: appended, as the shaders know the types by number. */
        eMeshLocation,
        eWaterCrests, /**< CPU emitters only: born where a water's crests break. */

        eCount
    };

    /** What a setting holds. */
    enum class ParticleParameterKind : core::u8 {
        eFloat,
        eInteger, /**< Stored as a float, edited and saved as a whole number. */
        eFloat3,
        eColor,
        eBool,
        eEnum,      /**< Stored as a float index into the descriptor's options. */
        eCurve,     /**< Scalar curve over normalised age. */
        eColorCurve, /**< Colour curve over normalised age. */
    };

    /** Shapes of the shape-location module; Blender's emission sources without meshes. */
    enum class ParticleShape : core::u32 {
        ePoint,
        eSphere,
        eBox,
        eDisk,
    };

    /** Which way new particles go. */
    enum class ParticleVelocityMode : core::u32 {
        eCone,  /**< Around a direction, uniformly within the cone. */
        eRadial, /**< Outward from the emitter origin through the spawn position. */
        eNormal, /**< Around the normal of the surface it was born on ( mesh location ), within the cone. */
    };

    /** Where on a mesh particles are born. */
    enum class ParticleMeshSource : core::u32 {
        eSurface, /**< Anywhere on its triangles, evenly over their area. */
        eVertices, /**< On a vertex, each as likely as the others. */
    };

    struct ParticleMeshPose;

    /** What a particle does when it hits the depth buffer. */
    enum class ParticleCollisionResponse : core::u32 {
        eBounce, /**< Reflects, losing speed by restitution ( normal ) and friction ( tangent ). */
        eStop,  /**< Rests on the surface. */
        eKill,  /**< Dies on contact. */
    };

    /** A setting of a module type: its default and its range. */
    struct ParticleParameterDescriptor {
        /** Key in files, and the suffix of the editor label ( "particle_parameter_<key>" ). */
        core::cstr mKey{};
        ParticleParameterKind mKind{ ParticleParameterKind::eFloat };
        core::float4 mDefault{};

        /** Curves start as a line from mDefault at birth to mDefaultEnd at death. */
        core::float4 mDefaultEnd{};
        core::f32 mMin{};
        core::f32 mMax{};

        /** Option keys of an enum parameter ( "particle_option_<key>" in the editor ). */
        eastl::span<const core::cstr> mOptions{};
    };

    /** A type of module: where in a stack it may go, and its settings. */
    struct ParticleModuleDescriptor {
        ParticleModuleType mType{};

        /** Key in files, and the suffix of the editor label ( "particle_module_<key>" ). */
        core::cstr mKey{};

        /** Bit per ParticleStage the module may sit in. */
        core::u32 mStages{};

        eastl::span<const ParticleParameterDescriptor> mParameters{};

        MKT_NODISCARD auto AllowsStage( ParticleStage stage ) const -> bool;
    };

    MKT_NODISCARD auto GetParticleModuleDescriptor( ParticleModuleType type ) -> const ParticleModuleDescriptor &;
    MKT_NODISCARD auto GetParticleModuleDescriptors() -> eastl::span<const ParticleModuleDescriptor>;
    MKT_NODISCARD auto GetParticleStageKey( ParticleStage stage ) -> core::cstr;

    /** Parameter positions of each module type, as listed in its descriptor. */
    struct SpawnRateParameters {
        static constexpr core::u32 kRate{ 0 };
    };

    /** Which parameter of a Spawn Burst module is which. */
    struct SpawnBurstParameters {
        static constexpr core::u32 kCount{ 0 };
        static constexpr core::u32 kTime{ 1 }; /**< Seconds since the emitter started; ignored in emitter spawn. */
    };

    /** Which parameter of a Spawn Per Distance module is which. */
    struct SpawnPerDistanceParameters {
        static constexpr core::u32 kPerUnit{ 0 };
    };

    /** Which parameter of a Shape Location module is which. */
    struct ShapeLocationParameters {
        static constexpr core::u32 kShape{ 0 };
        static constexpr core::u32 kRadius{ 1 };
        static constexpr core::u32 kExtent{ 2 };
        static constexpr core::u32 kSurfaceOnly{ 3 };
    };

    /** Which parameter of a Mesh Location module is which. */
    struct MeshLocationParameters {
        static constexpr core::u32 kSource{ 0 };
        static constexpr core::u32 kOffset{ 1 }; /**< Metres along the surface normal. */
    };

    /** Which parameter of a Water Crest module is which. */
    struct WaterCrestParameters {
        static constexpr core::u32 kRadius{ 0 }; /**< Metres around the emitter, or the camera. */
        static constexpr core::u32 kFoam{ 1 };  /**< The least foam a crest needs. */
        static constexpr core::u32 kFollowView{ 2 };
    };

    /** Which parameter of an Initial Velocity module is which. */
    struct InitialVelocityParameters {
        static constexpr core::u32 kMode{ 0 };
        static constexpr core::u32 kDirection{ 1 };
        static constexpr core::u32 kConeAngle{ 2 };
        static constexpr core::u32 kSpeed{ 3 };
        static constexpr core::u32 kSpeedVariation{ 4 };
    };

    /** Which parameter of an Initial Lifetime module is which. */
    struct InitialLifetimeParameters {
        static constexpr core::u32 kLifetime{ 0 };
        static constexpr core::u32 kVariation{ 1 };
    };

    /** Which parameter of an Initial Size module is which. */
    struct InitialSizeParameters {
        static constexpr core::u32 kSize{ 0 };
        static constexpr core::u32 kVariation{ 1 };
    };

    /** Which parameter of an Initial Color module is which. */
    struct InitialColorParameters {
        static constexpr core::u32 kColor{ 0 };
    };

    /** Which parameter of an Initial Rotation module is which. */
    struct InitialRotationParameters {
        static constexpr core::u32 kMinimum{ 0 }; /**< Degrees. */
        static constexpr core::u32 kMaximum{ 1 };
    };

    /** Which parameter of an Acceleration module is which. */
    struct AccelerationParameters {
        static constexpr core::u32 kAcceleration{ 0 };
    };

    /** Which parameter of a Drag module is which. */
    struct DragParameters {
        static constexpr core::u32 kDrag{ 0 };
    };

    /** Which parameter of a Size Over Life module is which. */
    struct SizeOverLifeParameters {
        static constexpr core::u32 kSize{ 0 };
    };

    /** Which parameter of a Color Over Life module is which. */
    struct ColorOverLifeParameters {
        static constexpr core::u32 kColor{ 0 };
    };

    /** Which parameter of an Alpha Fade module is which. */
    struct AlphaFadeParameters {
        static constexpr core::u32 kFadeIn{ 0 }; /**< Fractions of the particle's life. */
        static constexpr core::u32 kFadeOut{ 1 };
    };

    /** Which parameter of a Rotation Rate module is which. */
    struct RotationRateParameters {
        static constexpr core::u32 kSpeed{ 0 }; /**< Radians per second. */
    };

    /** Which parameter of a Collision module is which. */
    struct CollisionParameters {
        static constexpr core::u32 kResponse{ 0 };
        static constexpr core::u32 kRestitution{ 1 }; /**< Fraction of the normal speed kept by a bounce. */
        static constexpr core::u32 kFriction{ 2 };   /**< Fraction of the tangential speed lost by a bounce. */
    };

    /** Numbers, vectors, colours and booleans in files, for module and user parameters alike. */
    auto WriteParticleValue( yaml::Emitter &out, ParticleParameterKind kind, const core::float4 &value ) -> void;

    /** Throws, naming @p key, when the node does not hold a value of this kind. */
    MKT_NODISCARD auto ReadParticleValue( const yaml::Node &node, ParticleParameterKind kind, core::cstr key ) -> core::float4;

    /** A parameter value: curves use mCurve, every other kind mValue. */
    struct ParticleParameter {
        core::float4 mValue{};
        ParticleCurve mCurve{};

        /**
         * The effect's user parameter the value comes from; empty for a value of its own.
         * A name the effect does not have, or of another kind, leaves mValue in place.
         */
        eastl::string mLink{};

        auto operator==( const ParticleParameter &other ) const -> bool = default;
    };

    /** Where the editor's emitter graph draws a node. The runtime ignores it; the editor lays out unplaced nodes. */
    struct ParticleGraphPosition {
        core::float2 mPosition{};
        bool mPlaced{};

        // [ x, y ], or null when unplaced.
        auto Serialize( yaml::Emitter &out ) const -> void;

        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> ParticleGraphPosition;

        auto operator==( const ParticleGraphPosition &other ) const -> bool = default;
    };

    /** A step in an emitter's stack, such as gravity or a color over life. Its values may be linked to user parameters. */
    struct ParticleModule {
        static constexpr core::u32 kMaxParameters{ 6 };

        ParticleModuleType mType{};
        bool mEnabled{ true };
        eastl::fixed_vector<ParticleParameter, kMaxParameters, false> mParameters{};

        /** Carried by the module, so the node keeps its place when the stack is reordered. */
        ParticleGraphPosition mGraph{};

        /** Clamps every parameter to its descriptor's range. */
        auto Sanitize() -> void;

        /** A linked parameter is written as `{ Parameter: <name> }`. */
        auto Serialize( yaml::Emitter &out ) const -> void;

        auto SetValue( core::u32 index, const core::float4 &value ) -> ParticleModule &;
        auto SetCurve( core::u32 index, const ParticleCurve &curve ) -> ParticleModule &;

        MKT_NODISCARD auto HasLinks() const -> bool;
        MKT_NODISCARD auto GetBool( core::u32 index ) const -> bool;
        MKT_NODISCARD auto GetFloat( core::u32 index ) const -> core::f32;
        MKT_NODISCARD auto GetOption( core::u32 index ) const -> core::u32;
        MKT_NODISCARD auto GetColor( core::u32 index ) const -> core::float4;
        MKT_NODISCARD auto GetFloat3( core::u32 index ) const -> core::float3;
        MKT_NODISCARD auto GetCurve( core::u32 index ) const -> const ParticleCurve &;

        MKT_NODISCARD auto GetDescriptor() const -> const ParticleModuleDescriptor &;

        /** A module of @p type with every parameter at its default. */
        MKT_NODISCARD static auto Create( ParticleModuleType type ) -> ParticleModule;

        /** Throws on an unknown module type or a malformed parameter. Missing parameters keep their defaults. */
        MKT_NODISCARD static auto Deserialize( const yaml::Node &node ) -> ParticleModule;

        auto operator==( const ParticleModule &other ) const -> bool = default;
    };

    /** The instance-local random stream: xorshift32, repeatable per seed without locks. */
    struct ParticleRandom {
        core::u32 mState{ 1 };

        MKT_NODISCARD auto Next() -> core::f32;            // [0, 1)
        MKT_NODISCARD auto Signed() -> core::f32;          // [-1, 1)
    };

    /** What the particle spawn stack builds before the emitter transform is applied. */
    struct ParticleSpawnState {
        Particle mParticle{};

        /** Emitter-local placement; the shape module writes them, the velocity module reads them. */
        core::float3 mLocalPosition{};
        core::float3 mLocalDirection{ 0.0f, 1.0f, 0.0f };
        core::f32 mSpeed{};

        /** The surface it was born on; zero away from any. */
        core::float3 mLocalNormal{};

        /**
         * The component's mesh, for the mesh location module; null without one. The water crests
         * module finds its crests here too.
         */
        const ParticleMeshPose *mMesh{};

        /** A module can refuse the particle: there may be no crest to be born on. */
        bool mIsBorn{ true };
    };

    /** Runs one particle-spawn module. */
    auto EvaluateParticleSpawnModule( const ParticleModule &module, ParticleSpawnState &state, ParticleRandom &random ) -> void;

    /** Runs one particle-update module for one step of @p timeStep seconds ( 0 right after spawn ). */
    auto EvaluateParticleUpdateModule( const ParticleModule &module, Particle &particle, core::f32 timeStep ) -> void;

}// namespace mikoto::particles

#endif// MIKOTO_PARTICLES_PARTICLE_MODULES_HH
