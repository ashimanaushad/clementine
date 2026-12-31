#include <stdio.h>
#include <stdlib.h>

#include "keymap.h"

static int failures;

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, \
                #condition); \
        failures++; \
    } \
} while (0)

static ModalAction translate(KeymapMode mode, KeyEventType type, int code)
{
    KeyEvent event = {type, code};
    ModalAction action = {MODAL_ACTION_RESIZE, 'z'};
    KeymapResult result = keymap_translate(mode, &event, &action);

    CHECK(result == KEYMAP_OK);
    return action;
}

static void expect_action(KeymapMode mode, KeyEventType type, int code,
                          ModalActionType expected, char expected_ch)
{
    ModalAction action = translate(mode, type, code);

    CHECK(action.type == expected);
    CHECK(action.ch == expected_ch);
}

static void expect_noop(KeymapMode mode, KeyEventType type, int code)
{
    expect_action(mode, type, code, MODAL_ACTION_NONE, '\0');
}

static void test_argument_validation(void)
{
    KeyEvent event = {KEY_EVENT_CHAR, 'i'};
    ModalAction action = {MODAL_ACTION_RESIZE, 'x'};

    CHECK(keymap_translate(KEYMAP_MODE_NORMAL, NULL, &action) ==
          KEYMAP_ERR_ARGUMENT);
    CHECK(action.type == MODAL_ACTION_NONE && action.ch == '\0');

    CHECK(keymap_translate(KEYMAP_MODE_NORMAL, &event, NULL) ==
          KEYMAP_ERR_ARGUMENT);
    action.type = MODAL_ACTION_RESIZE;
    action.ch = 'x';
    CHECK(keymap_translate((KeymapMode)-1, &event, &action) ==
          KEYMAP_ERR_ARGUMENT);
    CHECK(action.type == MODAL_ACTION_NONE && action.ch == '\0');
    CHECK(keymap_translate((KeymapMode)3, &event, &action) ==
          KEYMAP_ERR_ARGUMENT);
    CHECK(action.type == MODAL_ACTION_NONE && action.ch == '\0');

    event.type = (KeyEventType)-1;
    CHECK(keymap_translate(KEYMAP_MODE_NORMAL, &event, &action) ==
          KEYMAP_ERR_ARGUMENT);
    CHECK(action.type == MODAL_ACTION_NONE && action.ch == '\0');
    event.type = (KeyEventType)10;
    CHECK(keymap_translate(KEYMAP_MODE_NORMAL, &event, &action) ==
          KEYMAP_ERR_ARGUMENT);
    CHECK(action.type == MODAL_ACTION_NONE && action.ch == '\0');
}

static void test_normal_mode(void)
{
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'i',
                  MODAL_ACTION_ENTER_INSERT, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, ':',
                  MODAL_ACTION_ENTER_COMMAND, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'h',
                  MODAL_ACTION_MOVE_LEFT, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'j',
                  MODAL_ACTION_MOVE_DOWN, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'k',
                  MODAL_ACTION_MOVE_UP, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'l',
                  MODAL_ACTION_MOVE_RIGHT, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_LEFT, 0,
                  MODAL_ACTION_MOVE_LEFT, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_RIGHT, 0,
                  MODAL_ACTION_MOVE_RIGHT, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_UP, 0,
                  MODAL_ACTION_MOVE_UP, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_DOWN, 0,
                  MODAL_ACTION_MOVE_DOWN, '\0');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'q',
              MODAL_ACTION_QUIT, '\0');
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_ESCAPE, 0);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_ENTER, 0);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_BACKSPACE, 0);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, '\t');
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 0);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 1);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 31);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 127);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 128);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 255);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, -1);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 256);
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'x');
    expect_action(KEYMAP_MODE_NORMAL, KEY_EVENT_RESIZE, 0,
                  MODAL_ACTION_RESIZE, '\0');
    expect_noop(KEYMAP_MODE_NORMAL, KEY_EVENT_NONE, 0);
}

static void test_insert_mode(void)
{
    int code;
    const KeyEventType movement[] = {
        KEY_EVENT_LEFT, KEY_EVENT_RIGHT, KEY_EVENT_UP, KEY_EVENT_DOWN
    };
    const ModalActionType movement_actions[] = {
        MODAL_ACTION_MOVE_LEFT, MODAL_ACTION_MOVE_RIGHT,
        MODAL_ACTION_MOVE_UP, MODAL_ACTION_MOVE_DOWN
    };

    for (code = 32; code <= 126; code++) {
        expect_action(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, code,
                      MODAL_ACTION_INSERT_CHAR, (char)code);
    }
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 0);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 1);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 31);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 127);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 128);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 255);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, -1);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 256);
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, '\t');
    expect_action(KEYMAP_MODE_INSERT, KEY_EVENT_ENTER, 0,
                  MODAL_ACTION_INSERT_NEWLINE, '\0');
    expect_action(KEYMAP_MODE_INSERT, KEY_EVENT_BACKSPACE, 0,
                  MODAL_ACTION_DELETE_BACKWARD, '\0');
    expect_action(KEYMAP_MODE_INSERT, KEY_EVENT_ESCAPE, 0,
                  MODAL_ACTION_ENTER_NORMAL, '\0');
    for (size_t index = 0; index < sizeof(movement) / sizeof(movement[0]);
         index++) {
        expect_action(KEYMAP_MODE_INSERT, movement[index], 0,
                      movement_actions[index], '\0');
    }
    expect_action(KEYMAP_MODE_INSERT, KEY_EVENT_RESIZE, 0,
                  MODAL_ACTION_RESIZE, '\0');
    expect_noop(KEYMAP_MODE_INSERT, KEY_EVENT_NONE, 0);
}

static void test_command_mode(void)
{
    int code;
    const KeyEventType ignored[] = {
        KEY_EVENT_LEFT, KEY_EVENT_RIGHT, KEY_EVENT_UP, KEY_EVENT_DOWN
    };

    for (code = 32; code <= 126; code++) {
        expect_action(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, code,
                      MODAL_ACTION_COMMAND_APPEND, (char)code);
    }
    expect_action(KEYMAP_MODE_COMMAND, KEY_EVENT_BACKSPACE, 0,
                  MODAL_ACTION_COMMAND_BACKSPACE, '\0');
    expect_action(KEYMAP_MODE_COMMAND, KEY_EVENT_ENTER, 0,
                  MODAL_ACTION_COMMAND_SUBMIT, '\0');
    expect_action(KEYMAP_MODE_COMMAND, KEY_EVENT_ESCAPE, 0,
                  MODAL_ACTION_COMMAND_CANCEL, '\0');
    for (size_t index = 0; index < sizeof(ignored) / sizeof(ignored[0]);
         index++) {
        expect_noop(KEYMAP_MODE_COMMAND, ignored[index], 0);
    }
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, '\t');
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 0);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 1);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 31);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 127);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 128);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 255);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, -1);
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 256);
    expect_action(KEYMAP_MODE_COMMAND, KEY_EVENT_RESIZE, 0,
                  MODAL_ACTION_RESIZE, '\0');
    expect_noop(KEYMAP_MODE_COMMAND, KEY_EVENT_NONE, 0);
}

static void test_smoke_action_sequence(void)
{
    const struct {
        KeymapMode mode;
        KeyEventType type;
        int code;
        ModalActionType expected;
        char ch;
    } sequence[] = {
        {KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, 'i', MODAL_ACTION_ENTER_INSERT,
         '\0'},
        {KEYMAP_MODE_INSERT, KEY_EVENT_CHAR, 'a', MODAL_ACTION_INSERT_CHAR,
         'a'},
        {KEYMAP_MODE_INSERT, KEY_EVENT_ESCAPE, 0, MODAL_ACTION_ENTER_NORMAL,
         '\0'},
        {KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, ':', MODAL_ACTION_ENTER_COMMAND,
         '\0'},
        {KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 'x',
         MODAL_ACTION_COMMAND_APPEND, 'x'},
        {KEYMAP_MODE_COMMAND, KEY_EVENT_ENTER, 0,
         MODAL_ACTION_COMMAND_SUBMIT, '\0'},
        {KEYMAP_MODE_NORMAL, KEY_EVENT_CHAR, ':', MODAL_ACTION_ENTER_COMMAND,
         '\0'},
        {KEYMAP_MODE_COMMAND, KEY_EVENT_CHAR, 'q',
         MODAL_ACTION_COMMAND_APPEND, 'q'},
        {KEYMAP_MODE_COMMAND, KEY_EVENT_ENTER, 0,
         MODAL_ACTION_COMMAND_SUBMIT, '\0'}
    };

    for (size_t index = 0; index < sizeof(sequence) / sizeof(sequence[0]);
         index++) {
        expect_action(sequence[index].mode, sequence[index].type,
                      sequence[index].code, sequence[index].expected,
                      sequence[index].ch);
    }
}

int main(void)
{
    test_argument_validation();
    test_normal_mode();
    test_insert_mode();
    test_command_mode();
    test_smoke_action_sequence();

    if (failures != 0) {
        fprintf(stderr, "FAIL: %d keymap checks failed\n", failures);
        return EXIT_FAILURE;
    }
    puts("PASS: keymap translation checks");
    return EXIT_SUCCESS;
}
