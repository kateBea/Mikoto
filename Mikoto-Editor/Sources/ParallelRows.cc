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

#include <glm/glm.hpp>

#include <taskflow/taskflow.hpp>

#include <Application/ParallelRows.hh>

#include <Threading/TaskService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr u32 kLeastRows{ 16 };

    // Some rows take longer than others, so there are more parts than workers.
    static constexpr u32 kPartsPerWorker{ 3 };

    auto RunRows( const u32 rows, const eastl::function<void( u32, u32 )> &work ) -> void {
        auto &tasks{ threading::TaskService::Get() };
        const u32 parts{ glm::min( rows / kLeastRows, tasks.GetWorkersCount() * kPartsPerWorker ) };

        if ( parts < 2 ) {
            work( 0, rows );
            return;
        }

        tf::Taskflow flow{};

        for ( u32 part{}; part < parts; ++part ) {
            flow.emplace( [&work, rows, part, parts] {
                work( rows * part / parts, rows * ( part + 1 ) / parts );
            } );
        }

        tasks.ExecuteTaskGraph( flow, true );
    }
}// namespace mikoto::editor
