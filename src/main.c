#include <stdio.h>

#include "ui.h"

int main(void)
{
    if (ui_init() != 0) {
        fprintf(stderr, "Error: Failed to initialize terminal UI.\n");
        return 1;
    }

    ui_run();

    ui_shutdown();

    return 0;
}
