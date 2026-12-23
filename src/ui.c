#include <locale.h>
#include <ncurses.h>

#include "ui.h"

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
    int ch;

    while (1) {
        clear();

        mvprintw(0, 0, "Welcome to Clementine!");
        mvprintw(2, 0, "Basic Terminal UI");
        mvprintw(4, 0, "Press q to quit.");

        refresh();

        ch = getch();

        if (ch == 'q' || ch == 'Q') {
            break;
        }
    }
}
