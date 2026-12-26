#include <signal.h>
#include <stdio.h>
#include "ui.h"
volatile sig_atomic_t interrupted = 0;

static void handle_sigint(int signal_number)
{
    (void)signal_number;
    interrupted = 1;
}

int main(void)
{
    struct sigaction sa = {0};

    sa.sa_handler = handle_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGINT, &sa, NULL) == -1) {
        fprintf(stderr, "clementine: error: failed to install SIGINT handler\n");
        return 1;
    }

    if (ui_init() != 0) {
        fprintf(stderr, "clementine: error: failed to initialize terminal UI\n");
        return 1;
    }

    ui_run();

    ui_shutdown();

    if (interrupted) {
        return 130;
    }

    return 0;
}
