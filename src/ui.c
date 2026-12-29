#include <locale.h>
#include <ncurses.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cursor.h"
#include "engine.h"
#include "keymap.h"
#include "ui.h"
extern volatile sig_atomic_t interrupted;


#define MAX_COMMAND 64
#define STATUS_CAPACITY 128

static int terminal_initialized;

static UiResult read_input_event(KeyEvent *event)
{
    int character;

    if (event == NULL) {
        return UI_ERR_ARGUMENT;
    }

    event->type = KEY_EVENT_NONE;
    event->code = 0;

    character = getch();

    if (character == ERR) {
        return UI_ERR_TERMINAL_INPUT;
    }

    switch (character) {
        case KEY_RESIZE:
            event->type = KEY_EVENT_RESIZE;
            break;

        case 27:
            event->type = KEY_EVENT_ESCAPE;
            break;

        case '\n':
        case '\r':
        case KEY_ENTER:
            event->type = KEY_EVENT_ENTER;
            break;

        case KEY_BACKSPACE:
        case 127:
        case 8:
            event->type = KEY_EVENT_BACKSPACE;
            break;

        case KEY_LEFT:
            event->type = KEY_EVENT_LEFT;
            break;

        case KEY_RIGHT:
            event->type = KEY_EVENT_RIGHT;
            break;

        case KEY_UP:
            event->type = KEY_EVENT_UP;
            break;

        case KEY_DOWN:
            event->type = KEY_EVENT_DOWN;
            break;

        default:
            if (character >= 0 && character <= 255) {
                event->type = KEY_EVENT_CHAR;
                event->code = character;
            }
            break;
    }

    return UI_OK;
}
static UiResult offset_to_position(const char *text, size_t length,
                                   size_t offset, size_t *line,
                                   size_t *column)
{
    if (text == NULL || line == NULL || column == NULL || offset > length) {
        return UI_ERR_ARGUMENT;
    }

    *line = 0;
    *column = 0;

    for (size_t index = 0; index < offset; index++) {
        if (text[index] == '\n') {
            (*line)++;
            *column = 0;
        } else {
            (*column)++;
        }
    }

    return UI_OK;
}

static UiResult restore_terminal(void)
{
    int result;

    if (!terminal_initialized) {
        return UI_OK;
    }

    result = endwin();
    terminal_initialized = 0;
    return result == ERR ? UI_ERR_TERMINAL_SHUTDOWN : UI_OK;
}

static UiResult write_line(int row, const char *text, int max_x)
{
    int width = max_x - 1;

    if (width < 0) {
        return UI_ERR_TERMINAL_RENDER;
    }
    if (mvaddnstr(row, 0, text, width) == ERR) {
        return UI_ERR_TERMINAL_RENDER;
    }

    return UI_OK;
}

static UiResult render_frame(const char *text, size_t length,
                             const char *command, size_t command_length,
                             const char *status_message, KeymapMode mode,
                             size_t cursor, size_t *view_top,
                             int *screen_height, int *screen_width,
                             size_t *cursor_line, size_t *cursor_column,
                             size_t *visible_rows)
{
    char status_line[256];
    int written;

    if (text == NULL || command == NULL || status_message == NULL ||
        screen_height == NULL || screen_width == NULL ||
        cursor_line == NULL || cursor_column == NULL ||
        view_top == NULL || visible_rows == NULL) {
        return UI_ERR_ARGUMENT;
    }

    getmaxyx(stdscr, *screen_height, *screen_width);
    if (*screen_height < 1 || *screen_width < 1) {
        return UI_ERR_TERMINAL_RENDER;
    }

    if (erase() == ERR) {
        return UI_ERR_TERMINAL_RENDER;
    }

    if (*screen_height < 5 || *screen_width < 2) {
        if (write_line(0, "Terminal too small. Resize it.",
                       *screen_width) != UI_OK || refresh() == ERR) {
            return UI_ERR_TERMINAL_RENDER;
        }
        *visible_rows = 0;
        return UI_OK;
    }

    if (offset_to_position(text, length, cursor,
                           cursor_line, cursor_column) != UI_OK) {
        return UI_ERR_STATE;
    }

    *visible_rows = (size_t)(*screen_height - 4);
    if (*cursor_line < *view_top) {
        *view_top = *cursor_line;
    }
    if (*cursor_line >= *view_top &&
        *cursor_line - *view_top >= *visible_rows) {
        *view_top = *cursor_line - *visible_rows + 1;
    }

    if (write_line(0, "Welcome to Clementine!", *screen_width) != UI_OK) {
        return UI_ERR_TERMINAL_RENDER;
    }

    if (mode == KEYMAP_MODE_NORMAL) {
        if (write_line(1, "-- NORMAL MODE --", *screen_width) != UI_OK) {
            return UI_ERR_TERMINAL_RENDER;
        }
    } else if (mode == KEYMAP_MODE_INSERT) {
        if (write_line(1, "-- INSERT MODE --", *screen_width) != UI_OK) {
            return UI_ERR_TERMINAL_RENDER;
        }
    } else if (write_line(1, "-- COMMAND MODE --",
                          *screen_width) != UI_OK) {
        return UI_ERR_TERMINAL_RENDER;
    }

    size_t line = 0;
    size_t column = 0;
    for (size_t index = 0; index < length; index++) {
        if (text[index] == '\n') {
            line++;
            column = 0;
        } else {
            if (line >= *view_top && line - *view_top < *visible_rows &&
                column < (size_t)(*screen_width - 1) &&
                mvaddch(3 + (int)(line - *view_top), (int)column,
                        (unsigned char)text[index]) == ERR) {
                return UI_ERR_TERMINAL_RENDER;
            }
            column++;
        }
    }

    if (mode == KEYMAP_MODE_COMMAND) {
        if (mvaddch(*screen_height - 1, 0, ':') == ERR ||
            mvaddnstr(*screen_height - 1, 1, command,
                      *screen_width - 2) == ERR) {
            return UI_ERR_TERMINAL_RENDER;
        }
    } else {
        written = snprintf(status_line, sizeof(status_line),
                           "Length: %zu | ENGINE - NOT SAVED | %s",
                           length, status_message);
        if (written < 0 || (size_t)written >= sizeof(status_line) ||
            write_line(*screen_height - 1, status_line,
                       *screen_width) != UI_OK) {
            return UI_ERR_TERMINAL_RENDER;
        }
    }

    if (mode == KEYMAP_MODE_COMMAND) {
        size_t requested_x = command_length + 1;
        int cursor_x = requested_x < (size_t)*screen_width
                           ? (int)requested_x
                           : *screen_width - 1;
        if (move(*screen_height - 1, cursor_x) == ERR) {
            return UI_ERR_TERMINAL_RENDER;
        }
    } else {
        int cursor_y = 3 + (int)(*cursor_line - *view_top);
        int cursor_x = (int)*cursor_column;
        if (cursor_y >= 3 && cursor_y < *screen_height - 1 &&
            cursor_x >= 0 && cursor_x < *screen_width - 1 &&
            move(cursor_y, cursor_x) == ERR) {
            return UI_ERR_TERMINAL_RENDER;
        }
    }

    return refresh() == ERR ? UI_ERR_TERMINAL_RENDER : UI_OK;
}

UiResult ui_init(void)
{
    UiResult cleanup_result;

    if (terminal_initialized) {
        return UI_ERR_STATE;
    }
    if (setlocale(LC_ALL, "") == NULL) {
        return UI_ERR_LOCALE;
    }
    if (initscr() == NULL) {
        return UI_ERR_TERMINAL_INIT;
    }
    terminal_initialized = 1;

    if (cbreak() == ERR || noecho() == ERR || keypad(stdscr, TRUE) == ERR) {
        cleanup_result = restore_terminal();
        return cleanup_result == UI_OK ? UI_ERR_TERMINAL_INIT
                                       : cleanup_result;
    }

    /* Cursor visibility is optional and may not be supported by a terminal. */
    if (curs_set(1) == ERR) {
        /* Cursor visibility is optional and may not be supported. */
    }
    return UI_OK;
}

UiResult ui_shutdown(void)
{
    return restore_terminal();
}

UiResult ui_run(void)
{
    Document *doc = NULL;
    KeymapMode mode = KEYMAP_MODE_NORMAL;
    char command[MAX_COMMAND] = "";
    char status_message[STATUS_CAPACITY] = "Welcome to Clementine!";
    size_t cursor = 0;
    size_t view_top = 0;
    size_t command_length = 0;
    uint64_t request_id = 1;
    const uint64_t client_id = 1;
    int screen_height;
    int screen_width;
    UiResult ui_result = UI_OK;
    EngineResult engine_result;

    if (!terminal_initialized) {
        return UI_ERR_STATE;
    }

    engine_result = document_create(&doc);
    if (engine_result != ENGINE_OK) {
        return UI_ERR_STATE;
    }

    while (!interrupted) {
        char *text = NULL;
        size_t length = 0;
        size_t cursor_line;
        size_t cursor_column;
        size_t visible_rows;
        KeyEvent event;
        ModalAction action;
        UiResult result;

        engine_result = document_serialize(doc, &text, &length);
        if (engine_result != ENGINE_OK) {
            ui_result = UI_ERR_STATE;
            goto cleanup;
        }

        result = render_frame(text, length, command, command_length,
                              status_message, mode, cursor, &view_top,
                              &screen_height, &screen_width, &cursor_line,
                              &cursor_column, &visible_rows);

        if (result != UI_OK) {
            free(text);
            ui_result = result;
            goto cleanup;
        }

        result = read_input_event(&event);
        if (result != UI_OK) {
            free(text);
            ui_result = interrupted ? UI_OK : result;
            goto cleanup;
        }

        if (event.type == KEY_EVENT_RESIZE) {
            if (clearok(stdscr, TRUE) == ERR) {
                free(text);
                ui_result = UI_ERR_TERMINAL_RENDER;
                goto cleanup;
            }
            free(text);
            continue;
        }

        if (visible_rows == 0) {
            free(text);
            continue;
        }

        if (keymap_translate(mode, &event, &action) != KEYMAP_OK) {
            free(text);
            ui_result = UI_ERR_STATE;
            goto cleanup;
        }

        switch (action.type) {
        case MODAL_ACTION_NONE:
            break;

        case MODAL_ACTION_QUIT:
            free(text);
            goto cleanup;

        case MODAL_ACTION_ENTER_INSERT:
            mode = KEYMAP_MODE_INSERT;
            (void)snprintf(status_message, sizeof(status_message),
                           "INSERT mode - type text");
            break;

        case MODAL_ACTION_ENTER_COMMAND:
            mode = KEYMAP_MODE_COMMAND;
            command_length = 0;
            command[0] = '\0';
            break;

        case MODAL_ACTION_ENTER_NORMAL:
            mode = KEYMAP_MODE_NORMAL;
            (void)snprintf(status_message, sizeof(status_message),
                           "NORMAL mode");
            break;

        case MODAL_ACTION_MOVE_LEFT:
            if (cursor > 0 && text[cursor - 1] != '\n') {
                cursor--;
            }
            break;

        case MODAL_ACTION_MOVE_RIGHT:
            if (cursor < length && text[cursor] != '\n') {
                cursor++;
            }
            break;

        case MODAL_ACTION_MOVE_UP:
            (void)cursor_move_vertical(text, length, cursor, -1, &cursor);
            break;

        case MODAL_ACTION_MOVE_DOWN:
            (void)cursor_move_vertical(text, length, cursor, 1, &cursor);
            break;

        case MODAL_ACTION_INSERT_CHAR:
        case MODAL_ACTION_INSERT_NEWLINE:
        case MODAL_ACTION_DELETE_BACKWARD:
        {
            EditOperation operation;
            EditResult edit_result;
            uint64_t revision;
            size_t mapped_cursor;
            char payload[1];

            if (action.type == MODAL_ACTION_DELETE_BACKWARD &&
                cursor == 0) {
                break;
            }

            memset(&operation, 0, sizeof(operation));

            if (document_revision(doc, &revision) != ENGINE_OK) {
                (void)snprintf(status_message, sizeof(status_message),
                               "Error: Could not read document revision");
                break;
            }

            operation.client_id = client_id;
            operation.request_id = request_id;
            operation.base_revision = revision;

            if (action.type == MODAL_ACTION_DELETE_BACKWARD) {
                operation.kind = EDIT_OP_DELETE;
                operation.start = cursor - 1;
                operation.end = cursor;
            } else {
                operation.kind = EDIT_OP_INSERT;
                operation.start = cursor;
                operation.end = cursor;
                payload[0] = action.type == MODAL_ACTION_INSERT_NEWLINE
                                 ? '\n' : action.ch;
                operation.payload = payload;
                operation.payload_length = 1;
            }

            engine_result = engine_map_cursor(
                &operation, length, cursor, CURSOR_RIGHT, &mapped_cursor);

            if (engine_result != ENGINE_OK) {
                (void)snprintf(status_message, sizeof(status_message),
                               "Error: %s",
                               engine_error_message(engine_result));
                break;
            }

            engine_result = engine_apply(doc, &operation, &edit_result);

            if (engine_result != ENGINE_OK) {
                (void)snprintf(status_message, sizeof(status_message),
                               "Error: %s",
                               engine_error_message(engine_result));
                break;
            }

            cursor = mapped_cursor;
            request_id++;

            (void)snprintf(status_message, sizeof(status_message),
                           "Document updated");
            break;
        }

        case MODAL_ACTION_COMMAND_APPEND:
            if (command_length < sizeof(command) - 1) {
                command[command_length++] = action.ch;
                command[command_length] = '\0';
            }
            break;

        case MODAL_ACTION_COMMAND_BACKSPACE:
            if (command_length > 0) {
                command_length--;
                command[command_length] = '\0';
            }
            break;

        case MODAL_ACTION_COMMAND_CANCEL:
            mode = KEYMAP_MODE_NORMAL;
            command_length = 0;
            command[0] = '\0';
            break;

        case MODAL_ACTION_COMMAND_SUBMIT:
            if (strcmp(command, "q") == 0 ||
                strcmp(command, "q!") == 0) {
                free(text);
                goto cleanup;
            }

            (void)snprintf(status_message, sizeof(status_message),
                           "Error: Unknown command");
            command_length = 0;
            command[0] = '\0';
            mode = KEYMAP_MODE_NORMAL;
            break;

        case MODAL_ACTION_RESIZE:
            if (clearok(stdscr, TRUE) == ERR) {
                free(text);
                ui_result = UI_ERR_TERMINAL_RENDER;
                goto cleanup;
            }
            break;
        }

        free(text);
    }

cleanup:
    document_destroy(doc);
    return ui_result;
}
