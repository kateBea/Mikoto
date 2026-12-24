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

#ifndef MIKOTO_ENGINE_RUNTIME_CONSOLE_HH
#define MIKOTO_ENGINE_RUNTIME_CONSOLE_HH

#include <mutex>

#include <EASTL/deque.h>
#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>
#include <EASTL/functional.h>
#include <EASTL/string_view.h>

#include <ankerl/unordered_dense.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>

namespace mikoto::engine {

    /** How serious a line is. */
    enum class ConsoleLogLevel {
        eError,
        eInfo,
        eDebug,
        eWarning,
    };

    /** A line to add to the console. */
    struct ConsoleMessage {
        ConsoleLogLevel mLevel{};
        eastl::string mMessage{};
        eastl::string mCategory{ "Runtime" };
    };

    /** A line in the console, with when and where it came from. */
    struct ConsoleLogEntry {
        core::u64 mID{};
        ConsoleLogLevel mLevel{};

        // Text, and where it came from.
        eastl::string mText{};
        eastl::string mCategory{};
        eastl::string mTimestamp{};
        core::u64 mThreadID{};

        core::usize mMessageOffset{};
    };

    /** Settings of the console. */
    struct RuntimeConsoleCreateInfo {
        core::usize mMaxLogEntries{ 10000 };
    };

    /** The console's lines and commands. The editor's Console panel shows them; lines may come from any thread. */
    class RuntimeConsole final : public core::ServiceBase, public core::Singleton<RuntimeConsole> {
    public:
        /** A command's name and help, for lists and completion. */
        struct CommandInfo {
            eastl::string mName{};
            eastl::string mDescription{};
        };

        /** A command and what it runs. */
        struct Command {
            eastl::string mName{};
            eastl::string mDescription{};
            eastl::function<void(const eastl::vector<eastl::string>& args)> mCallback{};
        };

        explicit RuntimeConsole(const RuntimeConsoleCreateInfo& createInfo);

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        /** Adds a command, or replaces the one of that name. It is called with the words after its name. */
        auto RegisterCommand(
            const eastl::string& name,
            const eastl::string& desc,
            eastl::function<void(const eastl::vector<eastl::string>&)> callback
        ) -> void;

        auto ExecuteCommand(const eastl::string& input) -> void;

        auto Info(eastl::string_view message) -> void;
        auto Debug(eastl::string_view message) -> void;
        auto Error(eastl::string_view message) -> void;
        auto Warning(eastl::string_view message) -> void;

        auto AddLog(ConsoleMessage message) -> void;
        /**
         * Categories describe the producer, independent of severity and message
         * formatting, so the editor can filter engine and script output reliably.
         */
        auto AddLog( ConsoleLogLevel level, eastl::string_view message,
                     eastl::string_view category = "Runtime" ) -> void;

        /**
         * Copies only entries at/after nextID under the producer lock. Returns
         * the oldest retained ID so consumers can evict expired cached rows.
         */
        auto ReadLogUpdates( core::u64& nextID, eastl::vector<ConsoleLogEntry>& entries ) const -> core::u64;

        MKT_NODISCARD auto GetCommands() const -> eastl::vector<CommandInfo>;

        /**
         * Snapshot for occasional callers. Panels should consume incremental
         * updates instead of copying the entire history every frame.
         */
        MKT_NODISCARD auto GetLogs() const -> eastl::vector<eastl::string>;

        /**
         * Returns the message counts in the retained console history.
         * @returns Counts indexed by ConsoleLogLevel, independent of panel filters and visibility.
         */
        MKT_NODISCARD auto GetLogCounts() const -> eastl::array<core::usize, 4>;

    private:
        // [Internal usage]
        auto ClearLogs() -> void;
        auto RegisterDefaultCommands() -> void;

    private:
        eastl::string mName{};
        eastl::deque<ConsoleLogEntry> mLogEntries{};
        eastl::array<core::usize, 4> mLogCounts{};
        core::usize mMaxLogEntries{};
        core::u64 mNextLogID{ 1 };

        mutable std::mutex mLogRegisterMutex{};
        mutable std::mutex mCommandRegisterMutex{};
        ankerl::unordered_dense::map<eastl::string, Command> mRegisteredCommands{};
    };
}

#endif// MIKOTO_ENGINE_RUNTIME_CONSOLE_HH
