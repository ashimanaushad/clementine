#include "keymap.h"

static void set_action(ModalAction *action, ModalActionType type, char ch)
{
    action->type = type;
    action->ch = ch;
}

static void translate_normal(const KeyEvent *event, ModalAction *action)
{
    if (event->type == KEY_EVENT_CHAR) {
        switch (event->code) {
            case 'i':
                set_action(action, MODAL_ACTION_ENTER_INSERT, '\0');
                break;
            case ':':
                set_action(action, MODAL_ACTION_ENTER_COMMAND, '\0');
                break;
            case 'h':
                set_action(action, MODAL_ACTION_MOVE_LEFT, '\0');
                break;
            case 'l':
                set_action(action, MODAL_ACTION_MOVE_RIGHT, '\0');
                break;
            case 'j':
                set_action(action, MODAL_ACTION_MOVE_DOWN, '\0');
                break;
            case 'k':
                set_action(action, MODAL_ACTION_MOVE_UP, '\0');
                break;
            case 'q':
                set_action(action, MODAL_ACTION_QUIT, '\0');
                break;
            default:
                break;
        }
        return;
    }

    switch (event->type) {
        case KEY_EVENT_LEFT:
            set_action(action, MODAL_ACTION_MOVE_LEFT, '\0');
            break;
        case KEY_EVENT_RIGHT:
            set_action(action, MODAL_ACTION_MOVE_RIGHT, '\0');
            break;
        case KEY_EVENT_UP:
            set_action(action, MODAL_ACTION_MOVE_UP, '\0');
            break;
        case KEY_EVENT_DOWN:
            set_action(action, MODAL_ACTION_MOVE_DOWN, '\0');
            break;
        default:
            break;
    }
}

static void translate_insert(const KeyEvent *event, ModalAction *action)
{
    if (event->type == KEY_EVENT_CHAR) {
        if (event->code >= 32 && event->code <= 126) {
            set_action(action, MODAL_ACTION_INSERT_CHAR,
                       (char)event->code);
        }
        return;
    }

    switch (event->type) {
        case KEY_EVENT_ESCAPE:
            set_action(action, MODAL_ACTION_ENTER_NORMAL, '\0');
            break;
        case KEY_EVENT_ENTER:
            set_action(action, MODAL_ACTION_INSERT_NEWLINE, '\0');
            break;
        case KEY_EVENT_BACKSPACE:
            set_action(action, MODAL_ACTION_DELETE_BACKWARD, '\0');
            break;
        case KEY_EVENT_LEFT:
            set_action(action, MODAL_ACTION_MOVE_LEFT, '\0');
            break;
        case KEY_EVENT_RIGHT:
            set_action(action, MODAL_ACTION_MOVE_RIGHT, '\0');
            break;
        case KEY_EVENT_UP:
            set_action(action, MODAL_ACTION_MOVE_UP, '\0');
            break;
        case KEY_EVENT_DOWN:
            set_action(action, MODAL_ACTION_MOVE_DOWN, '\0');
            break;
        default:
            break;
    }
}

static void translate_command(const KeyEvent *event, ModalAction *action)
{
    if (event->type == KEY_EVENT_CHAR) {
        if (event->code >= 32 && event->code <= 126) {
            set_action(action, MODAL_ACTION_COMMAND_APPEND,
                       (char)event->code);
        }
        return;
    }

    switch (event->type) {
        case KEY_EVENT_ESCAPE:
            set_action(action, MODAL_ACTION_COMMAND_CANCEL, '\0');
            break;
        case KEY_EVENT_ENTER:
            set_action(action, MODAL_ACTION_COMMAND_SUBMIT, '\0');
            break;
        case KEY_EVENT_BACKSPACE:
            set_action(action, MODAL_ACTION_COMMAND_BACKSPACE, '\0');
            break;
        default:
            break;
    }
}

KeymapResult keymap_translate(KeymapMode mode, const KeyEvent *event,
                              ModalAction *out_action)
{
    if (out_action == NULL) {
        return KEYMAP_ERR_ARGUMENT;
    }
    set_action(out_action, MODAL_ACTION_NONE, '\0');
    if (event == NULL || mode < KEYMAP_MODE_NORMAL ||
        mode > KEYMAP_MODE_COMMAND || event->type < KEY_EVENT_NONE ||
        event->type > KEY_EVENT_RESIZE) {
        return KEYMAP_ERR_ARGUMENT;
    }

    if (event->type == KEY_EVENT_RESIZE) {
        set_action(out_action, MODAL_ACTION_RESIZE, '\0');
        return KEYMAP_OK;
    }

    switch (mode) {
        case KEYMAP_MODE_NORMAL:
            translate_normal(event, out_action);
            break;
        case KEYMAP_MODE_INSERT:
            translate_insert(event, out_action);
            break;
        case KEYMAP_MODE_COMMAND:
            translate_command(event, out_action);
            break;
        default:
            return KEYMAP_ERR_ARGUMENT;
    }
    return KEYMAP_OK;
}
