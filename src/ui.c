#include <locale.h>
#include <ncurses.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "ui.h"

extern volatile sig_atomic_t interrupted;

#define MAX_TEXT 4096
#define MAX_COMMAND 64
#define STATUS_CAPACITY 128

typedef enum {
    NORMAL_MODE,
    INSERT_MODE,
    COMMAND_MODE
} EditorMode;

typedef enum {
    EVENT_NONE,
    EVENT_CHARACTER,
    EVENT_ESCAPE,
    EVENT_ENTER,
    EVENT_BACKSPACE,
    EVENT_LEFT,
    EVENT_RIGHT,
    EVENT_UP,
    EVENT_DOWN,
    EVENT_RESIZE
} InputEventType;

typedef struct {
    InputEventType type;
    int character;
} InputEvent;

static int terminal_initialized;

static UiResult read_input_event(InputEvent *event)
{
    int character;

    if (event == NULL) {
        return UI_ERR_ARGUMENT;
    }

    event->type = EVENT_NONE;
    event->character = 0;
    character = getch();
    if (character == ERR) {
        return UI_ERR_TERMINAL_INPUT;
    }

    switch (character) {
        case KEY_RESIZE:
            event->type = EVENT_RESIZE;
            break;
        case 27:
            event->type = EVENT_ESCAPE;
            break;
        case '\n':
        case '\r':
        case KEY_ENTER:
            event->type = EVENT_ENTER;
            break;
        case KEY_BACKSPACE:
        case 127:
        case 8:
            event->type = EVENT_BACKSPACE;
            break;
        case KEY_LEFT:
            event->type = EVENT_LEFT;
            break;
        case KEY_RIGHT:
            event->type = EVENT_RIGHT;
            break;
        case KEY_UP:
            event->type = EVENT_UP;
            break;
        case KEY_DOWN:
            event->type = EVENT_DOWN;
            break;
        default:
            if (character >= 0 && character <= 255) {
                event->type = EVENT_CHARACTER;
                event->character = character;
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

static size_t get_line_count(const char *text, size_t length)
{
    size_t count = 1;

    for (size_t index = 0; index < length; index++) {
        if (text[index] == '\n') {
            count++;
        }
    }

    return count;
}

static size_t get_line_start(const char *text, size_t length,
                             size_t target_line)
{
    size_t line = 0;

    for (size_t index = 0; index < length; index++) {
        if (line == target_line) {
            return index;
        }

        if (text[index] == '\n') {
            line++;
        }
    }

    return length;
}

static size_t get_line_end(const char *text, size_t length,
                           size_t target_line)
{
    size_t start = get_line_start(text, length, target_line);
    size_t end = start;

    while (end < length && text[end] != '\n') {
        end++;
    }

    return end;
}

static size_t move_vertical(const char *text, size_t length,
                            size_t current_line, size_t current_column,
                            int direction)
{
    size_t total_lines = get_line_count(text, length);
    size_t target_line = current_line;

    if (direction > 0) {
        if (current_line + 1 >= total_lines) {
            return get_line_end(text, length, current_line);
        }
        target_line++;
    } else {
        if (current_line == 0) {
            return get_line_start(text, length, current_line);
        }
        target_line--;
    }

    size_t target_start = get_line_start(text, length, target_line);
    size_t target_end = get_line_end(text, length, target_line);
    size_t target_length = target_end - target_start;

    if (current_column > target_length) {
        current_column = target_length;
    }

    return target_start + current_column;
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
                             const char *status_message, EditorMode mode,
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

    if (mode == NORMAL_MODE) {
        if (write_line(1, "-- NORMAL MODE --", *screen_width) != UI_OK) {
            return UI_ERR_TERMINAL_RENDER;
        }
    } else if (mode == INSERT_MODE) {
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

    if (mode == COMMAND_MODE) {
        if (mvaddch(*screen_height - 1, 0, ':') == ERR ||
            mvaddnstr(*screen_height - 1, 1, command,
                      *screen_width - 2) == ERR) {
            return UI_ERR_TERMINAL_RENDER;
        }
    } else {
        written = snprintf(status_line, sizeof(status_line),
                           "Length: %zu | MOCK - NOT SAVED | %s",
                           length, status_message);
        if (written < 0 || (size_t)written >= sizeof(status_line) ||
            write_line(*screen_height - 1, status_line,
                       *screen_width) != UI_OK) {
            return UI_ERR_TERMINAL_RENDER;
        }
    }

    if (mode == COMMAND_MODE) {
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
    EditorMode mode = NORMAL_MODE;
    char text[MAX_TEXT] = "";
    char command[MAX_COMMAND] = "";
    char status_message[STATUS_CAPACITY] = "Welcome to Clementine!";
    size_t length = 0;
    size_t cursor = 0;
    size_t view_top = 0;
    size_t command_length = 0;
    int screen_height;
    int screen_width;

    if (!terminal_initialized) {
        return UI_ERR_STATE;
    }

    while (!interrupted) {
        size_t cursor_line;
        size_t cursor_column;
        size_t visible_rows;
        InputEvent event;
        UiResult result = render_frame(text, length, command,
                                       command_length, status_message, mode,
                                       cursor, &view_top, &screen_height,
                                       &screen_width, &cursor_line,
                                       &cursor_column, &visible_rows);
        if (result != UI_OK) {
            return result;
        }

        if (visible_rows == 0) {
            result = read_input_event(&event);
            if (result != UI_OK) {
                return interrupted ? UI_OK : result;
            }
            if (event.type == EVENT_RESIZE && clearok(stdscr, TRUE) == ERR) {
                return UI_ERR_TERMINAL_RENDER;
            }
            continue;
        }

        result = read_input_event(&event);
        if (result != UI_OK) {
            return interrupted ? UI_OK : result;
        }
        if (event.type == EVENT_RESIZE) {
            if (clearok(stdscr, TRUE) == ERR) {
                return UI_ERR_TERMINAL_RENDER;
            }
            continue;
        }

        if (mode == NORMAL_MODE) {
            if (event.type == EVENT_CHARACTER) {
                switch (event.character) {
                    case 'i':
                        mode = INSERT_MODE;
                        (void)snprintf(status_message,
                                       sizeof(status_message),
                                       "INSERT mode - type text");
                        break;
                    case ':':
                        mode = COMMAND_MODE;
                        command_length = 0;
                        command[0] = '\0';
                        break;
                    case 'h':
                        if (cursor > 0 && text[cursor - 1] != '\n') {
                            cursor--;
                        }
                        break;
                    case 'l':
                        if (cursor < length && text[cursor] != '\n') {
                            cursor++;
                        }
                        break;
                    case 'j':
                        cursor = move_vertical(text, length, cursor_line,
                                               cursor_column, 1);
                        break;
                    case 'k':
                        cursor = move_vertical(text, length, cursor_line,
                                               cursor_column, -1);
                        break;
                    case 'q':
                        return UI_OK;
                    default:
                        break;
                }
            }
        } else if (mode == INSERT_MODE) {
            if (event.type == EVENT_ESCAPE) {
                mode = NORMAL_MODE;
                (void)snprintf(status_message, sizeof(status_message),
                               "NORMAL mode");
            } else if (event.type == EVENT_LEFT) {
                if (cursor > 0) {
                    cursor--;
                }
            } else if (event.type == EVENT_RIGHT) {
                if (cursor < length) {
                    cursor++;
                }
            } else if (event.type == EVENT_UP) {
                cursor = move_vertical(text, length, cursor_line,
                                       cursor_column, -1);
            } else if (event.type == EVENT_DOWN) {
                cursor = move_vertical(text, length, cursor_line,
                                       cursor_column, 1);
            } else if (event.type == EVENT_BACKSPACE) {
                if (cursor > 0 && cursor <= length) {
                    memmove(&text[cursor - 1], &text[cursor],
                            length - cursor + 1);
                    cursor--;
                    length--;
                }
            } else if (event.type == EVENT_ENTER && cursor <= length &&
                       length < sizeof(text) - 1) {
                memmove(&text[cursor + 1], &text[cursor],
                        length - cursor + 1);
                text[cursor] = '\n';
                cursor++;
                length++;
            } else if (event.type == EVENT_CHARACTER &&
                       event.character >= 32 && event.character <= 126 &&
                       cursor <= length && length < sizeof(text) - 1) {
                memmove(&text[cursor + 1], &text[cursor],
                        length - cursor + 1);
                text[cursor] = (char)event.character;
                cursor++;
                length++;
            }
        } else if (mode == COMMAND_MODE) {
            if (event.type == EVENT_ESCAPE) {
                mode = NORMAL_MODE;
                command_length = 0;
                command[0] = '\0';
            } else if (event.type == EVENT_BACKSPACE) {
                if (command_length > 0) {
                    command_length--;
                    command[command_length] = '\0';
                }
            } else if (event.type == EVENT_ENTER) {
                if (strcmp(command, "q") == 0 ||
                    strcmp(command, "q!") == 0) {
                    return UI_OK;
                }
                (void)snprintf(status_message, sizeof(status_message),
                               "Error: Unknown command");
                command_length = 0;
                command[0] = '\0';
                mode = NORMAL_MODE;
            } else if (event.type == EVENT_CHARACTER &&
                       event.character >= 32 && event.character <= 126 &&
                       command_length < sizeof(command) - 1) {
                command[command_length++] = (char)event.character;
                command[command_length] = '\0';
            }
        }
    }

    return UI_OK;
}
