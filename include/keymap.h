#ifndef CLEMENTINE_KEYMAP_H
#define CLEMENTINE_KEYMAP_H

#include <stddef.h>

typedef enum {
    KEYMAP_MODE_NORMAL = 0,
    KEYMAP_MODE_INSERT,
    KEYMAP_MODE_COMMAND
} KeymapMode;

/* Library-agnostic key categories; no terminal-library values are stored. */
typedef enum {
    KEY_EVENT_NONE = 0,
    KEY_EVENT_CHAR,
    KEY_EVENT_ESCAPE,
    KEY_EVENT_ENTER,
    KEY_EVENT_BACKSPACE,
    KEY_EVENT_LEFT,
    KEY_EVENT_RIGHT,
    KEY_EVENT_UP,
    KEY_EVENT_DOWN,
    KEY_EVENT_RESIZE
} KeyEventType;

typedef struct {
    KeyEventType type;
    /* Character code for KEY_EVENT_CHAR; ignored for every other type. */
    int code;
} KeyEvent;

typedef enum {
    MODAL_ACTION_NONE = 0,
    MODAL_ACTION_QUIT,
    MODAL_ACTION_ENTER_INSERT,
    MODAL_ACTION_ENTER_COMMAND,
    MODAL_ACTION_MOVE_LEFT,
    MODAL_ACTION_MOVE_RIGHT,
    MODAL_ACTION_MOVE_UP,
    MODAL_ACTION_MOVE_DOWN,
    MODAL_ACTION_ENTER_NORMAL,
    MODAL_ACTION_INSERT_CHAR,
    MODAL_ACTION_INSERT_NEWLINE,
    MODAL_ACTION_DELETE_BACKWARD,
    MODAL_ACTION_COMMAND_APPEND,
    MODAL_ACTION_COMMAND_BACKSPACE,
    MODAL_ACTION_COMMAND_SUBMIT,
    MODAL_ACTION_COMMAND_CANCEL,
    MODAL_ACTION_RESIZE
} ModalActionType;

typedef struct {
    ModalActionType type;
    /* Valid only for INSERT_CHAR and COMMAND_APPEND; otherwise zero. */
    char ch;
} ModalAction;

typedef enum {
    KEYMAP_OK = 0,
    KEYMAP_ERR_ARGUMENT
} KeymapResult;

/*
 * Translate one borrowed event and mode into a typed intent. This function
 * allocates no memory and never mutates a document. On success, out_action is
 * always initialized; no-op actions have type MODAL_ACTION_NONE and ch == '\0'.
 * On error, a non-NULL out_action is reset to the same no-op value.
 */
KeymapResult keymap_translate(KeymapMode mode, const KeyEvent *event,
                              ModalAction *out_action);

#endif
