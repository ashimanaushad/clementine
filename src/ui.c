#include <locale.h>
#include <ncurses.h>

#include "ui.h"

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

    return 0;
}

void ui_shutdown(void)
{
    endwin();
}

void ui_run(void)
{
    EditorMode mode = NORMAL_MODE;
    int ch;

    while (1) {
        clear();

        mvprintw(0, 0, "Welcome to Clementine!");

        if (mode == NORMAL_MODE) {
            mvprintw(2, 0, "-- NORMAL MODE --");
            mvprintw(4, 0, "Press i to enter Insert mode.");
            mvprintw(5, 0, "Press q to quit.");
        } else {
            mvprintw(2, 0, "-- INSERT MODE --");
            mvprintw(4, 0, "Insert mode active.");
            mvprintw(5, 0, "Press ESC to return to Normal mode.");
        }

        refresh();

        ch = getch();

        if (mode == NORMAL_MODE) {
            if (ch == 'i' || ch == 'I') {
                mode = INSERT_MODE;
            } else if (ch == 'q' || ch == 'Q') {
                break;
            }
        } else {
            if (ch == 27) {
                mode = NORMAL_MODE;
            }
        }
    }
}
