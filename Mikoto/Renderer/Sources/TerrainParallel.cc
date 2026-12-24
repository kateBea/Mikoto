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

#include <taskflow/taskflow.hpp>

#include <Renderer/Terrain/TerrainParallel.hh>

#include <Threading/TaskService.hh>

namespace mikoto::renderer {

    // Fewer rows than this aren't worth a task.
    static constexpr core::u32 kSmallestPart{ 16 };

    auto ForRows( const core::u32 rows, const eastl::function<void( core::u32 first, core::u32 end )> &work ) -> void {
        auto *tasks{ threading::TaskService::GetPtr() };
        const core::u32 parts{ tasks ? eastl::min( tasks->GetWorkersCount(), rows / kSmallestPart ) : 1u };

        if ( parts < 2 ) {
            work( 0, rows );
            return;
        }

        tf::Taskflow flow{};

        for ( core::u32 part{}; part < parts; ++part ) {
            flow.emplace( [&work, first = rows * part / parts, end = rows * ( part + 1 ) / parts] {
                work( first, end );
            } );
        }

        tasks->ExecuteTaskGraph( flow, true );
    }
}// namespace mikoto::renderer
