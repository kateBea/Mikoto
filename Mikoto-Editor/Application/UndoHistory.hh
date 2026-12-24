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

#ifndef MIKOTO_APPLICATION_UNDO_HISTORY_HH
#define MIKOTO_APPLICATION_UNDO_HISTORY_HH

#include <chrono>

#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::editor {
    struct EditorState;

    /** What an undo step changes. Saving a document moves its saved point in the history. */
    enum class UndoDocumentKind : core::u8 {
        eScene,
        eAsset,
        eProjectSettings,
        ePreferences,
        eFiles,
    };

    /** Something that is saved on its own, such as a scene or a material. Undo knows which of them have changes. */
    struct UndoDocument {
        UndoDocumentKind mKind{ UndoDocumentKind::eScene };

        /** The asset path for eAsset; empty for the documents that exist once. */
        eastl::string mName{};

        MKT_NODISCARD friend auto operator==( const UndoDocument &, const UndoDocument & ) -> bool = default;
    };

    /**
     * One reversible change to one document.
     *
     * Commands name what they change by a stable identity ( actor GUID, asset path, file
     * path ), never by pointer: undo removes and restores actors and reloads documents.
     */
    class IUndoCommand {
    public:
        virtual auto Undo( EditorState &state ) -> void = 0;
        virtual auto Redo( EditorState &state ) -> void = 0;

        MKT_NODISCARD virtual auto GetDocument() const -> UndoDocument = 0;

        /** The bytes this command keeps alive, counted against the history budget. */
        MKT_NODISCARD virtual auto GetMemorySize() const -> core::usize = 0;

        /**
         * Folds the next command into this one ( consecutive nudges, typing in a field ).
         * @return true when @p next is now part of this command and can be discarded.
         */
        MKT_NODISCARD virtual auto MergeWith( IUndoCommand & ) -> bool { return false; }

        virtual ~IUndoCommand() = default;
    };

    /**
     * Two captured states of one document, applied by the editor that captured them.
     *
     * For documents an editor panel holds ( a graph, a collection, a material ): undo applies
     * the state from before the edit, redo the state after. @p State is the panel's capture.
     */
    template<typename State>
    class UndoSnapshotCommand final : public IUndoCommand {
    public:
        using Apply = eastl::function<void( EditorState &, const State & )>;

        UndoSnapshotCommand( UndoDocument document, State before, State after, Apply apply, core::usize memorySize )
            : mDocument{ eastl::move( document ) }, mBefore{ eastl::move( before ) }, mAfter{ eastl::move( after ) },
              mApply{ eastl::move( apply ) }, mMemorySize{ memorySize } {
        }

        auto Redo( EditorState &state ) -> void override { mApply( state, mAfter ); }
        auto Undo( EditorState &state ) -> void override { mApply( state, mBefore ); }

        MKT_NODISCARD auto GetDocument() const -> UndoDocument override { return mDocument; }
        MKT_NODISCARD auto GetMemorySize() const -> core::usize override { return sizeof( *this ) + mMemorySize; }

    private:
        UndoDocument mDocument{};
        State mBefore{};
        State mAfter{};
        Apply mApply{};
        core::usize mMemorySize{};
    };

    /** One undo step: every command of one user action, undone and redone together. */
    struct UndoTransaction {
        eastl::string mLabel{};
        eastl::vector<eastl::unique_ptr<IUndoCommand>> mCommands{};

        /** Restored with the step, so an undo shows what it changed. */
        eastl::vector<core::u64> mSelectionBefore{};
        eastl::vector<core::u64> mSelectionAfter{};

        std::chrono::steady_clock::time_point mTime{};
        core::usize mMemorySize{};

        MKT_NODISCARD auto Touches( const UndoDocument &document ) const -> bool;
        MKT_NODISCARD auto TouchesScene() const -> bool;
    };

    /**
     * The editor's single undo history, as Unreal's transaction buffer.
     *
     * Every editor change shares one linear list in the order it was made; Ctrl+Z undoes the
     * last one wherever it was made. Undo and redo are requested from shortcuts and menus and
     * applied by ApplyRequests at the start of the editor update, before the world updates,
     * so commands may remove and restore actors immediately.
     */
    class UndoHistory final {
    public:
        /** Oldest steps are dropped first once either limit is passed. */
        static constexpr core::usize kMemoryBudget{ 512ull * 1024ull * 1024ull };
        static constexpr core::usize kStepLimit{ 500 };

        /** Consecutive commands that merge ( nudges, typing ) stay one step within this time. */
        static constexpr std::chrono::milliseconds kMergeWindow{ 1000 };

        /** How long the status bar shows "Undo: ..." after a step. */
        static constexpr std::chrono::milliseconds kNoticeDuration{ 4000 };

        /**
         * Records a finished change as its own step, or into the open transaction.
         *
         * Ignored while disabled ( Play ) or while undo and redo apply commands.
         */
        auto Push( const EditorState &state, eastl::string_view label, eastl::unique_ptr<IUndoCommand> command ) -> void;

        /** Groups every command pushed until the matching End into one step. */
        auto BeginTransaction( const EditorState &state, eastl::string_view label ) -> void;
        auto EndTransaction( const EditorState &state ) -> void;

        auto RequestUndo() -> void;
        auto RequestRedo() -> void;

        /** Requests undo or redo until @p index steps are applied ( History panel ). */
        auto RequestIndex( core::usize index ) -> void;

        /** Applies requested undo and redo. Call between frames, before the world updates. */
        auto ApplyRequests( EditorState &state ) -> void;

        /** Forgets every step; called when another scene or project opens. */
        auto Clear() -> void;

        /** Play disables recording and undo; its changes are discarded on Stop. */
        auto SetEnabled( bool enabled ) -> void;

        /** Moves @p document's saved point to the current step. */
        auto MarkSaved( const UndoDocument &document ) -> void;

        /** True when a step between the saved point and the current one changed @p document. */
        MKT_NODISCARD auto IsUnsaved( const UndoDocument &document ) const -> bool;

        MKT_NODISCARD auto CanUndo() const -> bool;
        MKT_NODISCARD auto CanRedo() const -> bool;
        MKT_NODISCARD auto GetUndoLabel() const -> eastl::string_view;
        MKT_NODISCARD auto GetRedoLabel() const -> eastl::string_view;

        MKT_NODISCARD auto IsEnabled() const -> bool { return mEnabled; }
        MKT_NODISCARD auto IsApplying() const -> bool { return mApplying; }
        MKT_NODISCARD auto IsRecording() const -> bool { return mEnabled && !mApplying; }

        MKT_NODISCARD auto GetSteps() const -> const eastl::vector<UndoTransaction> & { return mSteps; }

        /** The number of applied steps; the next undo reverts step GetIndex() - 1. */
        MKT_NODISCARD auto GetIndex() const -> core::usize { return mIndex; }
        MKT_NODISCARD auto GetMemorySize() const -> core::usize { return mMemorySize; }

        /** Increments on every push, undo, redo and clear, so recorders can drop stale snapshots. */
        MKT_NODISCARD auto GetVersion() const -> core::u64 { return mVersion; }

        /** The "Undo: ..." line for the status bar, or empty once it has expired. */
        MKT_NODISCARD auto GetNotice() const -> eastl::string_view;

    private:
        // [Internal constants]

        // A document's saved point that undo can no longer reach ( dropped or overwritten ).
        static constexpr core::usize kLostSavedPoint{ ~core::usize{} };

    private:
        // [Internal usage]
        auto DropRedoSteps() -> void;
        auto EnforceLimits() -> void;
        auto ApplyStep( EditorState &state, bool undo ) -> void;
        auto SetNotice( bool undo, eastl::string_view label ) -> void;
        auto Commit( const EditorState &state, UndoTransaction step ) -> void;

    private:
        eastl::vector<UndoTransaction> mSteps{};
        core::usize mIndex{};
        core::usize mMemorySize{};
        core::u64 mVersion{};

        // Open transactions nest; the outermost one becomes the step.
        UndoTransaction mOpen{};
        core::u32 mOpenDepth{};

        // Saved points of documents that were saved after the history began.
        eastl::vector<eastl::pair<UndoDocument, core::usize>> mSavedPoints{};

        // Requested index; applied between frames.
        core::usize mTargetIndex{};
        bool mRequested{};

        bool mEnabled{ true };
        bool mApplying{};

        eastl::string mNotice{};
        std::chrono::steady_clock::time_point mNoticeTime{};
    };

    /** Groups the commands pushed during its lifetime into one undo step. */
    class ScopedUndoTransaction final {
    public:
        ScopedUndoTransaction( UndoHistory &history, const EditorState &state, eastl::string_view label );

        ScopedUndoTransaction( const ScopedUndoTransaction & ) = delete;

        auto operator=( const ScopedUndoTransaction & ) -> ScopedUndoTransaction & = delete;

        ~ScopedUndoTransaction();

    private:
        UndoHistory &mHistory;
        const EditorState &mState;
    };
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_UNDO_HISTORY_HH
