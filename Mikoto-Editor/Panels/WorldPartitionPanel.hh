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

#ifndef MIKOTO_PANELS_WORLD_PARTITION_PANEL_HH
#define MIKOTO_PANELS_WORLD_PARTITION_PANEL_HH

#include <EASTL/string.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Panels/Panel.hh>

namespace mikoto::editor {

    struct EditorState;

    /** What the World Partition panel is made with. */
    struct WorldPartitionPanelCreateInfo {
        EditorState *mState{};

        eastl::string mGroup{ "Other" };
        bool mIsToggleable{ true };
    };

    /** World partition: the grid and streaming distances of the active scene,
     * a top-down preview of the cells the camera would load, and live statistics in Play.
     * The editor itself keeps the whole scene loaded; only Play and the runtime stream.
     * Cooking saves the scene and writes its cells to files the runtime reads on workers.
     */
    class WorldPartitionPanel final : public Panel {
    public:
        explicit WorldPartitionPanel( const WorldPartitionPanelCreateInfo &info );

        auto OnRender( core::f32 timeStep ) -> void override;

        ~WorldPartitionPanel() override = default;

    private:
        // [Internal usage]
        auto DrawCook() -> void;
        auto DrawGrovePictures() -> void;
        auto DrawPreview() -> void;
        auto DrawSettings() -> void;
        auto DrawStatistics() -> void;

    private:
        EditorState *mEditorState{};
        eastl::string mCookStatus{};
        bool mPreview{ true };
    };
}// namespace mikoto::editor

#endif// MIKOTO_PANELS_WORLD_PARTITION_PANEL_HH
