#ifndef CLEMENTINE_UI_H
#define CLEMENTINE_UI_H

typedef enum {
    UI_OK = 0,
    UI_ERR_ARGUMENT,
    UI_ERR_LOCALE,
    UI_ERR_TERMINAL_INIT,
    UI_ERR_TERMINAL_INPUT,
    UI_ERR_TERMINAL_RENDER,
    UI_ERR_TERMINAL_SHUTDOWN,
    UI_ERR_STATE
} UiResult;

/*
 * Starts the terminal UI and acquires ncurses terminal state.
 * Ownership: no pointers are accepted or returned. The UI module owns the
 * ncurses state until ui_shutdown() is called.
 * Returns UI_OK on success. On failure, any initialized terminal state is
 * cleaned up before an error result is returned.
 */
UiResult ui_init(void);

/*
 * Restores terminal state acquired by ui_init().
 * Ownership: no pointers are accepted or returned. Safe to call more than
 * once; the first call releases the UI module's terminal state.
 */
UiResult ui_shutdown(void);

/*
 * Runs the main TUI event loop using an internally owned Editing Engine
 * document. The UI owns the document for the duration of this call.
 * Requires a successful ui_init() call. Returns UI_OK on normal quit or
 * SIGINT, and a UI_ERR_* result when input or rendering fails.
 */
UiResult ui_run(void);

#endif
