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


#ifndef MIKOTO_MULTIPLAYER_PACKED_JSON_HH
#define MIKOTO_MULTIPLAYER_PACKED_JSON_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Multiplayer/ByteStream.hh>

namespace mikoto::multiplayer {

    /** What scripts save, call and press is JSON text. On its way it is MessagePack ( https://msgpack.org ), with fractions
     * in 32 bits.
     * @return Nothing for text that is no JSON.
     */
    MKT_NODISCARD auto PackJson( eastl::string_view text ) -> Bytes;

    /** The text again; nothing for bytes that make no sense. */
    MKT_NODISCARD auto UnpackJson( ByteView bytes ) -> eastl::optional<eastl::string>;

    /** Whether two texts say the same, up to small differences between fractions. */
    MKT_NODISCARD auto IsAlmostSameJson( eastl::string_view a, eastl::string_view b ) -> bool;

}// namespace mikoto::multiplayer

#endif// MIKOTO_MULTIPLAYER_PACKED_JSON_HH
