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


#ifndef MIKOTO_SCENE_WORLD_TEXT_WRITER_HH
#define MIKOTO_SCENE_WORLD_TEXT_WRITER_HH

#include <chrono>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

#include <Scene/ActorMaterialFiles.hh>
#include <Scene/ComponentSerializer.hh>

namespace mikoto::scene {

    class World;

    /**
     * Writes a world as the text of a scene file, some actors at a time: a large world takes seconds, and the caller may
     * have frames to draw meanwhile. The world must stay as it is until Write returns true; actors that go are left out.
     */
    class WorldTextWriter final {
    public:
        /**
         * @param world What is written; outlives the last Write.
         * @param filename The scene file, which the text names other files from.
         * @param copyMaterials Materials get files of their own beside the scene, instead of being saved where they are,
         * and prefabs are written with everything in them: for a copy of the world that is read again at once.
         */
        WorldTextWriter( const World &world, const filesystem::Path &filename, bool copyMaterials = false );

        /**
         * Goes on where the last call stopped. On the thread that owns the world.
         * @param time Roughly how long it may take.
         * @return Whether everything is written.
         */
        MKT_NODISCARD auto Write( std::chrono::milliseconds time ) -> bool;

        /** The finished text. It no longer needs the world, so any thread may ask for it. */
        MKT_NODISCARD auto GetText() const -> eastl::string;

    private:
        // [Internal types]
        // An actor whose record is open, and which of its children comes next.
        struct OpenActor {
            core::u64 mID{};
            core::usize mNextChild{};
        };

    private:
        // [Internal usage]
        auto WriteNextRecord() -> void;
        auto OpenRecord( core::u64 id ) -> void;
        /** Only what differs from its file. */
        auto WritePrefab( const Actor &actor ) -> void;
        auto Finish() -> void;

    private:
        const World &mWorld;
        filesystem::Path mFilename{};

        yaml::Emitter mEmitter{};
        ActorMaterialFiles mMaterialFiles;
        ActorMaterialTable mMaterials{};
        bool mIsLinked{};

        // Where it is in the hierarchy.
        eastl::vector<core::u64> mRoots{};
        eastl::vector<OpenActor> mOpen{};
        core::usize mNextRoot{};
        bool mIsFinished{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_WORLD_TEXT_WRITER_HH
