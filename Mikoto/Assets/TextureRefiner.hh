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

#ifndef MIKOTO_ASSETS_TEXTURE_REFINER_HH
#define MIKOTO_ASSETS_TEXTURE_REFINER_HH

#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <thread>

#include <EASTL/deque.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>

#include <Filesystem/Path.hh>

#include <Assets/Image.hh>

namespace mikoto::asset {

    /**
     * Compresses textures again in the background, better than an import has time for. The result
     * goes to the texture cache; the textures on screen keep their preview until they are loaded anew.
     * Uses a few threads of its own, each on one texture, so imports stay quick.
     */
    class TextureRefiner final : public core::ServiceBase {
    public:
        TextureRefiner() = default;

        auto Initialize() -> void override;
        auto Shutdown() -> void override;

        /** Queues a texture; one that waits already is not queued twice. */
        auto Add( const filesystem::Path &source, TextureKind kind ) -> void;

        /** Forgets what has not started yet. */
        auto Clear() -> void;

        ~TextureRefiner() = default;

    private:
        // [Internal types]
        struct Job {
            filesystem::Path mSource{};
            TextureKind mKind{};
        };

    private:
        // [Internal usage]
        auto Run( const std::stop_token &stop ) -> void;

    private:
        std::mutex mMutex{};
        std::condition_variable_any mWork{};
        eastl::deque<Job> mJobs{};
        eastl::vector<std::jthread> mThreads{};
    };
}

#endif// MIKOTO_ASSETS_TEXTURE_REFINER_HH
