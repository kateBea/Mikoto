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

#include <exception>

#include <EASTL/algorithm.h>

#include <Application/EditorState.hh>
#include <Application/UndoHistory.hh>

#include <Core/Profiler.hh>
#include <Logging/Logger.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    auto UndoTransaction::Touches( const UndoDocument &document ) const -> bool {
        return eastl::any_of( mCommands.begin(), mCommands.end(), [&document]( const auto &command ) {
            return command->GetDocument() == document;
        } );
    }

    auto UndoTransaction::TouchesScene() const -> bool {
        return eastl::any_of( mCommands.begin(), mCommands.end(), []( const auto &command ) {
            return command->GetDocument().mKind == UndoDocumentKind::eScene;
        } );
    }

    auto UndoHistory::Push( const EditorState &state, eastl::string_view label, eastl::unique_ptr<IUndoCommand> command ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !command || !IsRecording() ) {
            return;
        }

        if ( mOpenDepth > 0 ) {
            mOpen.mCommands.push_back( eastl::move( command ) );
            return;
        }

        UndoTransaction step{
            .mLabel = eastl::string{ label },
            .mSelectionBefore = state.mSelectedEntityIDs,
            .mSelectionAfter = state.mSelectedEntityIDs,
        };

        step.mCommands.push_back( eastl::move( command ) );
        Commit( state, eastl::move( step ) );
    }

    auto UndoHistory::BeginTransaction( const EditorState &state, eastl::string_view label ) -> void {
        if ( mOpenDepth++ > 0 ) {
            return;
        }

        mOpen = UndoTransaction{
            .mLabel = eastl::string{ label },
            .mSelectionBefore = state.mSelectedEntityIDs,
        };
    }

    auto UndoHistory::EndTransaction( const EditorState &state ) -> void {
        if ( mOpenDepth == 0 || --mOpenDepth > 0 ) {
            return;
        }

        auto step{ eastl::move( mOpen ) };
        mOpen = {};

        if ( step.mCommands.empty() || !IsRecording() ) {
            return;
        }

        step.mSelectionAfter = state.mSelectedEntityIDs;
        Commit( state, eastl::move( step ) );
    }

    auto UndoHistory::Commit( const EditorState &, UndoTransaction step ) -> void {
        MKT_BEGIN_PROFILER();

        DropRedoSteps();

        const auto now{ std::chrono::steady_clock::now() };
        step.mTime = now;
        step.mMemorySize = 0;

        for ( const auto &command: step.mCommands ) {
            step.mMemorySize += command->GetMemorySize();
        }

        // A saved point on the last step pins it: merging would hide the saved state.
        const bool lastStepSaved{ eastl::any_of( mSavedPoints.begin(), mSavedPoints.end(), [this]( const auto &point ) {
            return point.second == mIndex;
        } ) };

        if ( mIndex > 0 && !lastStepSaved && step.mCommands.size() == 1 ) {
            auto &last{ mSteps[mIndex - 1] };

            if ( last.mCommands.size() == 1 && last.mLabel == step.mLabel && now - last.mTime <= kMergeWindow &&
                 last.mCommands.front()->MergeWith( *step.mCommands.front() ) ) {
                mMemorySize -= last.mMemorySize;
                last.mMemorySize = last.mCommands.front()->GetMemorySize();
                mMemorySize += last.mMemorySize;
                last.mTime = now;
                last.mSelectionAfter = eastl::move( step.mSelectionAfter );
                ++mVersion;
                return;
            }
        }

        mMemorySize += step.mMemorySize;
        mSteps.push_back( eastl::move( step ) );
        mIndex = mSteps.size();
        EnforceLimits();
        ++mVersion;
    }

    auto UndoHistory::DropRedoSteps() -> void {
        if ( mIndex == mSteps.size() ) {
            return;
        }

        // A document saved in the discarded branch can never return to that state.
        for ( auto &[document, point]: mSavedPoints ) {
            if ( point != kLostSavedPoint && point > mIndex ) {
                point = kLostSavedPoint;
            }
        }

        for ( core::usize index{ mIndex }; index < mSteps.size(); ++index ) {
            mMemorySize -= mSteps[index].mMemorySize;
        }

        mSteps.erase( mSteps.begin() + mIndex, mSteps.end() );
    }

    auto UndoHistory::EnforceLimits() -> void {
        // Always keep the newest step, even when it alone exceeds the budget.
        while ( mSteps.size() > 1 && mIndex > 0 && ( mSteps.size() > kStepLimit || mMemorySize > kMemoryBudget ) ) {
            mMemorySize -= mSteps.front().mMemorySize;
            mSteps.erase( mSteps.begin() );
            --mIndex;

            for ( auto &[document, point]: mSavedPoints ) {
                if ( point != kLostSavedPoint ) {
                    point = point == 0 ? kLostSavedPoint : point - 1;
                }
            }
        }
    }

    auto UndoHistory::RequestUndo() -> void {
        const auto base{ mRequested ? mTargetIndex : mIndex };

        if ( mEnabled && base > 0 ) {
            mTargetIndex = base - 1;
            mRequested = true;
        }
    }

    auto UndoHistory::RequestRedo() -> void {
        const auto base{ mRequested ? mTargetIndex : mIndex };

        if ( mEnabled && base < mSteps.size() ) {
            mTargetIndex = base + 1;
            mRequested = true;
        }
    }

    auto UndoHistory::RequestIndex( core::usize index ) -> void {
        if ( mEnabled ) {
            mTargetIndex = eastl::min( index, mSteps.size() );
            mRequested = true;
        }
    }

    auto UndoHistory::ApplyRequests( EditorState &state ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mRequested ) {
            return;
        }

        mRequested = false;

        // A transaction still open belongs to a gesture in progress; undo waits for it.
        if ( !mEnabled || mOpenDepth > 0 ) {
            return;
        }

        const auto target{ eastl::min( mTargetIndex, mSteps.size() ) };

        while ( mIndex > target ) {
            ApplyStep( state, true );
        }

        while ( mIndex < target ) {
            ApplyStep( state, false );
        }
    }

    auto UndoHistory::ApplyStep( EditorState &state, bool undo ) -> void {
        MKT_BEGIN_PROFILER();

        auto &step{ mSteps[undo ? mIndex - 1 : mIndex] };
        mApplying = true;

        // Undo reverts the commands in reverse order; redo replays them in order.
        const auto count{ step.mCommands.size() };

        for ( core::usize offset{}; offset < count; ++offset ) {
            auto &command{ step.mCommands[undo ? count - 1 - offset : offset] };

            try {
                if ( undo ) {
                    command->Undo( state );
                }
                else {
                    command->Redo( state );
                }
            } catch ( const std::exception &error ) {
                MKT_CORE_LOGGER_ERROR( "{} '{}' failed: {}", undo ? "Undo" : "Redo", step.mLabel.c_str(), error.what() );
            }
        }

        mApplying = false;
        mIndex = undo ? mIndex - 1 : mIndex + 1;

        if ( step.TouchesScene() ) {
            state.SelectEntities( undo ? step.mSelectionBefore : step.mSelectionAfter );
        }

        SetNotice( undo, step.mLabel );
        ++mVersion;
    }

    auto UndoHistory::Clear() -> void {
        mSteps.clear();
        mSavedPoints.clear();
        mOpen = {};
        mOpenDepth = 0;
        mIndex = 0;
        mMemorySize = 0;
        mTargetIndex = 0;
        mRequested = false;
        ++mVersion;
    }

    auto UndoHistory::SetEnabled( bool enabled ) -> void {
        mEnabled = enabled;

        if ( !enabled ) {
            mRequested = false;
        }
    }

    auto UndoHistory::MarkSaved( const UndoDocument &document ) -> void {
        for ( auto &[saved, point]: mSavedPoints ) {
            if ( saved == document ) {
                point = mIndex;
                return;
            }
        }

        mSavedPoints.emplace_back( document, mIndex );
    }

    auto UndoHistory::IsUnsaved( const UndoDocument &document ) const -> bool {
        // A document not saved since the history began was saved at its start.
        core::usize point{};

        for ( const auto &[saved, savedPoint]: mSavedPoints ) {
            if ( saved == document ) {
                point = savedPoint;
                break;
            }
        }

        if ( point == kLostSavedPoint ) {
            return true;
        }

        const auto first{ eastl::min( point, mIndex ) };
        const auto last{ eastl::max( point, mIndex ) };

        for ( core::usize index{ first }; index < last; ++index ) {
            if ( mSteps[index].Touches( document ) ) {
                return true;
            }
        }

        return false;
    }

    auto UndoHistory::CanUndo() const -> bool {
        return mEnabled && mIndex > 0;
    }

    auto UndoHistory::CanRedo() const -> bool {
        return mEnabled && mIndex < mSteps.size();
    }

    auto UndoHistory::GetUndoLabel() const -> eastl::string_view {
        return CanUndo() ? eastl::string_view{ mSteps[mIndex - 1].mLabel } : eastl::string_view{};
    }

    auto UndoHistory::GetRedoLabel() const -> eastl::string_view {
        return CanRedo() ? eastl::string_view{ mSteps[mIndex].mLabel } : eastl::string_view{};
    }

    auto UndoHistory::SetNotice( bool undo, eastl::string_view label ) -> void {
        mNotice = MKT_LOC( undo ? "undo_notice_undo" : "undo_notice_redo" );
        mNotice += ": ";
        mNotice.append( label.data(), label.size() );
        mNoticeTime = std::chrono::steady_clock::now();
    }

    auto UndoHistory::GetNotice() const -> eastl::string_view {
        if ( mNotice.empty() || std::chrono::steady_clock::now() - mNoticeTime > kNoticeDuration ) {
            return {};
        }

        return mNotice;
    }

    ScopedUndoTransaction::ScopedUndoTransaction( UndoHistory &history, const EditorState &state, eastl::string_view label )
        : mHistory{ history }, mState{ state } {
        mHistory.BeginTransaction( mState, label );
    }

    ScopedUndoTransaction::~ScopedUndoTransaction() {
        mHistory.EndTransaction( mState );
    }
}// namespace mikoto::editor
