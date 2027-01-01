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

#ifndef MIKOTO_PANELS_HIERARCHY_PANEL_HH
#define MIKOTO_PANELS_HIERARCHY_PANEL_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <entt/signal/sigh.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Application/ScriptEditor.hh>

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetScriptSource.hh>

#include <Scene/World.hh>
#include <Scene/Actor.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    /** An actor dragged from the Hierarchy: its id. */
    inline constexpr core::cstr kEntityDragPayload{ "MIKOTO_ENTITY" };

    struct EditorState;

    /** What the Hierarchy panel is made with. */
    struct HierarchyPanelCreateInfo {
        EditorState* mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** The scene's actors as a tree. */
    class HierarchyPanel final : public Panel {
    public:
        explicit HierarchyPanel( const HierarchyPanelCreateInfo& createInfo );

        auto OnRender( float ts ) -> void override;

        /** A window of its own, which also shows while this panel doesn't. */
        auto DrawScriptEditor() -> void;
        MKT_NODISCARD auto GetScriptEditor() -> ScriptEditor&;

        /**
         * The entries of a menu that create actors: the Actor menu, and the ones of this panel.
         * @param parent What the new actor goes below; none puts it at the top of the scene.
         */
        auto DrawCreateMenu( scene::Actor* parent = nullptr ) -> void;

        /** Adds an actor without anything. */
        auto CreateEmpty( scene::Actor* parent = nullptr ) -> void;

        ~HierarchyPanel() override = default;

    private:
        // [Internal types]
        enum class SortOrder {
            eIgnore,
            eNameAscending,
            eNameDescending
        };

        struct VisibleRow {
            core::u64 mEntityID{};
            core::u32 mDepth{};
        };

    private:
        // [Internal usage]
        auto BlankSpacePopupMenu() -> void;
        auto CreateGroup( scene::Actor* container = nullptr ) -> void;
        auto BuildVisibleRows() -> void;
        auto ObserveScene() -> void;
        auto OnHierarchyChanged( bool structureChanged ) -> void;
        auto BeginRename( scene::Actor& entity ) -> void;
        auto DrawRenameInput( scene::TagComponent& tag, const ImVec2& position ) -> void;
        auto DrawNodeTree( const VisibleRow& row, float rowHeight ) -> void;

        /** The row's eye, and its Static and Locked ticks. */
        auto DrawSwitches( scene::Actor& entity, bool rowHovered, bool isSelected ) -> void;
        auto DrawTagAndLayer( scene::Actor& entity, bool rowHovered, bool isSelected ) -> void;
        auto AcceptEntityDrop( core::u64 targetID ) -> void;
        /** Draws column headings, the active scene root and its visible entity rows. */
        auto DrawSceneHierarchy() -> void;

        auto OnEntityRightClickMenu( scene::Actor* entity ) -> void;

        auto DrawScripts() -> void;
        auto DrawSearchBar() -> void;
        auto DrawSearchBarItems( core::f32 width ) -> void;
        auto BuildSearchResults() -> void;
        auto RefreshProjectScripts() -> void;
        // The parts of DrawCreateMenu.
        auto CreateFlatLight( scene::Actor* parent ) -> void;
        auto CreateMusic( scene::Actor* parent ) -> void;
        auto DrawObjectMenu( scene::Actor* parent ) -> void;
        auto DrawLightMenu( scene::Actor* parent ) -> void;
        auto DrawSimulationMenu( scene::Actor* parent ) -> void;
        auto DrawAudioMenu( scene::Actor* parent ) -> void;
        auto DrawInterfaceMenu( scene::Actor* parent ) -> void;
        auto CreateText( bool isInWorld, scene::Actor* parent ) -> void;

        /** An actor with one component, named after the entry that made it. */
        template<typename Component>
        auto CreateWith( core::cstr nameKey, scene::ActorType type, scene::Actor* parent ) -> void;

        auto AddEntityWithModel( scene::Actor* root = nullptr ) -> void;
        auto AddEntityWithModel( eastl::string_view uri, scene::Actor* root = nullptr ) -> void;
        auto AddEntityWithModel( const asset::AssetRef<asset::Model>& model, scene::Actor* root = nullptr ) -> void;

        MKT_NODISCARD auto HasActiveFilter() const -> bool;

        /** What an edit in the row of @p id changes: the whole selection when it is part of it. */
        MKT_NODISCARD auto GetEditedActors( core::u64 id ) const -> eastl::vector<core::u64>;

    private:
        EditorState* mEditorState{};

        /** A window of its own: it stays while this panel is hidden. */
        ScriptEditor mScriptEditor;

        // Scripts being loaded.
        eastl::unordered_map<eastl::string, asset::AssetHandle<asset::ScriptSource>> mScriptRequests{};

        filesystem::Path mScriptDirectory{};
        eastl::vector<eastl::string> mProjectScripts{};
        eastl::string mScriptListError{};
        double mNextScriptRefresh{};

        ImGuiTextFilter mSearchFilter{};
        scene::ActorType mTypeFilter{ scene::ActorType::eCount };
        SortOrder mSortOrder{ SortOrder::eIgnore };

        ankerl::unordered_dense::set<core::u64> mSearchResults{};

        ankerl::unordered_dense::set<core::u64> mExpandedEntities{};
        ankerl::unordered_dense::set<core::u64> mVisitedEntities{};
        eastl::vector<VisibleRow> mVisibleRows{};
        eastl::vector<VisibleRow> mPendingRows{};
        ankerl::unordered_dense::map<core::u64, eastl::vector<core::u64>> mDisplayChildren{};
        // Connection is destroyed before the retained signal, including when
        // the scene itself has already been destroyed by a workspace switch.
        eastl::shared_ptr<entt::sigh<void( bool )>> mHierarchySignal{};
        entt::scoped_connection mHierarchyConnection{};
        bool mRowsDirty{ true };
        bool mSearchDirty{ true };

        core::u64 mContextEntityID{};
        core::u64 mReparentEntity{};
        core::u64 mReparentTarget{};
        bool mOpenEntityPopup{};

        core::u64 mRenameEntityID{};
        eastl::vector<char> mRenameBuffer{};
        bool mFocusRename{};

        bool mIsEntityCreateQueued{};
        scene::ActorCreateInfo mEntityCreateInfo{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_HIERARCHY_PANEL_HH
