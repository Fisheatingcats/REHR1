#pragma once

namespace heroroad {

// Temporary focus/background pauses must not overwrite the user's pause choice.
struct PauseState {
    bool manual = false;
    bool focused = true;
    bool foreground = true;
    bool paused() const { return manual || !focused || !foreground; }
    void toggleManual() { manual = !manual; }
    void resume() { manual = false; }
};

} // namespace heroroad
