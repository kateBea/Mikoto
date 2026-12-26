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


#ifndef MIKOTO_SCENE_COMPONENTS_DESTRUCTIBLE_COMPONENT_HH
#define MIKOTO_SCENE_COMPONENTS_DESTRUCTIBLE_COMPONENT_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::asset {
    struct Fracture;
}

namespace mikoto::scene {

    /** What keeps a breakable thing from falling. */
    enum class DestructibleAnchors : core::u8 {
        eStaticContact, /**< the pieces that touch something static when the game starts */
        eBottom,        /**< its lowest pieces */
        eNone,          /**< nothing: it is a loose body from the start */
        eCount
    };

    /** What happens to loose pieces. */
    struct DebrisSettings {
        core::f32 mLifetime{ 20.0f };       /**< seconds after a piece came to rest; 0 keeps it */
        core::f32 mSmallestBody{ 0.0005f }; /**< cubic metres; smaller pieces vanish as they break off */

        MKT_NODISCARD auto operator==( const DebrisSettings & ) const -> bool = default;
    };

    /** Pieces that hold together, and where they are. */
    struct DestructibleIsland {
        core::double3 mPosition{}; /**< of the actor's origin, as if it had moved along with them */
        core::quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        core::f32 mSize{ 1.0f }; /**< pieces that go away shrink */
        eastl::vector<core::u32> mPieces{};

        MKT_NODISCARD auto operator==( const DestructibleIsland & ) const -> bool = default;
    };

    /** What is left of a breakable thing. Scenes save it, so what broke stays broken. */
    struct DestructibleState {
        bool mIsBroken{};
        core::u32 mRevision{}; /**< changes when pieces come loose, not when they move */
        eastl::vector<core::u32> mBrokenBonds{};
        eastl::vector<DestructibleIsland> mIslands{};

        MKT_NODISCARD auto operator==( const DestructibleState & ) const -> bool = default;
    };

    /**
     * Something that breaks. Its mesh was cut into pieces beforehand ( asset::Fracture ); they stand for its colliders,
     * too. While it is whole the actor's own mesh is drawn. Hits break the bonds between pieces, and so does weight
     * where that is wanted.
     */
    struct DestructibleComponent {
        filesystem::Path mFracture{};
        filesystem::Path mInsideMaterial{}; /**< empty: the material of the outside */
        bool mIncludesChildren{};           /**< the pieces replace the meshes of the actors under it, too */

        // How strong it is.
        core::f32 mDensity{ 2400.0f };      /**< kilograms per cubic metre */
        core::f32 mStrength{ 2.0e6f };      /**< pascals that a bond bears when it is pulled or sheared */
        core::f32 mInnerStrength{ 2.0f };   /**< how much stronger the bonds inside of large pieces are, per level */
        core::f32 mHitSpeed{ 2.0f };        /**< metres per second below which touching it does nothing */
        core::f32 mHitRadius{ 0.4f };       /**< metres around a hit that take its energy */
        bool mUsesStress{};                 /**< breaks under weight as well */
        DestructibleAnchors mAnchors{ DestructibleAnchors::eStaticContact };

        // Its surface.
        core::f32 mFriction{ 0.6f };
        core::f32 mRestitution{ 0.05f };

        DebrisSettings mDebris{};

        // Prefabs that appear where something happens: dust, a sound, a decal.
        filesystem::Path mBreakEffect{};    /**< where pieces come loose */
        filesystem::Path mHitEffect{};      /**< where a hit only left its mark */
        core::f32 mEffectSeconds{ 6.0f };   /**< until they are removed */

        DestructibleState mState{};

        // Runtime only.
        core::f32 mSpread{};                /**< the editor shows the pieces apart; 0 shows the actor's own mesh */

        auto Sanitize() -> void;

        /** Makes it whole again. */
        auto Repair() -> void;

        /** The pieces, read when the path changes; null without a file, or when it is damaged. */
        MKT_NODISCARD auto GetFracture() const -> const eastl::shared_ptr<const asset::Fracture> &;

        /** Reads the file again when it has changed. */
        auto ReloadFracture() -> void;

        /** Settings and what broke, without what is runtime only. */
        MKT_NODISCARD auto HasSameSettings( const DestructibleComponent &other ) const -> bool;

    private:
        // What GetFracture read.
        mutable filesystem::Path mLoadedPath{};
        mutable eastl::shared_ptr<const asset::Fracture> mLoaded{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_COMPONENTS_DESTRUCTIBLE_COMPONENT_HH
