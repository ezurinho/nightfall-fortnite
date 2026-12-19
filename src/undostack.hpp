#pragma once

#include <string>
#include <vector>

// 1.7: pure undo/redo stack for menu settings edits (Ctrl+Z / Ctrl+Y).
// States are opaque strings (the serialized settings JSON); this header has
// no ImGui or settings dependency so it can be unit tested directly.
namespace undo {

struct Stack {
    std::vector<std::string> undoStates;
    std::vector<std::string> redoStates;
    std::string committed; // last state known to be committed
    size_t limit = 64;

    void reset(const std::string& state)
    {
        undoStates.clear();
        redoStates.clear();
        committed = state;
    }

    // Call once per frame with the state after the frame's edits. When the
    // value differs from the last committed state, the previous state is
    // pushed onto the undo stack and the redo stack is invalidated.
    void commit(const std::string& current)
    {
        if (current == committed) return;
        if (!committed.empty()) {
            undoStates.push_back(committed);
            // Trim in a loop: a lowered limit may need several erases.
            while (undoStates.size() > limit && !undoStates.empty())
                undoStates.erase(undoStates.begin());
        }
        committed = current;
        redoStates.clear();
    }

    // Moves the current state onto the opposite stack and returns the state to
    // restore. Returns false and leaves everything untouched when empty.
    bool step(std::string& current, bool redo)
    {
        std::vector<std::string>& from = redo ? redoStates : undoStates;
        std::vector<std::string>& to = redo ? undoStates : redoStates;
        if (from.empty()) return false;
        to.push_back(current);
        current = from.back();
        from.pop_back();
        committed = current;
        return true;
    }
};

} // namespace undo
