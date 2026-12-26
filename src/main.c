#include <signal.h>
#include <stdio.h>

#include "ui.h"

volatile sig_atomic_t interrupted = 0;

static void handle_sigint(int signal_number)
{
    (void)signal_number;
    interrupted = 1;
}

static const char *ui_error_message(UiResult result)
{
    switch (result) {
        case UI_OK:
            return "no error";
        case UI_ERR_ARGUMENT:
            return "invalid UI argument";
        case UI_ERR_LOCALE:
            return "failed to configure the process locale";
        case UI_ERR_TERMINAL_INIT:
            return "failed to initialize the terminal";
        case UI_ERR_TERMINAL_INPUT:
            return "failed to read terminal input";
        case UI_ERR_TERMINAL_RENDER:
            return "failed to render the terminal screen";
        case UI_ERR_TERMINAL_SHUTDOWN:
            return "failed to restore the terminal";
        case UI_ERR_STATE:
            return "UI called in an invalid state";
    }

    return "unknown UI error";
}

int main(void)
{
    struct sigaction action = {0};
    UiResult run_result;
    UiResult shutdown_result;

    action.sa_handler = handle_sigint;
    if (sigemptyset(&action.sa_mask) == -1) {
        fprintf(stderr,
                "clementine: error: failed to prepare SIGINT handler\n");
        return 1;
    }
    action.sa_flags = 0;

    if (sigaction(SIGINT, &action, NULL) == -1) {
        fprintf(stderr,
                "clementine: error: failed to install SIGINT handler\n");
        return 1;
    }

    run_result = ui_init();
    if (run_result != UI_OK) {
        fprintf(stderr, "clementine: error: %s\n",
                ui_error_message(run_result));
        return 1;
    }

    run_result = ui_run();
    shutdown_result = ui_shutdown();

    if (run_result != UI_OK) {
        fprintf(stderr, "clementine: error: %s\n",
                ui_error_message(run_result));
        return 1;
    }

    if (shutdown_result != UI_OK) {
        fprintf(stderr, "clementine: error: %s\n",
                ui_error_message(shutdown_result));
        return 1;
    }

    return interrupted ? 130 : 0;
}
