
#include <locale.h>
#include <ncurses.h>
#include <string.h>

#include "ui.h"

#define MAX_TEXT 4096

typedef enum {
    NORMAL_MODE,
    INSERT_MODE
} EditorMode;

int ui_init(void)
{
    setlocale(LC_ALL, "");

    if (initscr() == NULL) {
        return -1;
    }

    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(1);

    return 0;
}

void ui_shutdown(void)
{
    endwin();
}

void ui_run(void)
{
    EditorMode mode = NORMAL_MODE;
    char text[MAX_TEXT] = "";
    size_t length = 0;
    int cursor_y = 3;
    int cursor_x = 0;
    int ch;
    int max_y;
    int max_x;

    while (1) {
        getmaxyx(stdscr, max_y, max_x);

        clear();

        mvprintw(0, 0, "Welcome to Clementine!");

        mvprintw(1, 0, "%s",
                 mode == NORMAL_MODE
                     ? "-- NORMAL MODE --"
                     : "-- INSERT MODE --");

        mvaddnstr(3, 0, text, max_x - 1);

        mvprintw(max_y - 1, 0,
                 "Length: %zu | i: Insert | Esc: Normal | q: Quit",
                 length);

        move(cursor_y, cursor_x);
        refresh();

        ch = getch();

        if (mode == NORMAL_MODE) {
            switch (ch) {
                case 'i':
                    mode = INSERT_MODE;
                    break;

                case 'h':
                    if (cursor_x > 0)
                        cursor_x--;
                    break;

                case 'l':
                    if (cursor_x < (int)length && cursor_x < max_x - 1)
                        cursor_x++;
                    break;

                case 'q':
                    return;

                default:
                    break;
            }
        } else {
            if (ch == 27) {
                mode = NORMAL_MODE;
            } else if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
                if (length > 0 && cursor_x > 0) {
                    memmove(&text[cursor_x - 1],
                            &text[cursor_x],
                            length - cursor_x + 1);
                    length--;
                    cursor_x--;
                }
            } else if (ch >= 32 && ch <= 126 && length < MAX_TEXT - 1) {
                memmove(&text[cursor_x + 1],
                        &text[cursor_x],
                        length - cursor_x + 1);
                text[cursor_x] = (char)ch;
                length++;
                cursor_x++;
            }
        }
    }
}

