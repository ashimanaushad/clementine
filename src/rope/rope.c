#include "rope.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#ifndef ROPE_LEAF_MAX
#define ROPE_LEAF_MAX 256u
#endif

_Static_assert(ROPE_LEAF_MAX >= 4, "UTF-8 code point must fit in leaf");

/* AVL height is at most twice the number of size_t bits. */
#define STACK_CAP (2u * sizeof(size_t) * CHAR_BIT + 2u)

typedef struct Node Node;

struct Node {
    Node *l;
    Node *r;
    char *data;
    size_t len;
    size_t left_len;
    size_t height;
    int leaf;
};

struct Rope {
    Node *root;
    size_t length;
};

#ifdef CLEMENTINE_ROPE_TEST_HOOKS
static size_t calls;
static size_t fail_at;

void rope_test_fail_at(size_t n)
{
    calls = 0;
    fail_at = n;
}

void rope_test_reset(void)
{
    calls = 0;
    fail_at = 0;
}

size_t rope_test_calls(void)
{
    return calls;
}
#endif

static void *ra(size_t size)
{
#ifdef CLEMENTINE_ROPE_TEST_HOOKS
    calls++;
    if (fail_at != 0 && calls == fail_at) {
        return NULL;
    }
#endif
    return malloc(size);
}

static void destroy_nodes(Node *root)
{
    Node *stack[STACK_CAP];
    size_t top = 0;

    if (root != NULL) {
        stack[top++] = root;
    }
    while (top != 0) {
        Node *node = stack[--top];
        if (node->leaf) {
            free(node->data);
        } else {
            stack[top++] = node->r;
            stack[top++] = node->l;
        }
        free(node);
    }
}

static size_t width(unsigned char c)
{
    if (c < 128) return 1;
    if (c >= 0xc2 && c <= 0xdf) return 2;
    if (c >= 0xe0 && c <= 0xef) return 3;
    if (c >= 0xf0 && c <= 0xf4) return 4;
    return 0;
}

static int utf8(const unsigned char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        unsigned char a = s[i];
        size_t w = width(a);
        if (w == 0 || w > n - i) return 0;
        if (w > 1 && (s[i + 1] < 128 || s[i + 1] > 191)) return 0;
        if (w > 2 && (s[i + 2] < 128 || s[i + 2] > 191)) return 0;
        if (w > 3 && (s[i + 3] < 128 || s[i + 3] > 191)) return 0;
        if ((a == 224 && s[i + 1] < 160) ||
            (a == 237 && s[i + 1] >= 160) ||
            (a == 240 && s[i + 1] < 144) ||
            (a == 244 && s[i + 1] >= 144)) return 0;
        i += w;
    }
    return 1;
}

static size_t chunk(const unsigned char *p, size_t rem)
{
    size_t n = rem < ROPE_LEAF_MAX ? rem : ROPE_LEAF_MAX;
    while (n < rem && (p[n] & 192) == 128) n--;
    return n;
}

static size_t chunks(const unsigned char *p, size_t n)
{
    size_t count = 0;
    while (n != 0) {
        size_t size = chunk(p, n);
        p += size;
        n -= size;
        count++;
    }
    return count;
}

static Node *build(const unsigned char **p, size_t *rem,
                   size_t count, int *ok)
{
    Node *node;
    if (count == 1) {
        size_t size = chunk(*p, *rem);
        node = ra(sizeof(*node));
        if (node == NULL) {
            *ok = 0;
            return NULL;
        }
        node->data = ra(size);
        if (node->data == NULL) {
            free(node);
            *ok = 0;
            return NULL;
        }
        memcpy(node->data, *p, size);
        node->l = NULL;
        node->r = NULL;
        node->len = size;
        node->left_len = 0;
        node->height = 1;
        node->leaf = 1;
        *p += size;
        *rem -= size;
        return node;
    }

    Node *left = build(p, rem, count / 2, ok);
    if (!*ok) return NULL;
    Node *right = build(p, rem, count - count / 2, ok);
    if (!*ok) {
        destroy_nodes(left);
        return NULL;
    }
    node = ra(sizeof(*node));
    if (node == NULL) {
        destroy_nodes(left);
        destroy_nodes(right);
        *ok = 0;
        return NULL;
    }
    node->l = left;
    node->r = right;
    node->data = NULL;
    node->left_len = left->len;
    node->len = left->len + right->len;
    node->height = 1 + (left->height > right->height ? left->height : right->height);
    node->leaf = 0;
    return node;
}

RopeResult rope_create(Rope **out)
{
    if (out != NULL) *out = NULL;
    if (out == NULL) return ROPE_ERR_ARGUMENT;
    Rope *rope = ra(sizeof(*rope));
    if (rope == NULL) return ROPE_ERR_ALLOC;
    rope->root = NULL;
    rope->length = 0;
    *out = rope;
    return ROPE_OK;
}

RopeResult rope_from_text(const char *text, size_t len, Rope **out)
{
    if (out != NULL) *out = NULL;
    if (out == NULL || (text == NULL && len != 0)) return ROPE_ERR_ARGUMENT;
    if (len == 0) return rope_create(out);
    if (len > ROPE_MAX_BYTES) return ROPE_ERR_LIMIT;
    const unsigned char *p = (const unsigned char *)text;
    if (memchr(p, 0, len) != NULL) return ROPE_ERR_NUL;
    if (!utf8(p, len)) return ROPE_ERR_UTF8;
    Rope *rope = ra(sizeof(*rope));
    if (rope == NULL) return ROPE_ERR_ALLOC;
    size_t rem = len;
    int ok = 1;
    rope->root = build(&p, &rem, chunks(p, rem), &ok);
    if (!ok) {
        free(rope);
        return ROPE_ERR_ALLOC;
    }
    rope->length = len;
    *out = rope;
    return ROPE_OK;
}

void rope_destroy(Rope *rope)
{
    if (rope != NULL) {
        destroy_nodes(rope->root);
        free(rope);
    }
}

RopeResult rope_length(const Rope *rope, size_t *out)
{
    if (out != NULL) *out = 0;
    if (rope == NULL || out == NULL) return ROPE_ERR_ARGUMENT;
    *out = rope->length;
    return ROPE_OK;
}

static unsigned char at(const Rope *rope, size_t pos)
{
    Node *node = rope->root;
    while (!node->leaf) {
        if (pos < node->left_len) node = node->l;
        else {
            pos -= node->left_len;
            node = node->r;
        }
    }
    return (unsigned char)node->data[pos];
}

static size_t copy(const Rope *rope, size_t start, size_t end, char *out)
{
    typedef struct { Node *node; size_t start; size_t end; } Frame;
    Frame stack[STACK_CAP];
    size_t top = 0;
    size_t copied = 0;
    if (rope->root == NULL || start == end) return 0;
    stack[top++] = (Frame){ rope->root, start, end };
    while (top != 0) {
        Frame frame = stack[--top];
        Node *node = frame.node;
        if (node->leaf) {
            size_t size = frame.end - frame.start;
            memcpy(out + copied, node->data + frame.start, size);
            copied += size;
        } else {
            if (frame.end > node->left_len) {
                stack[top++] = (Frame){ node->r,
                    frame.start > node->left_len ? frame.start - node->left_len : 0,
                    frame.end - node->left_len };
            }
            if (frame.start < node->left_len) {
                stack[top++] = (Frame){ node->l, frame.start,
                    frame.end < node->left_len ? frame.end : node->left_len };
            }
        }
    }
    return copied;
}

RopeResult rope_insert(Rope *rope, size_t pos,
                       const char *text, size_t text_length)
{
    if (rope == NULL) return ROPE_ERR_ARGUMENT;
    if (text == NULL && text_length != 0) return ROPE_ERR_ARGUMENT;
    if (pos > rope->length) return ROPE_ERR_RANGE;
    if (pos > 0 && pos < rope->length && (at(rope, pos) & 0xc0u) == 0x80u) {
        return ROPE_ERR_UTF8;
    }
    if (text_length == 0) return ROPE_OK;
    if (rope->length > ROPE_MAX_BYTES ||
        text_length > ROPE_MAX_BYTES - rope->length) return ROPE_ERR_LIMIT;
    const unsigned char *input = (const unsigned char *)text;
    if (memchr(input, 0, text_length) != NULL) return ROPE_ERR_NUL;
    if (!utf8(input, text_length)) return ROPE_ERR_UTF8;

    size_t new_length = rope->length + text_length;
    unsigned char *combined = ra(new_length);
    if (combined == NULL) return ROPE_ERR_ALLOC;
    if (copy(rope, 0, pos, (char *)combined) != pos) {
        free(combined);
        return ROPE_ERR_RANGE;
    }
    memcpy(combined + pos, input, text_length);
    size_t suffix = rope->length - pos;
    if (copy(rope, pos, rope->length, (char *)(combined + pos + text_length)) != suffix) {
        free(combined);
        return ROPE_ERR_RANGE;
    }
    const unsigned char *p = combined;
    size_t rem = new_length;
    int ok = 1;
    Node *new_root = build(&p, &rem, chunks(p, rem), &ok);
    free(combined);
    if (!ok) return ROPE_ERR_ALLOC;
    Node *old_root = rope->root;
    rope->root = new_root;
    rope->length = new_length;
    destroy_nodes(old_root);
    return ROPE_OK;
}

RopeResult rope_extract(const Rope *rope, size_t start, size_t end,
                        char **out, size_t *out_length)
{
    if (out != NULL) *out = NULL;
    if (out_length != NULL) *out_length = 0;
    if (rope == NULL || out == NULL || out_length == NULL) return ROPE_ERR_ARGUMENT;
    if (start > end || end > rope->length) return ROPE_ERR_RANGE;
    if ((start > 0 && start < rope->length && (at(rope, start) & 192) == 128) ||
        (end > 0 && end < rope->length && (at(rope, end) & 192) == 128)) {
        return ROPE_ERR_UTF8;
    }
    size_t size = end - start;
    if (size > ROPE_MAX_BYTES) return ROPE_ERR_LIMIT;
    char *result = ra(size + 1);
    if (result == NULL) return ROPE_ERR_ALLOC;
    if (copy(rope, start, end, result) != size) {
        free(result);
        return ROPE_ERR_RANGE;
    }
    result[size] = '\0';
    *out = result;
    *out_length = size;
    return ROPE_OK;
}

#ifdef CLEMENTINE_ROPE_TEST_HOOKS
static int remember_node(const Node *node, Node ***visited,
                         size_t *count, size_t *capacity)
{
    for (size_t i = 0; i < *count; i++) {
        if ((*visited)[i] == node) return 0;
    }
    if (*count == *capacity) {
        size_t next_capacity = *capacity == 0 ? 16 : *capacity * 2;
        Node **next = realloc(*visited, next_capacity * sizeof(*next));
        if (next == NULL) return 0;
        *visited = next;
        *capacity = next_capacity;
    }
    (*visited)[(*count)++] = (Node *)node;
    return 1;
}

static int check_node(const Node *node, size_t *len, size_t *height,
                      Node ***visited, size_t *count, size_t *capacity)
{
    if (!remember_node(node, visited, count, capacity)) return 0;
    if (node->leaf) {
        if (node->data == NULL || node->l != NULL || node->r != NULL ||
            node->len == 0 || node->len > ROPE_LEAF_MAX ||
            node->left_len != 0 || node->height != 1 ||
            memchr(node->data, 0, node->len) != NULL ||
            !utf8((const unsigned char *)node->data, node->len)) return 0;
        *len = node->len;
        *height = 1;
        return 1;
    }
    if (node->l == NULL || node->r == NULL || node->data != NULL) return 0;
    size_t left_len, right_len, left_height, right_height;
    if (!check_node(node->l, &left_len, &left_height, visited, count, capacity) ||
        !check_node(node->r, &right_len, &right_height, visited, count, capacity)) return 0;
    size_t max_height = left_height > right_height ? left_height : right_height;
    if (node->left_len != left_len || node->len != left_len + right_len ||
        node->height != max_height + 1 ||
        (left_height > right_height ? left_height - right_height : right_height - left_height) > 1) return 0;
    *len = node->len;
    *height = node->height;
    return 1;
}

int rope_test_check_invariants(const Rope *rope)
{
    if (rope == NULL) return 0;
    if (rope->root == NULL) return rope->length == 0;
    Node **visited = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t len, height;
    int valid = rope->length != 0 &&
        check_node(rope->root, &len, &height, &visited, &count, &capacity) &&
        len == rope->length;
    free(visited);
    return valid;
}
#endif
