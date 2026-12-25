
#include <locale.h>
#include <ncurses.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>

#include "ui.h"

extern volatile sig_atomic_t interrupted;

#define MAX_TEXT 4096
#define MAX_COMMAND 64

typedef enum {
    NORMAL_MODE,
    INSERT_MODE,
    COMMAND_MODE
} EditorMode;

/* Convert cursor offset into line and column. */
static void offset_to_position(const char *text, size_t offset,
                               size_t *line, size_t *column)
{
    *line = 0;
    *column = 0;

    for (size_t i = 0; i < offset; i++) {
        if (text[i] == '\n') {
            (*line)++;
            *column = 0;
        } else {
            (*column)++;
        }
    }
}

/* Count the number of document lines. */
static size_t get_line_count(const char *text, size_t length)
{
    size_t count = 1;

    for (size_t i = 0; i < length; i++) {
        if (text[i] == '\n') {
            count++;
        }
    }

    return count;
}

/* Get the starting offset of a particular line. */
static size_t get_line_start(const char *text, size_t length,
                             size_t target_line)
{
    size_t line = 0;

    for (size_t i = 0; i < length; i++) {
        if (line == target_line) {
            return i;
        }

        if (text[i] == '\n') {
            line++;
        }
    }

    return length;
}

/* Get the ending offset of a particular line. */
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

/* Move cursor vertically while keeping its column when possible. */
static size_t move_vertical(const char *text, size_t length,
                            size_t current_line,
                            size_t current_column, int direction)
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

    size_t target_start =
        get_line_start(text, length, target_line);

    size_t target_end =
        get_line_end(text, length, target_line);

    size_t target_length = target_end - target_start;

    if (current_column > target_length) {
        current_column = target_length;
    }

    return target_start + current_column;
}

/* Initialize terminal. */
int ui_init(void)
{
    setlocale(LC_ALL, "");

    if (initscr() == NULL) {
        return -1;
    }

    if (cbreak() == ERR) {
        endwin();
        return -1;
    }

    if (noecho() == ERR) {
        endwin();
        return -1;
    }

    if (keypad(stdscr, TRUE) == ERR) {
        endwin();
        return -1;
    }

    /* Cursor visibility is optional on some terminals. */
    if (curs_set(1) == ERR) {
        /* Continue without changing cursor visibility. */
    }

    return 0;
}

/* Restore terminal. */
void ui_shutdown(void)
{
    endwin();
}

/* Main TUI loop. */
void ui_run(void)
{
    EditorMode mode = NORMAL_MODE;

    char text[MAX_TEXT] = "";
    char command[MAX_COMMAND] = "";

    size_t length = 0;
    size_t cursor = 0;
    size_t view_top = 0;
    size_t command_length = 0;

    int ch;
    int max_y;
    int max_x;

    while (!interrupted) {
        size_t cursor_line;
        size_t cursor_column;

        getmaxyx(stdscr, max_y, max_x);

        if (max_y < 5 || max_x < 2) {
            clear();
            mvprintw(0, 0, "Terminal too small. Resize it.");
            refresh();

            ch = getch();

            if (ch == KEY_RESIZE) {
                clearok(stdscr, TRUE);
            }

            continue;
        }

        offset_to_position(text, cursor,
                           &cursor_line, &cursor_column);

        /* Calculate visible document area. */
        size_t visible_rows = (size_t)(max_y - 4);

        /* Keep cursor visible while scrolling. */
        if (cursor_line < view_top) {
            view_top = cursor_line;
        }

        if (cursor_line >= view_top + visible_rows) {
            view_top = cursor_line - visible_rows + 1;
        }

        clear();

        mvprintw(0, 0, "Welcome to Clementine!");

        /* Display current mode. */
        if (mode == NORMAL_MODE) {
            mvprintw(1, 0, "-- NORMAL MODE --");
        } else if (mode == INSERT_MODE) {
            mvprintw(1, 0, "-- INSERT MODE --");
        } else {
            mvprintw(1, 0, "-- COMMAND MODE --");
        }

        /* Render document. */
        size_t line = 0;
        size_t column = 0;

        for (size_t i = 0; i < length; i++) {
            if (text[i] == '\n') {
                line++;
                column = 0;
            } else {
                if (line >= view_top &&
                    line - view_top < visible_rows &&
                    column < (size_t)(max_x - 1)) {

                    mvaddch(3 + (int)(line - view_top),
                            (int)column, text[i]);
                }

                column++;
            }
        }

        /* Display status or command line. */
        if (mode == COMMAND_MODE) {
            mvprintw(max_y - 1, 0, ":%s", command);
        } else {
            mvprintw(max_y - 1, 0,
                     "Length: %zu | i: Insert | Esc: Normal | : Command | q: Quit (mock)",
                     length);
        }

        /* Position cursor on screen. */
        if (mode == COMMAND_MODE) {
            move(max_y - 1, (int)command_length + 1);
        } else {
            int screen_y = 3 + (int)(cursor_line - view_top);
            int screen_x = (int)cursor_column;

            if (screen_y >= 3 && screen_y < max_y - 1 &&
                screen_x >= 0 && screen_x < max_x) {
                move(screen_y, screen_x);
            }
        }

        refresh();

        ch = getch();

        /* Handle terminal resize. */
        if (ch == KEY_RESIZE) {
            clearok(stdscr, TRUE);
            continue;
        }

        /* NORMAL MODE */
        if (mode == NORMAL_MODE) {
            switch (ch) {
                case 'i':
                    mode = INSERT_MODE;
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
                    cursor = move_vertical(
                        text, length, cursor_line,
                        cursor_column, 1);
                    break;

                case 'k':
                    cursor = move_vertical(
                        text, length, cursor_line,
                        cursor_column, -1);
                    break;

                case 'q':
                    return;

                default:
                    break;
            }
        }

        /* INSERT MODE */
        else if (mode == INSERT_MODE) {
            if (ch == 27) {
                mode = NORMAL_MODE;
            }

            else if (ch == KEY_LEFT) {
                if (cursor > 0) {
                    cursor--;
                }
            }

            else if (ch == KEY_RIGHT) {
                if (cursor < length) {
                    cursor++;
                }
            }

            else if (ch == KEY_UP) {
                cursor = move_vertical(
                    text, length, cursor_line,
                    cursor_column, -1);
            }

            else if (ch == KEY_DOWN) {
                cursor = move_vertical(
                    text, length, cursor_line,
                    cursor_column, 1);
            }

            /* Backspace. */
            else if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
                if (cursor > 0) {
                    memmove(&text[cursor - 1],
                            &text[cursor],
                            length - cursor + 1);

                    cursor--;
                    length--;
                }
            }

            /* Enter key. */
            else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
                if (length < MAX_TEXT - 1) {
                    memmove(&text[cursor + 1],
                            &text[cursor],
                            length - cursor + 1);

                    text[cursor] = '\n';

                    cursor++;
                    length++;
                }
            }

            /* Printable ASCII characters. */
            else if (ch >= 32 && ch <= 126 &&
                     length < MAX_TEXT - 1) {

                memmove(&text[cursor + 1],
                        &text[cursor],
                        length - cursor + 1);

                text[cursor] = (char)ch;

                cursor++;
                length++;
            }
        }

        /* COMMAND MODE */
        else if (mode == COMMAND_MODE) {
            if (ch == 27) {
                mode = NORMAL_MODE;
                command_length = 0;
                command[0] = '\0';
            }

            /* Backspace in command line. */
            else if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
                if (command_length > 0) {
                    command_length--;
                    command[command_length] = '\0';
                }
            }

            /* Execute command. */
            else if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
                if (strcmp(command, "q") == 0 ||
                    strcmp(command, "q!") == 0) {
                    return;
                }

                /* Unknown command: return to normal mode. */
                command_length = 0;
                command[0] = '\0';
                mode = NORMAL_MODE;
            }

            /* Type command characters. */
            else if (ch >= 32 && ch <= 126 &&
                     command_length < sizeof(command) - 1) {

                command[command_length++] = (char)ch;
                command[command_length] = '\0';
            }
        }
    }
}
