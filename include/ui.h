#ifndef CLEMENTINE_UI_H
#define CLEMENTINE_UI_H

/*
 * Initializes the terminal UI.
 * Returns 0 on success, -1 on failure.
 */
int ui_init(void);

/*
 * Restores the terminal to its previous state.
 * Does not allocate or transfer ownership of memory.
 */
void ui_shutdown(void);

/*
 * Runs the main TUI event loop.
 * Uses internally managed buffers.
 */
void ui_run(void);

#endif
