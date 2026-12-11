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

#ifndef MIKOTO_SCENE_WORLD_SERIALIZER_HH
#define MIKOTO_SCENE_WORLD_SERIALIZER_HH

#include <Core/ReferenceCounted.hh>
#include <Core/Serializer.hh>

#include <Filesystem/Path.hh>

namespace mikoto::scene {
    /** Saves and loads world files. The world itself is the ISerializable that knows
     * how to write and read its contents; this only drives it.
     */
    class WorldSerializer final : public core::ISerializer {
    public:
        auto Serialize( const core::ISerializable *serializable, const filesystem::Path &saveFilePath ) -> void override;
        auto Deserialize( const filesystem::Path &saveFilePath ) -> core::Ref<core::ISerializable> override;
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WORLD_SERIALIZER_HH
