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
// Hair and fur on an entity. The groom comes from a cooked .mkgroom file or one of
// the procedural generators; it is simulated on the GPU ( guides ), drawn as strands in raster
// views and traced as DOTS strips with the Chiang hair BSDF in the path tracer.
// =================================================

#ifndef MIKOTO_SCENE_COMPONENTS_GROOM_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_GROOM_COMPONENT_HH

#include <atomic>

#include <EASTL/shared_ptr.h>
#include <EASTL/string.h>

#include <Assets/Groom.hh>
#include <Assets/GroomCards.hh>

#include <Core/Core.hh>
#include <Core/Serializer.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::yaml {
    class Emitter;
    class Node;
}// namespace mikoto::yaml

namespace mikoto::scene {
    class MeshComponent;

    /** Where the hair comes from. */
    enum class GroomSource : core::u8 {
        eHairCap, /**< procedural hair on a sphere ( a head ) of mCapRadius */
        eFur,    /**< procedural fur on the entity's mesh */
        eFile,   /**< a cooked .mkgroom ( Alembic curves imported in the editor ) */
        eCount
    };

    /** Fibre optics of the Chiang hair model ( PBRT v4, 9.9 ). Absorption comes from melanin
     * concentrations ( d'Eon et al. 2011 ) or, with mUseColor, from a target colour.
     */
    struct GroomAppearance {
        // Pigment.
        core::f32 mEumelanin{ 1.3f };   /**< 0.3 blond, 1.3 brown, 8 black */
        core::f32 mPheomelanin{ 0.0f }; /**< red hair */

        // Colour instead of pigment.
        bool mUseColor{};
        core::float3 mColor{ 0.35f, 0.2f, 0.1f };

        // Fibre surface.
        core::f32 mLongitudinalRoughness{ 0.3f }; /**< beta_m */
        core::f32 mAzimuthalRoughness{ 0.3f };   /**< beta_n */
        core::f32 mCuticleTilt{ 2.0f };          /**< alpha, degrees */
        core::f32 mIndexOfRefraction{ 1.55f };

        MKT_NODISCARD auto operator==( const GroomAppearance &other ) const -> bool = default;
    };

    /** Guide simulation: Verlet integration with length, local-shape and global-shape constraints. */
    struct GroomSimulation {
        bool mEnabled{ true };

        core::f32 mDamping{ 0.03f };        /**< velocity lost per step */
        core::f32 mLocalStiffness{ 0.5f };  /**< keeps each segment's rest bend relative to its parent */
        core::f32 mGlobalStiffness{ 0.2f }; /**< pulls points near the root toward their rest pose; tips stay free */

        // Forces.
        core::f32 mGravity{ 1.0f };         /**< scales world gravity */
        core::f32 mWind{ 1.0f };            /**< scales the world wind field */

        core::u32 mIterations{ 4 };
        core::f32 mCollisionRadius{};       /**< a sphere around the entity's origin, in groom space; 0 for none */

        MKT_NODISCARD auto operator==( const GroomSimulation &other ) const -> bool = default;
    };

    /** Strand level of detail ( Huang et al. 2025, UE5 groom LOD ): far away, fewer and wider
     * strands keep the same coverage.
     */
    struct GroomLod {
        bool mEnabled{ true };
        core::f32 mStrandPixels{ 0.25f };    /**< projected strand width below which strands are dropped */
        core::f32 mMinimumFraction{ 0.05f }; /**< the fewest strands drawn, as a fraction */

        MKT_NODISCARD auto operator==( const GroomLod &other ) const -> bool = default;
    };

    /** Hair as ribbons with a picture of its strands, where it is small on screen. */
    struct GroomCardSettings {
        bool mEnabled{ true };
        core::f32 mScreenSize{ 0.12f }; /**< the groom's height on screen below which cards take over, as a share of it */
        asset::GroomCardShape mShape{};

        MKT_NODISCARD auto operator==( const GroomCardSettings &other ) const -> bool = default;
    };

    /** Hair or fur on an actor. */
    class GroomComponent : public core::RevisionTracked {
    public:
        GroomComponent() = default;

        /** Shape changes regenerate the groom; appearance, simulation and LOD do not. */
        auto SetSource( GroomSource source ) -> void;
        auto SetShape( const asset::GroomShape &shape ) -> void;
        auto SetCapRadius( core::f32 radius ) -> void;
        auto SetFile( const filesystem::Path &file ) -> void;
        auto SetFittedToHead( bool fitted ) -> void;
        auto SetAppearance( const GroomAppearance &appearance ) -> void;
        /** A surface material whose color and roughness the strands take instead of the appearance's. Its graph knows
         * where on a strand it is ( Strand Position, Strand Random, Strand Length ), and its textures lie on the scalp. */
        auto SetMaterial( const filesystem::Path &material ) -> void;
        auto SetSimulation( const GroomSimulation &simulation ) -> void;
        auto SetLod( const GroomLod &lod ) -> void;
        auto SetCards( const GroomCardSettings &cards ) -> void;

        auto Serialize( yaml::Emitter &out ) const -> void;
        auto Deserialize( const yaml::Node &node ) -> void;

        MKT_NODISCARD auto GetSource() const -> GroomSource { return mSource; }
        MKT_NODISCARD auto GetCapRadius() const -> core::f32 { return mCapRadius; }
        MKT_NODISCARD auto GetFile() const -> const filesystem::Path & { return mFile; }
        MKT_NODISCARD auto GetShape() const -> const asset::GroomShape & { return mShape; }

        /** A groom file is drawn where it was authored ( on its character ), or fitted onto a
         * head of the cap radius at the entity's origin, like a generated hair cap.
         */
        MKT_NODISCARD auto IsFittedToHead() const -> bool { return mFitToHead; }
        MKT_NODISCARD auto GetAppearance() const -> const GroomAppearance & { return mAppearance; }
        MKT_NODISCARD auto GetMaterial() const -> const filesystem::Path & { return mMaterial; }
        MKT_NODISCARD auto GetSimulation() const -> const GroomSimulation & { return mSimulation; }
        MKT_NODISCARD auto GetLod() const -> const GroomLod & { return mLod; }
        MKT_NODISCARD auto GetCards() const -> const GroomCardSettings & { return mCards; }

        /** Changes with the strands themselves ( source, shape, file ), not with appearance. */
        MKT_NODISCARD auto GetShapeRevision() const -> core::u64 { return mShapeRevision; }

    private:
        // [Internal usage]
        auto ChangeShape() -> void;

    private:
        // Where the strands come from.
        GroomSource mSource{ GroomSource::eHairCap };
        asset::GroomShape mShape{};
        core::f32 mCapRadius{ 0.11f };
        filesystem::Path mFile{};

        bool mFitToHead{};

        GroomAppearance mAppearance{};
        filesystem::Path mMaterial{};
        GroomSimulation mSimulation{};
        GroomLod mLod{};
        GroomCardSettings mCards{};

        core::u64 mShapeRevision{ 1 };
    };

    /** The strands of a GroomComponent. Runtime state, a component of its own on the same entity ( as in
     * AudioRuntime.hh ), kept by GroomSystem. */
    class GroomStrands {
    public:
        /** Builds the strands after shape changes; without any when they cannot be built ( the reason is
         * logged once ). Fur reads @p mesh. */
        auto Follow( const GroomComponent &component, const MeshComponent *mesh ) -> void;

        MKT_NODISCARD auto GetGroom() const -> const asset::GroomHandle & { return mGroom; }
        /** Its cards, once a worker has made them; none while they are switched off. */
        MKT_NODISCARD auto GetCards() const -> const asset::GroomCardsHandle & { return mCards; }

    private:
        // [Internal types]
        struct CardsJob {
            std::atomic<bool> mIsDone{};
            asset::GroomCardsHandle mCards{};
        };

    private:
        // [Internal usage]
        auto FollowCards( const GroomCardSettings &settings ) -> void;

    private:
        asset::GroomHandle mGroom{};
        core::u64 mBuiltRevision{};

        // Cards. The job is shared with its worker.
        asset::GroomCardsHandle mCards{};
        eastl::shared_ptr<CardsJob> mJob{};
        asset::GroomHandle mCardsGroom{};
        asset::GroomCardShape mCardsShape{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_GROOM_COMPONENT_HH
