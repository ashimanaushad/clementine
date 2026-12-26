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
    Node *tx_next;
    int tx_mark;
    int tx_owned;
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
        node->tx_next = NULL;
        node->tx_mark = 0;
        node->tx_owned = 0;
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
    node->tx_next = NULL;
    node->tx_mark = 0;
    node->tx_owned = 0;
    return node;
}

typedef struct {
    Node *nodes;
} InsertTxn;

static Node *txn_node(InsertTxn *txn)
{
    Node *node = ra(sizeof(*node));
    if (node != NULL) {
        memset(node, 0, sizeof(*node));
        node->tx_next = txn->nodes;
        node->tx_owned = 1;
        txn->nodes = node;
    }
    return node;
}

static Node *txn_leaf(InsertTxn *txn, const unsigned char *text, size_t len)
{
    Node *node = txn_node(txn);
    if (node == NULL) return NULL;
    node->data = ra(len);
    if (node->data == NULL) return NULL;
    memcpy(node->data, text, len);
    node->len = len;
    node->height = 1;
    node->leaf = 1;
    return node;
}

static Node *txn_internal(InsertTxn *txn, Node *left, Node *right)
{
    Node *node = txn_node(txn);
    if (node == NULL) return NULL;
    node->l = left;
    node->r = right;
    node->left_len = left->len;
    node->len = left->len + right->len;
    node->height = 1 + (left->height > right->height ? left->height : right->height);
    return node;
}

static void txn_rollback(InsertTxn *txn)
{
    Node *node = txn->nodes;
    while (node != NULL) {
        Node *next = node->tx_next;
        if (node->leaf) free(node->data);
        free(node);
        node = next;
    }
    txn->nodes = NULL;
}

static void mark_tree(Node *node)
{
    if (node == NULL) return;
    node->tx_mark = 1;
    if (!node->leaf) {
        mark_tree(node->l);
        mark_tree(node->r);
    }
}

static void clear_tree_marks(Node *node)
{
    if (node == NULL) return;
    node->tx_mark = 0;
    if (!node->leaf) {
        clear_tree_marks(node->l);
        clear_tree_marks(node->r);
    }
}

static void txn_commit(InsertTxn *txn, Node *root)
{
    mark_tree(root);
    Node *node = txn->nodes;
    while (node != NULL) {
        Node *next = node->tx_next;
        if (!node->tx_mark) {
            if (node->leaf) free(node->data);
            free(node);
        } else {
            node->tx_next = NULL;
            node->tx_owned = 0;
            node->tx_mark = 0;
        }
        node = next;
    }
    txn->nodes = NULL;
}

static void destroy_unshared(Node *root)
{
    Node *stack[STACK_CAP];
    size_t top = 0;
    if (root != NULL) stack[top++] = root;
    while (top != 0) {
        Node *node = stack[--top];
        if (node->tx_mark) continue;
        if (node->leaf) free(node->data);
        else {
            stack[top++] = node->r;
            stack[top++] = node->l;
        }
        free(node);
    }
}

static Node *build_txn(InsertTxn *txn, const unsigned char **p,
                       size_t *rem, size_t count)
{
    if (count == 1) {
        size_t size = chunk(*p, *rem);
        Node *leaf = txn_leaf(txn, *p, size);
        if (leaf == NULL) return NULL;
        *p += size;
        *rem -= size;
        return leaf;
    }
    Node *left = build_txn(txn, p, rem, count / 2);
    if (left == NULL) return NULL;
    Node *right = build_txn(txn, p, rem, count - count / 2);
    if (right == NULL) return NULL;
    return txn_internal(txn, left, right);
}

static Node *balance(InsertTxn *txn, Node *left, Node *right)
{
    if (left->height > right->height + 1) {
        if (left->l->height >= left->r->height) {
            Node *new_right = txn_internal(txn, left->r, right);
            if (new_right == NULL) return NULL;
            return txn_internal(txn, left->l, new_right);
        }
        Node *pivot = left->r;
        Node *new_left = txn_internal(txn, left->l, pivot->l);
        if (new_left == NULL) return NULL;
        Node *new_right = txn_internal(txn, pivot->r, right);
        if (new_right == NULL) return NULL;
        return txn_internal(txn, new_left, new_right);
    }
    if (right->height > left->height + 1) {
        if (right->r->height >= right->l->height) {
            Node *new_left = txn_internal(txn, left, right->l);
            if (new_left == NULL) return NULL;
            return txn_internal(txn, new_left, right->r);
        }
        Node *pivot = right->l;
        Node *new_left = txn_internal(txn, left, pivot->l);
        if (new_left == NULL) return NULL;
        Node *new_right = txn_internal(txn, pivot->r, right->r);
        if (new_right == NULL) return NULL;
        return txn_internal(txn, new_left, new_right);
    }
    return txn_internal(txn, left, right);
}

static Node *join(InsertTxn *txn, Node *left, Node *right)
{
    if (left == NULL) return right;
    if (right == NULL) return left;
    if (left->height > right->height + 1) {
        Node *tail = join(txn, left->r, right);
        if (tail == NULL) return NULL;
        return balance(txn, left->l, tail);
    }
    if (right->height > left->height + 1) {
        Node *head = join(txn, left, right->l);
        if (head == NULL) return NULL;
        return balance(txn, head, right->r);
    }
    return txn_internal(txn, left, right);
}

static int split(InsertTxn *txn, Node *node, size_t pos,
                 Node **left_out, Node **right_out)
{
    if (pos == 0) {
        *left_out = NULL;
        *right_out = node;
        return 1;
    }
    if (pos == node->len) {
        *left_out = node;
        *right_out = NULL;
        return 1;
    }
    if (node->leaf) {
        *left_out = txn_leaf(txn, (const unsigned char *)node->data, pos);
        if (*left_out == NULL) return 0;
        *right_out = txn_leaf(txn, (const unsigned char *)node->data + pos,
                              node->len - pos);
        return *right_out != NULL;
    }
    if (pos == node->left_len) {
        *left_out = node->l;
        *right_out = node->r;
        return 1;
    }
    if (pos < node->left_len) {
        Node *part_left;
        Node *part_right;
        if (!split(txn, node->l, pos, &part_left, &part_right)) return 0;
        Node *right = join(txn, part_right, node->r);
        if (right == NULL) return 0;
        *left_out = part_left;
        *right_out = right;
        return 1;
    }
    Node *part_left;
    Node *part_right;
    if (!split(txn, node->r, pos - node->left_len, &part_left, &part_right)) return 0;
    Node *left = join(txn, node->l, part_left);
    if (left == NULL) return 0;
    *left_out = left;
    *right_out = part_right;
    return 1;
}

static Node *coalesce_path(InsertTxn *txn, Node *node, size_t pos,
                           const unsigned char *input, size_t input_len)
{
    if (node->leaf) {
        size_t local = pos;
        unsigned char bytes[ROPE_LEAF_MAX];
        memcpy(bytes, node->data, local);
        memcpy(bytes + local, input, input_len);
        memcpy(bytes + local + input_len, node->data + local, node->len - local);
        return txn_leaf(txn, bytes, node->len + input_len);
    }
    if (pos < node->left_len || (pos == node->left_len && pos != 0)) {
        Node *left = coalesce_path(txn, node->l, pos, input, input_len);
        if (left == NULL) return NULL;
        return txn_internal(txn, left, node->r);
    }
    Node *right = coalesce_path(txn, node->r, pos - node->left_len, input, input_len);
    if (right == NULL) return NULL;
    return txn_internal(txn, node->l, right);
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

static int is_boundary(const Rope *rope, size_t pos)
{
    return pos == 0 || pos == rope->length ||
        (at(rope, pos) & 0xc0u) != 0x80u;
}

static RopeResult compute_replace_length(size_t old_length, size_t start,
                                         size_t end, size_t text_length,
                                         size_t *new_length)
{
    if (start > end || end > old_length) return ROPE_ERR_RANGE;
    size_t removed = end - start;
    size_t retained = old_length - removed;
    if (retained > ROPE_MAX_BYTES ||
        text_length > ROPE_MAX_BYTES - retained) return ROPE_ERR_LIMIT;
    if (new_length != NULL) *new_length = retained + text_length;
    return ROPE_OK;
}

#ifdef CLEMENTINE_ROPE_TEST_HOOKS
RopeResult rope_test_compute_replace_length(size_t old_length, size_t start,
                                            size_t end, size_t text_length,
                                            size_t *new_length)
{
    if (new_length != NULL) *new_length = 0;
    if (new_length == NULL) return ROPE_ERR_ARGUMENT;
    return compute_replace_length(old_length, start, end, text_length,
                                  new_length);
}
#endif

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
    InsertTxn txn = { NULL };
    Node *old_root = rope->root;
    Node *new_root = NULL;

    if (old_root == NULL) {
        const unsigned char *p = input;
        size_t rem = text_length;
        new_root = build_txn(&txn, &p, &rem, chunks(p, rem));
    } else {
        Node *leaf = old_root;
        size_t local = pos;
        while (!leaf->leaf) {
            if (local < leaf->left_len || (local == leaf->left_len && local != 0)) {
                leaf = leaf->l;
            } else {
                local -= leaf->left_len;
                leaf = leaf->r;
            }
        }
        if (text_length <= ROPE_LEAF_MAX - leaf->len) {
            new_root = coalesce_path(&txn, old_root, pos, input, text_length);
        } else {
            Node *left;
            Node *right;
            if (split(&txn, old_root, pos, &left, &right)) {
                const unsigned char *p = input;
                size_t rem = text_length;
                Node *inserted = build_txn(&txn, &p, &rem, chunks(p, rem));
                if (inserted != NULL) {
                    Node *head = join(&txn, left, inserted);
                    if (head != NULL) new_root = join(&txn, head, right);
                }
            }
        }
    }
    if (new_root == NULL) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }
    rope->root = new_root;
    rope->length = new_length;
    txn_commit(&txn, new_root);
    destroy_unshared(old_root);
    clear_tree_marks(new_root);
    return ROPE_OK;
}

RopeResult rope_delete(Rope *rope, size_t start, size_t end)
{
    if (rope == NULL) return ROPE_ERR_ARGUMENT;
    if (start > end || end > rope->length) return ROPE_ERR_RANGE;
    if (!is_boundary(rope, start) || !is_boundary(rope, end)) {
        return ROPE_ERR_UTF8;
    }
    if (start == end) return ROPE_OK;
    if (start == 0 && end == rope->length) {
        destroy_nodes(rope->root);
        rope->root = NULL;
        rope->length = 0;
        return ROPE_OK;
    }

    /* Partial deletion may leave a small non-empty edge leaf; it still meets
       the leaf invariant and is not coalesced with its neighbor here. */
    size_t old_length = rope->length;
    Node *old_root = rope->root;
    Node *prefix = NULL;
    Node *rest = old_root;
    Node *discarded = NULL;
    Node *suffix = NULL;
    InsertTxn txn = { NULL };

    if (start != 0 && !split(&txn, old_root, start, &prefix, &rest)) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }
    if (end == old_length) {
        discarded = rest;
    } else if (!split(&txn, rest, end - start, &discarded, &suffix)) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }
    (void)discarded;
    Node *new_root = join(&txn, prefix, suffix);
    if (new_root == NULL) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }

    rope->root = new_root;
    rope->length = old_length - (end - start);
    txn_commit(&txn, new_root);
    destroy_unshared(old_root);
    clear_tree_marks(new_root);
    return ROPE_OK;
}

RopeResult rope_replace(Rope *rope, size_t start, size_t end,
                        const char *text, size_t text_length)
{
    if (rope == NULL) return ROPE_ERR_ARGUMENT;
    if (text == NULL && text_length != 0) return ROPE_ERR_ARGUMENT;
    if (start > end || end > rope->length) return ROPE_ERR_RANGE;
    if (!is_boundary(rope, start) || !is_boundary(rope, end)) {
        return ROPE_ERR_UTF8;
    }

    size_t new_length = 0;
    RopeResult length_result = compute_replace_length(
        rope->length, start, end, text_length, &new_length);
    if (length_result != ROPE_OK) return length_result;
    if (text_length == 0) return rope_delete(rope, start, end);
    if (start == end) return rope_insert(rope, start, text, text_length);

    const unsigned char *input = (const unsigned char *)text;
    if (memchr(input, 0, text_length) != NULL) return ROPE_ERR_NUL;
    if (!utf8(input, text_length)) return ROPE_ERR_UTF8;

    size_t old_length = rope->length;
    Node *old_root = rope->root;
    Node *prefix = NULL;
    Node *rest = old_root;
    Node *discarded = NULL;
    Node *suffix = NULL;
    InsertTxn txn = { NULL };

    if (start != 0 && !split(&txn, old_root, start, &prefix, &rest)) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }
    if (end == old_length) {
        discarded = rest;
    } else if (!split(&txn, rest, end - start, &discarded, &suffix)) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }
    (void)discarded;

    const unsigned char *p = input;
    size_t rem = text_length;
    Node *inserted = build_txn(&txn, &p, &rem, chunks(p, rem));
    Node *head = inserted == NULL ? NULL : join(&txn, prefix, inserted);
    Node *new_root = head == NULL ? NULL : join(&txn, head, suffix);
    if (new_root == NULL) {
        txn_rollback(&txn);
        return ROPE_ERR_ALLOC;
    }

    /* Replacement commits only after the complete new tree exists. Any failure
       above rolls back transaction-owned nodes and preserves the old Rope. */
    rope->root = new_root;
    rope->length = new_length;
    txn_commit(&txn, new_root);
    destroy_unshared(old_root);
    clear_tree_marks(new_root);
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
enum { ROPE_TEST_CHECK_OOM = -1, ROPE_TEST_CHECK_INVALID = 0,
       ROPE_TEST_CHECK_VALID = 1 };

static int remember_node(const Node *node, Node ***visited,
                         size_t *count, size_t *capacity)
{
    for (size_t i = 0; i < *count; i++) {
        if ((*visited)[i] == node) return 0;
    }
    if (*count == *capacity) {
        if (*capacity > SIZE_MAX / 2) return -1;
        size_t next_capacity = *capacity == 0 ? 16 : *capacity * 2;
        if (next_capacity > SIZE_MAX / sizeof(**visited)) return -1;
        Node **next = realloc(*visited, next_capacity * sizeof(*next));
        if (next == NULL) return -1;
        *visited = next;
        *capacity = next_capacity;
    }
    (*visited)[(*count)++] = (Node *)node;
    return 1;
}

static int check_node(const Node *node, size_t depth, size_t *len,
                      size_t *height, size_t *leaf_bytes, size_t flat_length,
                      char *flat,
                      Node ***visited, size_t *count, size_t *capacity)
{
    if (node == NULL || depth >= STACK_CAP) return ROPE_TEST_CHECK_INVALID;
    int remembered = remember_node(node, visited, count, capacity);
    if (remembered <= 0)
        return remembered < 0 ? ROPE_TEST_CHECK_OOM : ROPE_TEST_CHECK_INVALID;
    if (node->tx_next != NULL || node->tx_mark != 0 || node->tx_owned != 0)
        return ROPE_TEST_CHECK_INVALID;
    if (node->leaf) {
        if (node->data == NULL || node->l != NULL || node->r != NULL ||
            node->len == 0 || node->len > ROPE_LEAF_MAX ||
            node->left_len != 0 || node->height != 1 ||
            memchr(node->data, 0, node->len) != NULL ||
            !utf8((const unsigned char *)node->data, node->len))
            return ROPE_TEST_CHECK_INVALID;
        if (node->len > ROPE_MAX_BYTES ||
            *leaf_bytes > ROPE_MAX_BYTES - node->len ||
            *leaf_bytes > flat_length || node->len > flat_length - *leaf_bytes)
            return ROPE_TEST_CHECK_INVALID;
        memcpy(flat + *leaf_bytes, node->data, node->len);
        *leaf_bytes += node->len;
        *len = node->len;
        *height = 1;
        return ROPE_TEST_CHECK_VALID;
    }
    if (node->l == NULL || node->r == NULL || node->data != NULL)
        return ROPE_TEST_CHECK_INVALID;
    size_t left_len, right_len, left_height, right_height;
    int result = check_node(node->l, depth + 1, &left_len, &left_height,
                            leaf_bytes, flat_length, flat, visited, count, capacity);
    if (result != ROPE_TEST_CHECK_VALID) return result;
    result = check_node(node->r, depth + 1, &right_len, &right_height,
                        leaf_bytes, flat_length, flat, visited, count, capacity);
    if (result != ROPE_TEST_CHECK_VALID) return result;
    if (right_len > SIZE_MAX - left_len || left_len + right_len > ROPE_MAX_BYTES ||
        left_height >= STACK_CAP || right_height >= STACK_CAP)
        return ROPE_TEST_CHECK_INVALID;
    size_t max_height = left_height > right_height ? left_height : right_height;
    if (node->left_len != left_len || node->len != left_len + right_len ||
        node->len > ROPE_MAX_BYTES || node->height != max_height + 1 ||
        node->height >= STACK_CAP ||
        (left_height > right_height ? left_height - right_height : right_height - left_height) > 1)
        return ROPE_TEST_CHECK_INVALID;
    *len = node->len;
    *height = node->height;
    return ROPE_TEST_CHECK_VALID;
}

int rope_test_check_invariants_and_text(const Rope *rope,
                                        const char *expected,
                                        size_t expected_length)
{
    if (rope == NULL || (expected == NULL && expected_length != 0))
        return ROPE_TEST_CHECK_INVALID;
    if (rope->root == NULL)
        return rope->length == 0 && expected_length == 0
            ? ROPE_TEST_CHECK_VALID : ROPE_TEST_CHECK_INVALID;
    if (rope->length == 0 || rope->length > ROPE_MAX_BYTES ||
        expected_length != rope->length) return ROPE_TEST_CHECK_INVALID;
    Node **visited = NULL;
    size_t count = 0;
    size_t capacity = 0;
    size_t len = 0, height = 0, leaf_bytes = 0;
    char *flat = malloc(rope->length);
    if (flat == NULL) return ROPE_TEST_CHECK_OOM;
    int result = check_node(rope->root, 0, &len, &height, &leaf_bytes,
                            rope->length,
                            flat, &visited, &count, &capacity);
    if (result == ROPE_TEST_CHECK_VALID &&
        (len != rope->length || leaf_bytes != rope->length ||
         memcmp(flat, expected, rope->length) != 0))
        result = ROPE_TEST_CHECK_INVALID;
    if (result == ROPE_TEST_CHECK_VALID) {
        for (size_t i = 0; i < rope->length; i++) {
            if (at(rope, i) != (unsigned char)flat[i]) {
                result = ROPE_TEST_CHECK_INVALID;
                break;
            }
        }
    }
    free(flat);
    free(visited);
    return result;
}

int rope_test_check_invariants(const Rope *rope)
{
    if (rope == NULL) return 0;
    if (rope->root == NULL) return rope->length == 0;
    /* This compatibility checker validates structure without an expected buffer. */
    Node **visited = NULL;
    size_t count = 0, capacity = 0, len = 0, height = 0, leaf_bytes = 0;
    if (rope->length == 0 || rope->length > ROPE_MAX_BYTES) return 0;
    char *flat = malloc(rope->length);
    if (flat == NULL) return 0;
    int result = check_node(rope->root, 0, &len, &height, &leaf_bytes,
                            rope->length,
                            flat, &visited, &count, &capacity);
    if (result == ROPE_TEST_CHECK_VALID &&
        (len != rope->length || leaf_bytes != rope->length))
        result = ROPE_TEST_CHECK_INVALID;
    if (result == ROPE_TEST_CHECK_VALID) {
        for (size_t i = 0; i < rope->length; i++) {
            if (at(rope, i) != (unsigned char)flat[i]) {
                result = ROPE_TEST_CHECK_INVALID;
                break;
            }
        }
    }
    free(flat);
    free(visited);
    return result == ROPE_TEST_CHECK_VALID;
}

static void test_graph(Node *root, Node *left, Node *right,
                       Rope *rope, const char *left_text,
                       const char *right_text)
{
    *left = (Node){ .data = (char *)left_text, .len = 1, .height = 1, .leaf = 1 };
    *right = (Node){ .data = (char *)right_text, .len = 1, .height = 1, .leaf = 1 };
    *root = (Node){ .l = left, .r = right, .len = 2, .left_len = 1,
                    .height = 2, .leaf = 0 };
    *rope = (Rope){ .root = root, .length = 2 };
}

static int rejects_graph(Rope *rope)
{
    return !rope_test_check_invariants(rope);
}

int rope_test_invariant_negative_tests(void)
{
    Node root, left, right, deeper[4];
    Rope rope;
    char valid_a[] = "a", valid_b[] = "b";
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    rope.length = 3;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    rope.length = 0;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.left_len++;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.len++;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.height++;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.height = STACK_CAP;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    deeper[0] = (Node){ .data = valid_a, .len = 1, .height = 1, .leaf = 1 };
    deeper[1] = (Node){ .data = valid_b, .len = 1, .height = 1, .leaf = 1 };
    deeper[2] = (Node){ .l = &deeper[0], .r = &deeper[1], .len = 2,
                        .left_len = 1, .height = 2 };
    deeper[3] = (Node){ .l = &left, .r = &deeper[2], .len = 3,
                        .left_len = 1, .height = 3 };
    root = (Node){ .l = &right, .r = &deeper[3], .len = 4,
                   .left_len = 1, .height = 4 };
    rope = (Rope){ .root = &root, .length = 4 };
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    left.len = 0;
    if (!rejects_graph(&rope)) return 0;
    char large[ROPE_LEAF_MAX + 1];
    memset(large, 'x', sizeof(large));
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    left.data = large;
    left.len = sizeof(large);
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.data = valid_a;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.l = NULL;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.r = NULL;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    left.tx_mark = 1;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    right.tx_owned = 1;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    left.tx_next = &right;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.l = &root;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    root.r = &left;
    root.len = 2;
    root.left_len = 1;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    deeper[0] = (Node){ .data = valid_a, .len = 1, .height = 1, .leaf = 1 };
    deeper[1] = (Node){ .data = valid_b, .len = 1, .height = 1, .leaf = 1 };
    deeper[2] = (Node){ .l = &deeper[0], .r = &deeper[1], .len = 2,
                        .left_len = 1, .height = 2 };
    root = (Node){ .l = &left, .r = &deeper[2], .len = 3,
                   .left_len = 1, .height = 3 };
    rope = (Rope){ .root = &root, .length = 2 };
    if (rope_test_check_invariants_and_text(&rope, "ab", 2) !=
        ROPE_TEST_CHECK_INVALID) return 0;
    char bad_utf8[] = { (char)0xc0, (char)0xaf };
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    left.data = bad_utf8;
    left.len = sizeof(bad_utf8);
    root.left_len = sizeof(bad_utf8);
    root.len = sizeof(bad_utf8) + 1;
    rope.length = root.len;
    if (!rejects_graph(&rope)) return 0;
    char nul_text[] = { 'a', '\0' };
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    left.data = nul_text;
    left.len = sizeof(nul_text);
    root.left_len = sizeof(nul_text);
    root.len = sizeof(nul_text) + 1;
    rope.length = root.len;
    if (!rejects_graph(&rope)) return 0;
    test_graph(&root, &left, &right, &rope, valid_a, valid_b);
    if (rope_test_check_invariants_and_text(&rope, "ax", 2) !=
        ROPE_TEST_CHECK_INVALID) return 0;
    return 1;
}
#endif
