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

#ifndef MIKOTO_EDITOR_APPLICATION_CHARACTER_PREVIEW_HH
#define MIKOTO_EDITOR_APPLICATION_CHARACTER_PREVIEW_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <imgui.h>

#include <ankerl/unordered_dense.h>

#include <entt/entt.hpp>

#include <Animation/Animator.hh>

#include <Application/ViewGrid.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/Material.hh>

#include <Math/Bounds.hh>

#include <Graphics/Core/SceneRenderer.hh>

#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    /** How a CharacterPreview shows its model. */
    struct PreviewLook {
        graphics::FinalImageType mImage{ graphics::FinalImageType::eTonemap_Output };
        eastl::optional<core::u32> mLod{}; /**< the level of detail of all of it; empty has each mesh choose, as in a scene */
        core::u32 mHighlighted{};          /**< an entity of the preview's world, zero for none */

        bool mHasGrid{ true };
        bool mHasFillLights{}; /**< two weak lamps on the sides that the sun doesn't reach */
        bool mHasWireframe{};
        bool mHasCheckers{}; /**< one checkered material on everything, to see its texture coordinates */

        MKT_NODISCARD auto operator==( const PreviewLook & ) const -> bool = default;
    };

    /** A character, or any other model, in a small world of its own, on a floor under a lamp. Drag to look
     * around it, turn the wheel to come closer. Handles are drawn on top of it afterwards. */
    class CharacterPreview final {
    public:
        CharacterPreview();

        /** Shows another model; an empty path shows none. */
        auto SetModel( const filesystem::Path &path ) -> void;
        /** Shows the same one again, as it was imported since. */
        auto Reload() -> void;

        auto SetLook( const PreviewLook &look ) -> void;
        /** Goes around the model by some degrees. */
        auto Turn( core::f32 degrees ) -> void;

        /** Moves the character on by @p seconds and draws it. */
        auto Draw( ImVec2 size, core::f32 seconds ) -> void;

        /** Draws the first skeleton over the picture, @p selected in another color. */
        auto DrawBones( core::i32 selected ) const -> void;
        /** The joint under the pointer; -1 for none. */
        MKT_NODISCARD auto FindBoneUnderPointer() const -> core::i32;

        /** Sends a goal of the character's rig to a point of the model, and back to the animation. */
        auto SetGoal( eastl::string_view name, const core::float3 &point ) -> void;
        auto ClearGoal( eastl::string_view name ) -> void;
        /** Where a goal was sent; nothing for one that follows the animation. */
        MKT_NODISCARD auto GetGoal( eastl::string_view name ) const -> eastl::optional<core::float3>;

        /** A capsule between two points of the model, as its outline. */
        auto DrawCapsule( const core::float3 &start, const core::float3 &end, core::f32 radius, ImU32 color ) const -> void;

        /** A round handle at a point of the model that is dragged across the view.
         * @return Whether it moved. */
        MKT_NODISCARD auto DragHandle( core::cstr id, core::float3 &point, ImU32 color, core::cstr label ) -> bool;

        /** Where a point of the model is on screen; nothing for one behind the camera. */
        MKT_NODISCARD auto Project( const core::float3 &point ) const -> eastl::optional<ImVec2>;

        /** The model's box, as its edges. */
        auto DrawBox( ImU32 color ) const -> void;
        /** Of the whole model; not valid until its meshes are there. */
        MKT_NODISCARD auto GetBounds() const -> math::Bounds;

        /** The model is an actor in it, with one below for each part. Null before the first Draw. */
        MKT_NODISCARD auto GetWorld() -> scene::World *;
        /** A part's own material, also while all show the checkered one. */
        MKT_NODISCARD auto GetMaterial( entt::entity part ) const -> material::MaterialHandle;

        /** Null until the model is loaded, and for one without a skeleton. */
        MKT_NODISCARD auto GetAnimator() -> animation::Animator *;
        MKT_NODISCARD auto GetAnimator() const -> const animation::Animator *;
        MKT_NODISCARD auto GetModelPath() const -> const filesystem::Path &;
        MKT_NODISCARD auto IsHovered() const -> bool;

        ~CharacterPreview();

    private:
        // [Internal usage]
        auto Initialize() -> void;
        auto CreateFillLight( const core::float3 &direction, core::f32 intensity ) -> void;
        auto ApplyLook() -> void;
        auto UpdateMaterials() -> void;
        auto Frame() -> void;
        MKT_NODISCARD auto FindAnimatorComponent() const -> scene::AnimatorComponent *;
        auto PlaceCamera( ImVec2 size ) -> void;
        auto DrawMessage( const eastl::string &text ) const -> void;

    private:
        eastl::unique_ptr<scene::World> mWorld{};
        eastl::unique_ptr<graphics::ISceneRenderer> mRenderer{};
        ViewGrid mGrid{};
        scene::SceneCamera mCamera{};

        PreviewLook mLook{};
        bool mIsLookApplied{};
        eastl::vector<core::u64> mFillLights{};

        // The checkered material, and those it stands in for.
        material::MaterialHandle mCheckers{};
        ankerl::unordered_dense::map<entt::entity, material::MaterialHandle> mOwnMaterials{};

        filesystem::Path mModelPath{};
        core::u64 mCharacter{};
        core::i32 mFramesToFit{};

        // The view: around a point in the character's middle.
        core::float3 mTarget{ 0.0f, 0.9f, 0.0f };
        core::f32 mYaw{ 25.0f };
        core::f32 mPitch{ 12.0f };
        core::f32 mDistance{ 3.5f };

        // Where the picture is on screen.
        ImVec2 mOrigin{};
        ImVec2 mSize{};
        bool mHovered{};
        eastl::string mError{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_CHARACTER_PREVIEW_HH
