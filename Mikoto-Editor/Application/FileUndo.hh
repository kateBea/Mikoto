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

#ifndef MIKOTO_APPLICATION_FILE_UNDO_HH
#define MIKOTO_APPLICATION_FILE_UNDO_HH

#include <filesystem>

#include <EASTL/functional.h>

#include <Application/UndoHistory.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    /**
     * @brief Where removed Content Browser items go instead of being deleted ( phase 43k ).
     *
     * A new folder per removal under the asset folder's reserved cache folder, which the
     * Content Browser never shows: <assets>/.cache/Trash/<id>/<path relative to assets>.
     */
    MKT_NODISCARD auto MakeTrashPath( const std::filesystem::path &assets, const std::filesystem::path &item ) -> std::filesystem::path;

    /**
     * @brief Moves a file or folder, creating the destination's parents.
     * @throws std::runtime_error when the source is missing or the destination exists:
     * a move never overwrites anything.
     */
    auto MoveItem( const std::filesystem::path &from, const std::filesystem::path &to ) -> void;

    /**
     * One file operation: an item moved between two paths. Undo moves it back, redo moves it
     * again. Removal moves to the trash; creation is recorded as a move out of the trash, so
     * its undo moves the new item into the trash; renaming is a move within its folder.
     */
    class MoveFileCommand final : public IUndoCommand {
    public:
        MoveFileCommand( std::filesystem::path from, std::filesystem::path to, eastl::function<void()> changed );

        auto Undo( EditorState &state ) -> void override;
        auto Redo( EditorState &state ) -> void override;

        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return { .mKind = UndoDocumentKind::eFiles }; }
        MKT_NODISCARD auto GetMemorySize() const -> core::usize override;

    private:
        std::filesystem::path mFrom{};
        std::filesystem::path mTo{};

        // Refreshes the Content Browser after a move.
        eastl::function<void()> mChanged{};
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_FILE_UNDO_HH
