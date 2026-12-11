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

#include <Core/Profiler.hh>

#include <Scene/World.hh>
#include <Scene/WorldSerializer.hh>

namespace mikoto::scene {
    auto WorldSerializer::Serialize( const core::ISerializable *serializable, const filesystem::Path &saveFilePath ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !serializable || saveFilePath.IsEmpty() ) {
            return;
        }

        serializable->Serialize( saveFilePath );
    }

    auto WorldSerializer::Deserialize( const filesystem::Path &saveFilePath ) -> core::Ref<core::ISerializable> {
        MKT_BEGIN_PROFILER();

        if ( saveFilePath.IsEmpty() ) {
            return core::Ref<core::ISerializable>::CreateEmpty();
        }

        core::Ref<core::ISerializable> result{ core::Ref<World>::New() };
        result->Deserialize( saveFilePath );
        return result;
    }
}// namespace mikoto::scene
