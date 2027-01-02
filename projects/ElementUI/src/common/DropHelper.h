#pragma once
// ---------------------------------------------------------------------------
// Helpers shared by the views that accept file drops (TreeView, ListView).
// ---------------------------------------------------------------------------
namespace element_ui {

// Effect the drop target will actually perform. Shift asks for a move and Ctrl for a copy,
// otherwise a move is preferred (what the shell does for a drag inside one volume). `allowed`
// narrows it down: a copy-only drag, such as one started from the notebook, only offers COPY.
inline DWORD PickDropEffect(DWORD allowed, DWORD keyState) {
    DWORD wanted = 0;
    if (keyState & MK_SHIFT) {
        wanted = DROPEFFECT_MOVE;
    } else if (keyState & MK_CONTROL) {
        wanted = DROPEFFECT_COPY;
    } else {
        wanted = (allowed & DROPEFFECT_MOVE) ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    }

    if (0 == (allowed & wanted)) {
        // The source only offers the other one, e.g. a move outside a copy-only notebook.
        wanted = (wanted == DROPEFFECT_MOVE) ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
    }
    return allowed & wanted;
}

} // namespace element_ui
