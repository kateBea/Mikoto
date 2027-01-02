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

#ifndef MIKOTO_APPLICATION_VIEW_GRID_HH
#define MIKOTO_APPLICATION_VIEW_GRID_HH

#include <EASTL/shared_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Graphics/Core/SceneRenderer.hh>

namespace mikoto::editor {

    /** Where a view's grid lies. */
    enum class GridPlane : core::u8 {
        eGround, /**< X and Z */
        eFront,  /**< X and Y, for flat games */
    };

    /** How a view's grid looks. */
    struct GridLook {
        core::f32 mCellSize{ 1.0f };
        core::f32 mOpacity{ 1.0f };
        core::f32 mLineWidth{ 1.0f };
        core::f32 mAxisWidth{ 1.5f };

        bool mShowXAxis{ true };
        bool mShowYAxis{};
        bool mShowZAxis{ true };

        auto Sanitize() -> void;

        auto operator==( const GridLook &other ) const -> bool = default;
    };

    /**
     * An endless grid in a view of the editor, which the scene covers. The renderer gets it as a feature
     * when it is made ( SceneRendererCreateInfo::AddFeature ). What is set afterwards counts from the next frame on.
     */
    class ViewGrid final {
    public:
        ViewGrid();

        auto SetShown( bool isShown ) -> void;
        auto SetPlane( GridPlane plane ) -> void;
        auto SetLook( const GridLook &look ) -> void;

        /** What draws it in a renderer's views. */
        MKT_NODISCARD auto MakeFeature() const -> graphics::ViewFeatureFactory;

    public:
        /** What the views are told. */
        struct State {
            bool mIsShown{ true };
            GridPlane mPlane{ GridPlane::eGround };
            GridLook mLook{};
        };

    private:
        eastl::shared_ptr<State> mState{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_VIEW_GRID_HH
